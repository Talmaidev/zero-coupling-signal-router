/* glrender_instanced.c — instanced rendering program, init/destroy, draw, sort stage, state sort.
 * Uses core's texture table (zcsr_gl_find_tex) and platform hooks (make_current/swap/update_size).
 *
 * Tier axes (render_tier.h) are selected at compile/assembly time; the hot
 * path carries no per-frame bool argument (ruling 5). Ruling labels are
 * defined in docs/DECISIONS.md.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "glrender_instanced_shaders.h"
#include "zcsr/diagnostics.h"
#include "zcsr/color_shader_segments.h"
#include "zcsr/color_pipeline.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

/* glad exposes GL_TEXTURE0 but not the consecutive unit-1 token on every
 * platform; keep the same local fallback used by glrender_l2d_geo.c. */
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif

/* Module-local backend slots, resolved once per renderer creation after the
 * final context is current (never at module load, never a global GL table). */
static zcsr_pfn_map_buffer_range z_persist_map_range = NULL;
static zcsr_pfn_buffer_storage  z_persist_buffer_storage = NULL;
static zcsr_pfn_unmap_buffer    z_persist_unmap = NULL;
static zcsr_pfn_fence_sync      z_fence_sync = NULL;
static zcsr_pfn_client_wait_sync z_client_wait_sync = NULL;
static zcsr_pfn_delete_sync     z_delete_sync = NULL;

/* Plain record contract: 10 floats = 40 bytes, no tint/mode/amount slot. */
ZCSR_TIER_ASSERT(sizeof(zcsr_gl_instance_plain) == 40u, plain_stride);

/* Ruling 6: per-instance upload stride for the active layout tier. The public
 * API still receives the full 168 B descriptor (culling / sort / classification
 * read it); the VBO and VAO expose only the bytes this tier compiles. */
static inline size_t zcsr_tier_stride_bytes(void) {
    return ZCSR_GL_LAYOUT_STRIDE;
}

/* Checked size_t multiply and GLsizeiptr conversion for creation-phase ring
 * allocation and upload arithmetic. */
static bool zcsr_size_mul(size_t a, size_t b, size_t* out) {
    if (!out) return false;
    if (a != 0u && b > SIZE_MAX / a) return false;
    *out = a * b;
    return true;
}

static bool zcsr_size_fits_glsizeiptr(size_t n) {
    return n <= (size_t)PTRDIFF_MAX;
}

#if ZCSR_LAYOUT_USES_PACKED_ATTR
/* glVertexAttribIPointer is module-required for COMPACT and not carried by the
 * vendored glad loader; resolved through the single platform resolver below. */
static zcsr_pfn_vertex_attrib_i_pointer z_attrib_i_pointer = NULL;
#endif

#if ZCSR_LAYOUT_USES_PACKED_ATTR
/* Bind one instanced attribute slot. UINT slots (the COMPACT packed record)
 * go through the integer attribute pointer so the shader reads `in uint`;
 * every other slot stays the legacy float pointer. COMPACT tier only. */
static void zcsr_gl_bind_inst_attr(const zcsr_tier_attr* attr, GLsizei stride) {
    glEnableVertexAttribArray(attr->location);
    if (attr->type == ZCSR_ATTR_UINT) {
        if (z_attrib_i_pointer) {
            z_attrib_i_pointer(attr->location, attr->count, GL_UNSIGNED_INT,
                               stride, (void*)attr->offset);
        }
    } else {
        glVertexAttribPointer(attr->location, attr->count, GL_FLOAT, GL_FALSE,
                              stride, (void*)attr->offset);
    }
    glVertexAttribDivisor(attr->location, 1);
}
#endif

/* ===========================================================================================
 * Instanced shader / program
 * =========================================================================================== */

static unsigned int zcsr_gl_make_inst_program(void) {
    /* Unit-quad corner (per-vertex) + per-instance attributes (divisor 1). The vertex shader
     * expands the corner into the rotated quad, so the CPU only uploads instance data. */
    const char* vs = zcsr_gl_inst_general_vertex_source();
    const char* fs = zcsr_gl_inst_general_fragment_source();
    unsigned int v;
    unsigned int f;
    unsigned int p;
    int ok = 0;
    if (!fs) return 0;
    v = zcsr_gl_compile(GL_VERTEX_SHADER, vs);
    f = zcsr_gl_compile(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    p = glCreateProgram();
    if (!p) { glDeleteShader(v); glDeleteShader(f); return 0; }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) {
        zcsr_gl_log_object_info("instanced program link failed", p, true);
        glDeleteProgram(p); return 0;
    }
    return p;
}

/* MULTIPLY-only variant: the batch has one blend mode, so the fragment stage needs no
 * mode branch and the vertex stage carries no mode/amount varyings. Same visible result
 * as the general program's `if (mode < 0.5) texel * color` path. */
static unsigned int zcsr_gl_make_inst_program_mul(void) {
    const char* vs = zcsr_gl_inst_mul_vertex_source();
    const char* fs = zcsr_gl_inst_mul_fragment_source();
    unsigned int v = zcsr_gl_compile(GL_VERTEX_SHADER, vs);
    unsigned int f = zcsr_gl_compile(GL_FRAGMENT_SHADER, fs);
    unsigned int p;
    int ok = 0;
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    p = glCreateProgram();
    if (!p) { glDeleteShader(v); glDeleteShader(f); return 0; }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) { glDeleteProgram(p); return 0; }
    return p;
}

/* Active layout tier attribute table (ruling 6). Defined below; used by init. */
static const zcsr_tier_attr* zcsr_active_attrs(size_t* count_out);

/* Plain-only program: a 4-vertex GL_TRIANGLE_STRIP quad, per-instance center /
 * size / UV / rotation / alpha. The record carries no tint color, blend mode,
 * blend amount, recolor, ramp, glow, chroma, emissive or rim input, and the
 * shader declares none. The fragment stage mirrors the general MULTIPLY path
 * with the tint held at white: texel * vec4(1,1,1,a). Built for the FULL /
 * POS_UV tiers only; the COMPACT tier never compiles this program. */
static unsigned int zcsr_gl_make_inst_program_plain(void) {
    const char* vs = zcsr_gl_inst_plain_vertex_source();
    const char* fs = zcsr_gl_inst_plain_fragment_source();
    unsigned int v = zcsr_gl_compile(GL_VERTEX_SHADER, vs);
    unsigned int f = zcsr_gl_compile(GL_FRAGMENT_SHADER, fs);
    unsigned int p;
    int ok = 0;
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    p = glCreateProgram();
    if (!p) { glDeleteShader(v); glDeleteShader(f); return 0; }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) {
        zcsr_gl_log_object_info("plain instanced program link failed", p, true);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

/* ===========================================================================================
 * Instanced init / destroy
 * =========================================================================================== */

/* Active ring slot count: persistent 3-slot ring when admitted at init,
 * otherwise the 8-slot DynamicDraw ring. Decision is made once in init.
 * Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private,
 * not part of the public contract. */
size_t zcsr_inst_slot_count(const zcsr_gl_renderer* r) {
    return r && r->inst_persist_ready ? (size_t)ZCSR_INST_PERSISTENT_SLOTS
                                      : (size_t)ZCSR_GL_INSTANCE_SLOTS;
}

static bool zcsr_persistent_platform_allowed(void) {
#if ZCSR_PLATFORM_IS_MACOS
    /* macOS caps at GL 4.1 and vetoes the persistent ring. */
    return false;
#else
    return true;
#endif
}

/* Ring helper definitions live below the init/destroy block; forward
 * declarations let advance_frame validate the cursor before rotating. */
static bool ring_validate_cursor(zcsr_gl_renderer* r);
static bool ring_validate_slot(zcsr_gl_renderer* r, unsigned int slot);
static bool inst_slot_leave(zcsr_gl_renderer* r, unsigned int slot);
static bool inst_slot_enter(zcsr_gl_renderer* r, unsigned int requested_slot);
static bool ring_wrap(zcsr_gl_renderer* r);

bool zcsr_gl_instanced_init(zcsr_gl_renderer* r) {
    static const float corners[12] = {
        -1.f, -1.f,   1.f, -1.f,   1.f, 1.f,
        -1.f, -1.f,   1.f, 1.f,   -1.f, 1.f
    };
    static const unsigned short indices[6] = { 0, 1, 2, 0, 2, 3 };
    const size_t stride = zcsr_tier_stride_bytes();
    const zcsr_tier_attr* attrs;
    size_t attr_count, k;
    size_t slot_cap = 0;
    size_t persist_bytes = 0;
    size_t degrade_bytes = 0;
#if ZCSR_LAYOUT_HAS_PLAIN
    size_t plain_slot_cap = 0;
    size_t plain_bytes = 0;
#endif
    size_t i;
    bool gles;
    bool admitted = false;
    zcsr_gl_error_report rep;

    r->inst_persist_ready = false;
    r->inst_persist_map = NULL;
    r->inst_diag_drew = false;
    r->inst_wraps = 0u;
    for (i = 0; i < (size_t)ZCSR_INST_PERSISTENT_SLOTS; ++i) {
        r->inst_slot_fence[i] = NULL;
    }

#if ZCSR_LAYOUT_USES_PACKED_ATTR
    z_attrib_i_pointer =
        (zcsr_pfn_vertex_attrib_i_pointer)zcsr_gl_resolve("glVertexAttribIPointer");
    if (!z_attrib_i_pointer) {
        ZCSR_LOG_ERROR("glrender",
            "instanced init: COMPACT tier requires glVertexAttribIPointer");
        return false;
    }
#endif

    /* Creation phase 1: bounded pre-drain. Non-terminal stale errors are
     * logged and cleared; terminal classes stop before any ring GL call. */
    rep = zcsr_gl_drain_errors("instanced pre-drain");
    if (rep.out_of_memory || rep.context_lost || rep.drain_exhausted) {
        return false;
    }

    /* Resolve every module slot after the final context is current. */
    gles = zcsr_gl_context_is_gles();
    z_persist_map_range =
        (zcsr_pfn_map_buffer_range)zcsr_gl_resolve("glMapBufferRange");
    z_persist_buffer_storage = (zcsr_pfn_buffer_storage)zcsr_gl_resolve(
        gles ? "glBufferStorageEXT" : "glBufferStorage");
    z_persist_unmap = (zcsr_pfn_unmap_buffer)zcsr_gl_resolve("glUnmapBuffer");
    z_fence_sync = (zcsr_pfn_fence_sync)zcsr_gl_resolve("glFenceSync");
    z_client_wait_sync =
        (zcsr_pfn_client_wait_sync)zcsr_gl_resolve("glClientWaitSync");
    z_delete_sync = (zcsr_pfn_delete_sync)zcsr_gl_resolve("glDeleteSync");

    if (!zcsr_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, stride, &slot_cap) ||
        !zcsr_size_fits_glsizeiptr(slot_cap) ||
        !zcsr_size_mul((size_t)ZCSR_INST_PERSISTENT_SLOTS, slot_cap, &persist_bytes) ||
        !zcsr_size_fits_glsizeiptr(persist_bytes) ||
        !zcsr_size_mul((size_t)ZCSR_GL_INSTANCE_SLOTS, slot_cap, &degrade_bytes) ||
        !zcsr_size_fits_glsizeiptr(degrade_bytes)) {
        ZCSR_LOG_ERROR("glrender", "instanced init: ring size overflow");
        return false;
    }
#if ZCSR_LAYOUT_HAS_PLAIN
    {
        const size_t plain_stride = sizeof(zcsr_gl_instance_plain);
        if (!zcsr_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, plain_stride, &plain_slot_cap) ||
            !zcsr_size_fits_glsizeiptr(plain_slot_cap) ||
            !zcsr_size_mul((size_t)ZCSR_GL_INSTANCE_SLOTS, plain_slot_cap, &plain_bytes) ||
            !zcsr_size_fits_glsizeiptr(plain_bytes)) {
            ZCSR_LOG_ERROR("glrender", "instanced init: plain ring size overflow");
            return false;
        }
    }
#endif

    /* Admission: all nine conditions must pass. Conditions 1, 2-7 and 9 are
     * checked here; condition 8 is the storage+map creation check below. */
    if (!zcsr_persistent_platform_allowed()) {
        ZCSR_LOG_INFO("glrender", "persistent ring unavailable: platform veto");
    } else if (!zcsr_gl_has_buffer_storage()) {
        ZCSR_LOG_INFO("glrender",
            "persistent ring unavailable: context API/version/extension gate failed");
    } else if (!z_persist_buffer_storage || !z_persist_map_range ||
               !z_persist_unmap || !z_fence_sync || !z_client_wait_sync ||
               !z_delete_sync) {
        if (!z_persist_buffer_storage)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: buffer storage entry");
        if (!z_persist_map_range)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: glMapBufferRange");
        if (!z_persist_unmap)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: glUnmapBuffer");
        if (!z_fence_sync)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: glFenceSync");
        if (!z_client_wait_sync)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: glClientWaitSync");
        if (!z_delete_sync)
            ZCSR_LOG_INFO("glrender", "persistent ring missing: glDeleteSync");
    } else {
        admitted = true;
    }

    if (admitted) {
        GLbitfield storage_flags;
        GLbitfield map_flags;
        if (gles) {
            storage_flags = GL_DYNAMIC_STORAGE_BIT_EXT | GL_MAP_WRITE_BIT |
                            GL_MAP_PERSISTENT_BIT_EXT | GL_MAP_COHERENT_BIT_EXT;
            map_flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT_EXT |
                        GL_MAP_COHERENT_BIT_EXT;
        } else {
            storage_flags = GL_DYNAMIC_STORAGE_BIT | GL_MAP_WRITE_BIT |
                            GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            map_flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT |
                        GL_MAP_COHERENT_BIT;
        }
        /* Phase 2: gen. */
        glGenBuffers(1, &r->inst_vbo);
        rep = zcsr_gl_drain_errors("instanced persistent glGenBuffers");
        if (rep.any) return false;
        if (!r->inst_vbo) return false;
        /* Phase 3: bind. */
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        rep = zcsr_gl_drain_errors("instanced persistent glBindBuffer");
        if (rep.any) return false;
        /* Phase 4: immutable storage. */
        z_persist_buffer_storage(GL_ARRAY_BUFFER, (GLsizeiptr)persist_bytes,
                                 NULL, storage_flags);
        rep = zcsr_gl_drain_errors("instanced persistent glBufferStorage");
        if (rep.any) return false;
        /* Phase 5: persistent coherent map; NULL without error also fails. */
        r->inst_persist_map =
            z_persist_map_range(GL_ARRAY_BUFFER, 0, (GLsizeiptr)persist_bytes,
                                map_flags);
        rep = zcsr_gl_drain_errors("instanced persistent glMapBufferRange");
        if (rep.any) return false;
        if (!r->inst_persist_map) {
            ZCSR_LOG_ERROR("glrender",
                "instanced init: persistent ring map returned NULL without GL error");
            return false;
        }
        r->inst_persist_ready = true;
        ZCSR_LOG_INFO("glrender",
            "persistent ring: %d slots, coherent mapped buffer ready",
            ZCSR_INST_PERSISTENT_SLOTS);
    } else {
        /* Degrade path. Every GL call is followed by a drain; any error fails
         * creation immediately (DynamicDraw resource failure is not treated
         * as an optional unsupported tier). */
        if (r->inst_vbo != 0u) {
            glDeleteBuffers(1, &r->inst_vbo);
            rep = zcsr_gl_drain_errors("instanced degrade delete partial buffer");
            r->inst_vbo = 0;
            if (rep.any) return false;
        }
        /* Phase 7: gen. */
        glGenBuffers(1, &r->inst_vbo);
        rep = zcsr_gl_drain_errors("instanced degrade glGenBuffers");
        if (rep.any) return false;
        if (!r->inst_vbo) return false;
        /* Phase 8: bind. */
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        rep = zcsr_gl_drain_errors("instanced degrade glBindBuffer");
        if (rep.any) return false;
        /* Phase 9: DynamicDraw store. */
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)degrade_bytes, NULL, GL_DYNAMIC_DRAW);
        rep = zcsr_gl_drain_errors("instanced degrade glBufferData");
        if (rep.any) return false;
        ZCSR_LOG_INFO("glrender",
            "persistent ring unavailable; default DynamicDraw ring in use");
    }

#if ZCSR_LAYOUT_HAS_PLAIN
    /* Plain ring phases 10-12: gen / bind / data. Plain ring has no persistent
     * storage and no fences; failures here also fail creation. */
    glGenBuffers(1, &r->plain_vbo);
    rep = zcsr_gl_drain_errors("plain ring glGenBuffers");
    if (rep.any) return false;
    if (!r->plain_vbo) return false;
    glBindBuffer(GL_ARRAY_BUFFER, r->plain_vbo);
    rep = zcsr_gl_drain_errors("plain ring glBindBuffer");
    if (rep.any) return false;
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)plain_bytes, NULL, GL_DYNAMIC_DRAW);
    rep = zcsr_gl_drain_errors("plain ring glBufferData");
    if (rep.any) return false;
    r->plain_slot = 0;
    r->plain_frame_off = 0;
#endif

    r->color_ramp_tex = 0;
    r->color_ramp_rows = 0;
    r->inst_program = zcsr_gl_make_inst_program();
    if (!r->inst_program) return false;
    r->inst_uniform_view = glGetUniformLocation(r->inst_program, "u_view");
    r->inst_uniform_tex  = glGetUniformLocation(r->inst_program, "u_tex");
    r->inst_uniform_ramp = glGetUniformLocation(r->inst_program, "u_ramp");
    r->inst_program_mul = zcsr_gl_make_inst_program_mul();
    if (r->inst_program_mul) {
        r->inst_uniform_view_mul = glGetUniformLocation(r->inst_program_mul, "u_view");
        r->inst_uniform_tex_mul  = glGetUniformLocation(r->inst_program_mul, "u_tex");
        /* Ruling 10: every program records its own u_ramp location. The mul
         * shader has no ramp sampler, so this location is expected to be -1
         * (uniform stripped at compile time). The one-time line below records
         * that fact instead of silently relying on unit 0. */
        r->inst_uniform_ramp_mul = glGetUniformLocation(r->inst_program_mul, "u_ramp");
        ZCSR_LOG_INFO("glrender",
            "inst_program_mul u_ramp location = %d (negative = stripped)",
            r->inst_uniform_ramp_mul);
    } else {
        r->inst_uniform_ramp_mul = -1;
    }

    glGenVertexArrays(1, &r->inst_vao);
    glBindVertexArray(r->inst_vao);

    glGenBuffers(1, &r->inst_corner_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, r->inst_corner_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

    glGenBuffers(1, &r->inst_ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r->inst_ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof indices, indices, GL_STATIC_DRAW);

    glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
    /* Slot advances once per frame (advance_frame at present/read_rgba); the
     * first frame starts at slot 0 with an empty in-frame byte offset. */
    r->inst_slot = 0;
    r->inst_frame_off = 0;

    /* Attribute slots come from the active layout tier table (ruling 6). The
     * FULL 168 B table preserves every slot the original VAO set up. */
    attrs = zcsr_active_attrs(&attr_count);
    for (k = 0; k < attr_count; ++k) {
#if ZCSR_LAYOUT_USES_PACKED_ATTR
        zcsr_gl_bind_inst_attr(&attrs[k], (GLsizei)stride);
#else
        glEnableVertexAttribArray(attrs[k].location);
        glVertexAttribPointer(attrs[k].location, attrs[k].count, GL_FLOAT, GL_FALSE,
                              (GLsizei)stride, (void*)attrs[k].offset);
        glVertexAttribDivisor(attrs[k].location, 1);
#endif
    }

    /* Separate VAO for the multiply-only program: it never reads amount/mode,
     * and keeping those arrays enabled makes some drivers fetch per-instance
     * data the shader cannot use. Same VBOs, no duplicate storage. */
    if (r->inst_program_mul) {
        glGenVertexArrays(1, &r->inst_vao_mul);
        glBindVertexArray(r->inst_vao_mul);
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_corner_vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r->inst_ebo);
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        for (k = 0; k < attr_count && attrs[k].location <= 5; ++k) {
#if ZCSR_LAYOUT_USES_PACKED_ATTR
            zcsr_gl_bind_inst_attr(&attrs[k], (GLsizei)stride);
#else
            glEnableVertexAttribArray(attrs[k].location);
            glVertexAttribPointer(attrs[k].location, attrs[k].count, GL_FLOAT, GL_FALSE,
                                  (GLsizei)stride, (void*)attrs[k].offset);
            glVertexAttribDivisor(attrs[k].location, 1);
#endif
        }
    }

#if ZCSR_LAYOUT_HAS_PLAIN
    /* Plain entry: own program / VAO / corner VBO; the instance VBO was
     * created in phases 10-12 above. Separate attribute slots in a separate
     * VAO; there is no shared state with the general instanced VAO. */
    {
        static const float plain_corners[8] = {
            -1.f, -1.f,   1.f, -1.f,   -1.f, 1.f,   1.f, 1.f
        };
        const size_t plain_stride = sizeof(zcsr_gl_instance_plain);
        r->plain_program = zcsr_gl_make_inst_program_plain();
        if (!r->plain_program) return false;
        r->plain_uniform_view = glGetUniformLocation(r->plain_program, "u_view");
        r->plain_uniform_tex  = glGetUniformLocation(r->plain_program, "u_tex");

        glGenVertexArrays(1, &r->plain_vao);
        glBindVertexArray(r->plain_vao);

        glGenBuffers(1, &r->plain_corner_vbo);
        glBindBuffer(GL_ARRAY_BUFFER, r->plain_corner_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof plain_corners, plain_corners, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

        glBindBuffer(GL_ARRAY_BUFFER, r->plain_vbo);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)plain_stride, (void*)0);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)plain_stride, (void*)8);
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, (GLsizei)plain_stride, (void*)16);
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, (GLsizei)plain_stride, (void*)32);
        glEnableVertexAttribArray(5);
        glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, (GLsizei)plain_stride, (void*)36);
        glVertexAttribDivisor(1, 1);
        glVertexAttribDivisor(2, 1);
        glVertexAttribDivisor(3, 1);
        glVertexAttribDivisor(4, 1);
        glVertexAttribDivisor(5, 1);
    }
#endif

    glBindVertexArray(0);
    return r->inst_vao != 0 && r->inst_vbo != 0;
}

/* Frame boundary: rotate both instance rings to the next slot and reset the
 * in-frame byte offsets. Called only from zcsr_gl_present / zcsr_gl_read_rgba;
 * draw entries never advance the slot themselves. On persistent rings the
 * leaving slot receives a fence before rotation; a failed leave leaves the
 * cursor untouched. */
void zcsr_gl_inst_advance_frame(zcsr_gl_renderer* r) {
    unsigned int slots;
    if (!r) return;
    if (!ring_validate_cursor(r)) return;
    if (!inst_slot_leave(r, r->inst_slot)) return;
    slots = (unsigned int)zcsr_inst_slot_count(r);
    r->inst_slot = (r->inst_slot + 1u) % slots;
    r->inst_frame_off = 0;
    r->inst_wraps = 0u;
#if ZCSR_LAYOUT_HAS_PLAIN
    r->plain_slot = (r->plain_slot + 1u) % (unsigned int)ZCSR_GL_INSTANCE_SLOTS;
    r->plain_frame_off = 0;
#endif
    zcsr_gl_state_cache_invalidate(r);
}

void zcsr_gl_instanced_destroy(zcsr_gl_renderer* r) {
    if (r->inst_persist_ready && r->inst_persist_map && z_persist_unmap) {
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        (void)z_persist_unmap(GL_ARRAY_BUFFER);
        r->inst_persist_map = NULL;
    }
    if (r->inst_vbo) glDeleteBuffers(1, &r->inst_vbo);
    if (r->inst_ebo) glDeleteBuffers(1, &r->inst_ebo);
    if (r->inst_corner_vbo) glDeleteBuffers(1, &r->inst_corner_vbo);
    if (r->inst_vao) glDeleteVertexArrays(1, &r->inst_vao);
    if (r->inst_vao_mul) glDeleteVertexArrays(1, &r->inst_vao_mul);
    if (r->inst_program) glDeleteProgram(r->inst_program);
    if (r->inst_program_mul) glDeleteProgram(r->inst_program_mul);
#if ZCSR_LAYOUT_HAS_PLAIN
    if (r->plain_vbo) glDeleteBuffers(1, &r->plain_vbo);
    if (r->plain_corner_vbo) glDeleteBuffers(1, &r->plain_corner_vbo);
    if (r->plain_vao) glDeleteVertexArrays(1, &r->plain_vao);
    if (r->plain_program) glDeleteProgram(r->plain_program);
#endif
}

/* Teardown-only helper: called after the persistent-ring glFinish + drain
 * checks succeed, and before the ordinary module destroy calls. */
void zcsr_gl_ring_teardown_gl(zcsr_gl_renderer* r) {
    size_t i;
    if (!r) return;
    for (i = 0; i < (size_t)ZCSR_INST_PERSISTENT_SLOTS; ++i) {
        if (r->inst_slot_fence[i]) {
            if (z_delete_sync) {
                z_delete_sync((GLsync)r->inst_slot_fence[i]);
            }
            r->inst_slot_fence[i] = NULL;
        }
    }
    if (r->inst_persist_ready && r->inst_persist_map && z_persist_unmap) {
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        (void)z_persist_unmap(GL_ARRAY_BUFFER);
        r->inst_persist_map = NULL;
    }
}

/* ===========================================================================================
 * Public API: draw_instances
 * =========================================================================================== */

/* Active layout tier attribute table (ruling 6). The struct itself is unchanged;
 * the tier decides how many slots and what stride the VAO exposes. */
static const zcsr_tier_attr* zcsr_active_attrs(size_t* count_out) {
    *count_out = ZCSR_GL_LAYOUT_ATTR_COUNT;
    return ZCSR_GL_LAYOUT_ATTRS;
}

/* ---- Persistent/DynamicDraw ring cursor and sync helpers --------------------
 * Validators and fence helpers apply to the instanced ring only (both
 * persistent and degraded DynamicDraw tiers); the plain ring has no fences,
 * enter-wait, validators, or wrap budget. */
static bool zcsr_ring_latch(zcsr_gl_renderer* r, const char* why) {
    if (r) r->render_failed = true;
    ZCSR_LOG_ERROR("glrender", "instance ring failure: %s", why);
    return false;
}

static bool ring_validate_cursor(zcsr_gl_renderer* r) {
    unsigned int slots;
    if (!r) return false;
    if (r->render_failed) return false;
    slots = (unsigned int)zcsr_inst_slot_count(r);
    if (slots == 0u) {
        return zcsr_ring_latch(r, "active slot count is zero");
    }
    if (r->inst_slot >= slots) {
        return zcsr_ring_latch(r, "inst_slot is outside the active ring");
    }
    if (r->inst_wraps >= slots) {
        return zcsr_ring_latch(r, "inst_wraps reached the active ring slot count");
    }
    if (r->inst_persist_ready &&
        slots != (unsigned int)ZCSR_INST_PERSISTENT_SLOTS) {
        return zcsr_ring_latch(r, "persistent ring slot count mismatch");
    }
    return true;
}

static bool ring_validate_slot(zcsr_gl_renderer* r, unsigned int slot) {
    unsigned int slots;
    if (!r) return false;
    if (!ring_validate_cursor(r)) return false;
    slots = (unsigned int)zcsr_inst_slot_count(r);
    if (slot >= slots) {
        return zcsr_ring_latch(r, "invalid ring slot argument");
    }
    return true;
}

static bool inst_slot_leave(zcsr_gl_renderer* r, unsigned int slot) {
    GLsync next;
    if (!r) return false;
    if (!ring_validate_slot(r, slot)) return false;
    if (!r->inst_persist_ready) return true;
    if (!z_fence_sync) {
        return zcsr_ring_latch(r, "glFenceSync slot is NULL on an admitted ring");
    }
    next = z_fence_sync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!next) {
        return zcsr_ring_latch(r, "glFenceSync returned NULL");
    }
    if (r->inst_slot_fence[slot]) {
        if (!z_delete_sync) {
            return zcsr_ring_latch(r, "glDeleteSync slot is NULL on an admitted ring");
        }
        z_delete_sync((GLsync)r->inst_slot_fence[slot]);
    }
    r->inst_slot_fence[slot] = (void*)next;
    return true;
}

static bool inst_slot_enter(zcsr_gl_renderer* r, unsigned int requested_slot) {
    GLsync f;
    GLenum status;
    if (!r) return false;
    if (!ring_validate_slot(r, requested_slot)) return false;
    if (requested_slot != r->inst_slot) {
        return zcsr_ring_latch(r, "enter target differs from active ring slot");
    }
    if (!r->inst_persist_ready) return true;

    /* First write to slot 0 after any diagnostic readback: fence the reads
     * before waiting on slot 0 for the overwrite. */
    if (requested_slot == 0u && r->inst_diag_drew) {
        if (!inst_slot_leave(r, 0u)) return false;
        r->inst_diag_drew = false;
    }

    f = (GLsync)r->inst_slot_fence[requested_slot];
    if (!f) return true;
    if (!z_client_wait_sync) {
        return zcsr_ring_latch(r, "glClientWaitSync slot is NULL on an admitted ring");
    }
    status = z_client_wait_sync(f, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
    if (status == GL_TIMEOUT_EXPIRED) {
        /* Per-batch transient refusal: not a latch. Cursor was not modified. */
        ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_WARN, "glrender",
                      "instance slot %u wait timed out; batch refused", requested_slot);
        return false;
    }
    if (status != GL_ALREADY_SIGNALED && status != GL_CONDITION_SATISFIED) {
        return zcsr_ring_latch(r, "glClientWaitSync returned WAIT_FAILED");
    }
    if (!z_delete_sync) {
        return zcsr_ring_latch(r, "glDeleteSync slot is NULL on an admitted ring");
    }
    z_delete_sync(f);
    r->inst_slot_fence[requested_slot] = NULL;
    return true;
}

static bool ring_wrap(zcsr_gl_renderer* r) {
    unsigned int slots;
    if (!r) return false;
    if (r->render_failed) return false;
    slots = (unsigned int)zcsr_inst_slot_count(r);
    if (slots == 0u) {
        return zcsr_ring_latch(r, "ring_wrap with zero active slots");
    }
    if (!ring_validate_cursor(r)) return false;
    if (r->inst_wraps >= slots - 1u) {
        ZCSR_LOG_ERROR("glrender",
                       "instance ring wrap budget exhausted: wraps=%u slots=%u",
                       r->inst_wraps, slots);
        return false;
    }
    if (!inst_slot_leave(r, r->inst_slot)) return false;
    r->inst_slot = (r->inst_slot + 1u) % slots;
    r->inst_frame_off = 0u;
    r->inst_wraps += 1u;
    return true;
}

/* Shared ring reservation used by generic and COMPACT upload paths. Performs
 * validation, bounded arithmetic, diagnostic bypass, wrap budget, enter/wait,
 * and only then commits inst_frame_off. On refusal no cursor field changes
 * except the documented latch. */
bool zcsr_inst_ring_reserve(zcsr_gl_renderer* r, size_t count, size_t stride,
                            size_t* out_offset, bool* out_diag) {
    size_t slot_cap;
    size_t frame_off;
    size_t need;
    size_t base;
    if (!r || !out_offset || !out_diag) return false;
    *out_offset = 0u;
    *out_diag = false;
    if (!ring_validate_cursor(r)) return false;
    if (stride == 0u || stride > (size_t)ZCSR_GL_MAX_INSTANCE_STRIDE) {
        return zcsr_ring_latch(r, "upload stride outside the compiled ceiling");
    }
    if (count > (size_t)ZCSR_GL_MAX_INSTANCES) return false;
    if (!zcsr_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, stride, &slot_cap)) {
        return zcsr_ring_latch(r, "slot capacity overflow");
    }
    if (r->inst_frame_off > slot_cap) {
        return zcsr_ring_latch(r, "inst_frame_off exceeds slot capacity");
    }
    if (count == 0u) return true;

    if (r->inst_skip_upload && r->inst_persist_ready) {
        /* Diagnostic readback: bind slot 0 at base 0 without touching any
         * cursor field, wrap budget, or persistent mapping. */
        *out_offset = 0u;
        *out_diag = true;
        return true;
    }

    if (!zcsr_size_mul(count, stride, &need)) {
        return zcsr_ring_latch(r, "upload byte count overflow");
    }
    if (need > slot_cap - r->inst_frame_off) {
        if (!ring_wrap(r)) return false;
    }
    frame_off = r->inst_frame_off;
    if (!zcsr_size_mul((size_t)r->inst_slot, slot_cap, &base)) {
        return zcsr_ring_latch(r, "slot base offset overflow");
    }
    if (base > SIZE_MAX - frame_off) {
        return zcsr_ring_latch(r, "slot byte offset overflow");
    }
    if (!inst_slot_enter(r, r->inst_slot)) return false;
    r->inst_frame_off = frame_off + need;
    *out_offset = base + frame_off;
    *out_diag = false;
    return true;
}

/* ---- GL state cache mirror (six domains) ------------------------------------
 * Each of viewport / program / u_view / VAO / tex0 / tex1 has its own valid bit
 * and mirror values. Any external entry that rebinds GL state invalidates the
 * relevant domains (or all six through zcsr_gl_state_cache_invalidate()). */
/* Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private. */
void inst_cache_program(zcsr_gl_renderer* r, unsigned int program,
                        int uni_view, int uni_tex, int uni_ramp) {
    const bool same_program = r->st_program_valid && r->st_cache_program == program;
    const bool same_uview = r->st_uview_valid &&
                            r->st_uniform_view_w == (int)r->width &&
                            r->st_uniform_view_h == (int)r->height;
    if (same_program && same_uview) return;
    if (!same_program) {
        glUseProgram(program);
        /* Switching to a new active program re-uploads every engine-owned
         * fixed uniform; u_view is tracked independently below. */
        glUniform2f(uni_view, (float)r->width, (float)r->height);
        glUniform1i(uni_tex, 0);
        if (uni_ramp >= 0) glUniform1i(uni_ramp, 1);
        r->st_cache_program = program;
        r->st_program_valid = true;
    } else {
        glUniform2f(uni_view, (float)r->width, (float)r->height);
    }
    r->st_uniform_view_w = (int)r->width;
    r->st_uniform_view_h = (int)r->height;
    r->st_uview_valid = true;
}

/* Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private. */
void inst_cache_viewport(zcsr_gl_renderer* r) {
    if (r->st_vp_valid && r->st_cache_vp_w == (int)r->width &&
        r->st_cache_vp_h == (int)r->height) return;
    glViewport(0, 0, r->width, r->height);
    r->st_cache_vp_w = (int)r->width;
    r->st_cache_vp_h = (int)r->height;
    r->st_vp_valid = true;
}

static void inst_cache_vao(zcsr_gl_renderer* r, unsigned int vao) {
    if (r->st_vao_valid && r->st_cache_vao == vao) return;
    glBindVertexArray(vao);
    r->st_cache_vao = vao;
    r->st_vao_valid = true;
}

/* Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private. */
void inst_cache_tex0(zcsr_gl_renderer* r, unsigned int tex) {
    glActiveTexture(GL_TEXTURE0);
    if (r->st_tex0_valid && r->st_cache_tex0 == tex) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    r->st_cache_tex0 = tex;
    r->st_tex0_valid = true;
}

/* Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private. */
void inst_cache_tex1(zcsr_gl_renderer* r, unsigned int tex) {
    glActiveTexture(GL_TEXTURE0 + 1);
    if (r->st_tex1_valid && r->st_cache_tex1 == tex) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    r->st_cache_tex1 = tex;
    r->st_tex1_valid = true;
}

/* Point the current slot's VAO at its slice of the ring buffer. Called once per
 * uploaded batch; all batches of one frame share the same slot and differ only
 * by the in-frame byte offset. Shared with glrender_instanced_compact.c
 * (COMPACT tier entry); module-private. */
void zcsr_gl_inst_bind_slot_attribs(zcsr_gl_renderer* r, size_t base) {
    const size_t stride = zcsr_tier_stride_bytes();
    const zcsr_tier_attr* attrs;
    size_t attr_count, k;
    inst_cache_vao(r, r->inst_current_mul && r->inst_vao_mul ? r->inst_vao_mul : r->inst_vao);
    glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
    attrs = zcsr_active_attrs(&attr_count);
    for (k = 0; k < attr_count; ++k) {
        if (r->inst_current_mul && attrs[k].location > 5) continue;
        glEnableVertexAttribArray(attrs[k].location);
#if ZCSR_LAYOUT_USES_PACKED_ATTR
        const void* off = (void*)(base + attrs[k].offset);
        if (attrs[k].type == ZCSR_ATTR_UINT) {
            if (z_attrib_i_pointer) {
                z_attrib_i_pointer(attrs[k].location, attrs[k].count, GL_UNSIGNED_INT,
                                   (GLsizei)stride, off);
            }
        } else {
            glVertexAttribPointer(attrs[k].location, attrs[k].count, GL_FLOAT, GL_FALSE,
                                  (GLsizei)stride, off);
        }
#else
        glVertexAttribPointer(attrs[k].location, attrs[k].count, GL_FLOAT, GL_FALSE,
                              (GLsizei)stride, (void*)(base + attrs[k].offset));
#endif
        glVertexAttribDivisor(attrs[k].location, 1);
    }
}

#if ZCSR_LAYOUT_HAS_PLAIN
/* Plain ring: re-point the five per-instance arrays at this batch's slot slice.
 * The plain VAO stores the corner attrib; the instance VBO base moves with the
 * in-frame byte offset, so the pointers must be rebound to `base` each batch. */
static void zcsr_gl_plain_bind_slot_attribs(zcsr_gl_renderer* r, size_t base) {
    const size_t stride = sizeof(zcsr_gl_instance_plain);
    inst_cache_vao(r, r->plain_vao);
    glBindBuffer(GL_ARRAY_BUFFER, r->plain_vbo);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, (GLsizei)stride, (void*)(base + 0));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, (GLsizei)stride, (void*)(base + 8));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, (GLsizei)stride, (void*)(base + 16));
    glVertexAttribPointer(4, 1, GL_FLOAT, GL_FALSE, (GLsizei)stride, (void*)(base + 32));
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, (GLsizei)stride, (void*)(base + 36));
}
#endif

#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
/* Path A tint is interpolated in the same domain it is uploaded in. When the
 * caller keeps the default display-domain RGB, convert once on CPU; when the
 * caller selected the linear entry, copy verbatim. The fragment shader has no
 * display/linear branch in either case. */
static const zcsr_gl_instance* zcsr_gl_stage_tint_linear(zcsr_gl_renderer* r,
                                                         const zcsr_gl_instance* instances,
                                                         size_t count) {
    size_t i;
    const zcsr_color_pipeline_desc* p;
    if (ZCSR_COLOR_TIER == ZCSR_COLOR_OPT_DIRECT_SRGB) return instances;
    if (r->path_a_tint_linear) return instances;
    if (instances != r->inst_stage) {
        memcpy(r->inst_stage, instances, count * sizeof(*instances));
    }
    p = r->color_pipeline != NULL ? r->color_pipeline : zcsr_color_pipeline_default();
    for (i = 0u; i < count; ++i) {
        r->inst_stage[i].r = zcsr_color_pipeline_to_linear(p, r->inst_stage[i].r);
        r->inst_stage[i].g = zcsr_color_pipeline_to_linear(p, r->inst_stage[i].g);
        r->inst_stage[i].b = zcsr_color_pipeline_to_linear(p, r->inst_stage[i].b);
    }
    return r->inst_stage;
}

/* Generic-entry upload helper (FULL / POS_UV tiers only). The COMPACT tier has
 * its own entry that gathers 36 B records directly; it never calls this
 * staging function and never converts a 168 B record. */
static bool zcsr_gl_draw_instances_prepared(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                             const zcsr_gl_instance* instances, size_t count) {
    const size_t stride = zcsr_tier_stride_bytes();
    size_t offset = 0u;
    bool diag_mode = false;
    const void* upload_src = NULL;
    size_t need;
    if (!zcsr_inst_ring_reserve(r, count, stride, &offset, &diag_mode)) return false;
    if (count == 0u) return true;
    need = count * stride;

    if (!diag_mode) {
#if ZCSR_LAYOUT_IS_POS_UV
        /* Compact 32 B staging: the VBO never holds the full 168 B descriptor.
         * File-scope BSS, not part of zcsr_gl_renderer; valid only under the
         * single renderer/context contract (DEV-004). */
        static zcsr_instance_pos_uv pos_stage[ZCSR_GL_MAX_INSTANCES];
        size_t k;
        for (k = 0; k < count; ++k) {
            pos_stage[k].cx = instances[k].cx;
            pos_stage[k].cy = instances[k].cy;
            pos_stage[k].w  = instances[k].w;
            pos_stage[k].h  = instances[k].h;
            pos_stage[k].u0 = instances[k].u0;
            pos_stage[k].v0 = instances[k].v0;
            pos_stage[k].u1 = instances[k].u1;
            pos_stage[k].v1 = instances[k].v1;
        }
        upload_src = pos_stage;
#else
        upload_src = zcsr_gl_stage_tint_linear(r, instances, count);
#endif
    }

    glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
    if (!diag_mode) {
        if (!r->inst_persist_ready && r->inst_orphan) {
            const size_t slot_count = zcsr_inst_slot_count(r);
            size_t slot_cap = 0;
            size_t ring_bytes = 0;
            if (!zcsr_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, stride, &slot_cap) ||
                !zcsr_size_mul(slot_count, slot_cap, &ring_bytes) ||
                !zcsr_size_fits_glsizeiptr(ring_bytes)) {
                return zcsr_ring_latch(r, "orphan reallocation size invalid");
            }
            /* Degraded DynamicDraw orphan: discard the whole 8-slot store and
             * all slot contents before the partial upload. */
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)ring_bytes, NULL, GL_STREAM_DRAW);
        }
        if (r->inst_persist_ready) {
            /* Persistent coherent mapping: write the slot straight into the
             * resident mapped range; no per-batch BufferSubData driver copy and
             * no implicit sync (coherent visibility). */
            memcpy((char*)r->inst_persist_map + offset, upload_src, need);
            ++r->stat_inst_map_writes;
        } else {
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)offset, (GLsizeiptr)need,
                            upload_src);
            ++r->stat_inst_upload_calls;   /* ruling 9: BufferSubData calls on the active ring */
        }
        r->stat_inst_upload_bytes += need;
    }
    zcsr_gl_inst_bind_slot_attribs(r, offset);
    inst_cache_tex0(r, texture);
    glDrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)count);
    if (diag_mode) r->inst_diag_drew = true;
    return true;
}
#endif

#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
/* Set up the shared instanced GL state once for a sequence of texture runs.
 * Generic (FULL / POS_UV) entry only; the COMPACT entry has its own state setup. */
static bool zcsr_gl_instanced_begin_state(zcsr_gl_renderer* r, bool multiply_only) {
    unsigned int program;
    int uniform_view, uniform_tex, uniform_ramp;
    if (!r || r->render_failed) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_bind_active_target(r)) return false;
    inst_cache_viewport(r);
    if (multiply_only && r->inst_program_mul) {
        program = r->inst_program_mul;
        uniform_view = r->inst_uniform_view_mul;
        uniform_tex = r->inst_uniform_tex_mul;
        uniform_ramp = r->inst_uniform_ramp_mul;   /* ruling 10: bind whichever program */
    } else {
        program = r->inst_program;
        uniform_view = r->inst_uniform_view;
        uniform_tex = r->inst_uniform_tex;
        uniform_ramp = r->inst_uniform_ramp;
    }
    inst_cache_program(r, program, uniform_view, uniform_tex, uniform_ramp);
    inst_cache_tex1(r, r->color_ramp_tex);
    glActiveTexture(GL_TEXTURE0);
    r->inst_current_mul = (program == r->inst_program_mul);
    return true;
}
#endif

/* Shared with glrender_instanced_compact.c (COMPACT tier entry); module-private. */
void zcsr_gl_instanced_end_state(zcsr_gl_renderer* r) {
    if (!r) return;
    if (r->render_failed) return;
    glBindVertexArray(0);
    /* Mirror the VAO unbind: program / texture / viewport stay bound. */
    r->st_cache_vao = 0;
    r->st_vao_valid = true;
}

#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
#if ZCSR_DEBUG_VALIDATE
/* Write-side sanitize: finite + range checks for one instance. Compiled only
 * when ZCSR_DEBUG_VALIDATE is non-zero; a Release build omits this entire block,
 * so the shipping path carries no per-instance isfinite scan over the 168 B
 * struct. Validation runs once per instance at the submission boundary, not on
 * every draw pass. */
static bool zcsr_gl_instance_sanitize(const zcsr_gl_instance* in) {
    if (!in) return false;
    if (!isfinite(in->cx) || !isfinite(in->cy) || !isfinite(in->w) || !isfinite(in->h) ||
        !isfinite(in->u0) || !isfinite(in->v0) || !isfinite(in->u1) || !isfinite(in->v1) ||
        !isfinite(in->r) || !isfinite(in->g) || !isfinite(in->b) || !isfinite(in->a) ||
        !isfinite(in->rotation) || !isfinite(in->amount) || !isfinite(in->mode) ||
        !isfinite(in->recolor.hue_source) || !isfinite(in->recolor.hue_target) ||
        !isfinite(in->recolor.hue_width) || !isfinite(in->recolor.hue_amount) ||
        !isfinite(in->recolor.ramp_row) || !isfinite(in->recolor.ramp_amount) ||
        !isfinite(in->recolor.ramp_mode) || !isfinite(in->recolor.ramp_luma) ||
        !isfinite(in->recolor.glow_r) || !isfinite(in->recolor.glow_g) ||
        !isfinite(in->recolor.glow_b) || !isfinite(in->recolor.glow_amount) ||
        !isfinite(in->recolor.sat_boost) || !isfinite(in->recolor.sat_floor) ||
        !isfinite(in->recolor.value_gain) || !isfinite(in->recolor.value_contrast) ||
        !isfinite(in->recolor.emiss_r) || !isfinite(in->recolor.emiss_g) ||
        !isfinite(in->recolor.emiss_b) || !isfinite(in->recolor.emiss_amount) ||
        !isfinite(in->recolor.rim_r) || !isfinite(in->recolor.rim_g) ||
        !isfinite(in->recolor.rim_b) || !isfinite(in->recolor.rim_amount) ||
        !isfinite(in->z)) return false;
    if (in->recolor.hue_amount < 0.0f || in->recolor.hue_amount > 1.0f ||
        in->recolor.ramp_amount < 0.0f || in->recolor.ramp_amount > 1.0f ||
        in->recolor.ramp_mode < 0.0f || in->recolor.ramp_mode > 1.0f ||
        in->recolor.ramp_luma < 0.0f || in->recolor.ramp_luma > 1.0f ||
        in->recolor.glow_amount < 0.0f || in->recolor.glow_amount > 1.0f ||
        in->recolor.sat_boost < 0.0f || in->recolor.sat_boost > 1.0f ||
        in->recolor.sat_floor < 0.0f || in->recolor.sat_floor > 1.0f ||
        in->recolor.value_gain < -1.0f || in->recolor.value_gain > 1.0f ||
        in->recolor.value_contrast < -1.0f || in->recolor.value_contrast > 1.0f ||
        in->recolor.emiss_amount < 0.0f || in->recolor.emiss_amount > 4.0f ||
        in->recolor.rim_amount < 0.0f || in->recolor.rim_amount > 2.0f) return false;
    if (in->recolor.hue_amount > 0.0f && in->recolor.hue_width < 0.0f) return false;
    if (in->recolor.ramp_amount > 0.0f && in->recolor.ramp_row < 0.0f) return false;
    if (in->recolor.glow_r < 0.0f || in->recolor.glow_r > 1.0f ||
        in->recolor.glow_g < 0.0f || in->recolor.glow_g > 1.0f ||
        in->recolor.glow_b < 0.0f || in->recolor.glow_b > 1.0f) return false;
    if (in->recolor.emiss_r < 0.0f || in->recolor.emiss_r > 1.0f ||
        in->recolor.emiss_g < 0.0f || in->recolor.emiss_g > 1.0f ||
        in->recolor.emiss_b < 0.0f || in->recolor.emiss_b > 1.0f) return false;
    if (in->recolor.rim_r < 0.0f || in->recolor.rim_r > 1.0f ||
        in->recolor.rim_g < 0.0f || in->recolor.rim_g > 1.0f ||
        in->recolor.rim_b < 0.0f || in->recolor.rim_b > 1.0f) return false;
    return in->w > 0.0f && in->h > 0.0f;
}
#endif

/* Multiply-only eligibility: a batch can take the slim mul program only when
 * every instance is plain multiply with no recolor stage active. */
static bool zcsr_gl_instance_is_mul(const zcsr_gl_instance* in) {
    return in->mode == (float)ZCSR_MOD_MULTIPLY &&
           in->recolor.hue_amount <= 0.0f &&
           in->recolor.ramp_amount <= 0.0f &&
           in->recolor.glow_amount <= 0.0f &&
           in->recolor.sat_boost <= 0.0f &&
           in->recolor.sat_floor <= 0.0f &&
           fabsf(in->recolor.value_gain) <= 0.0f &&
           fabsf(in->recolor.value_contrast) <= 0.0f &&
           in->recolor.emiss_amount <= 0.0f &&
           in->recolor.rim_amount <= 0.0f;
}

/* Batch-level classification for the dedicated MULTIPLY program. The program
 * has no mode/optional-stage branch; it is only safe when EVERY record in the
 * batch is the plain multiply case. One linear pass here lets all later chunks
 * share one begin_state call without per-run program switches. */
static bool zcsr_gl_batch_is_mul(const zcsr_gl_instance* instances, size_t count) {
    size_t i;
    if (instances == NULL || count == 0u) return false;
    for (i = 0u; i < count; ++i) {
        if (!zcsr_gl_instance_is_mul(&instances[i])) return false;
    }
    return true;
}

static bool zcsr_gl_runs_are_mul(const zcsr_gl_sorted_run* runs, size_t run_count) {
    size_t i;
    if (runs == NULL || run_count == 0u) return false;
    for (i = 0u; i < run_count; ++i) {
        if (!zcsr_gl_batch_is_mul(runs[i].instances, runs[i].count)) return false;
    }
    return true;
}

/* Ruling 6 / C2: POS_UV compiles only center / size / UV. The only compatible
 * entry is a plain axis-aligned white multiply with no rotation, blend amount,
 * tint or recolor stage — anything the 32 B record does not carry must fail loud. */
static bool zcsr_gl_instance_pos_uv_compatible(const zcsr_gl_instance* in) {
    return zcsr_gl_instance_is_mul(in) &&
           in->rotation == 0.0f &&
           in->amount == 0.0f &&
           in->r == 1.0f && in->g == 1.0f && in->b == 1.0f && in->a == 1.0f;
}

/* Ruling 8 / B2: any optional stage the DIRECT_SRGB slim fragment does not
 * compile (hue / ramp / glow / chroma conditioning / emiss / rim). */
static bool zcsr_gl_instance_recolor_active(const zcsr_gl_instance* in) {
    return in->recolor.hue_amount > 0.0f ||
           in->recolor.ramp_amount > 0.0f ||
           in->recolor.glow_amount > 0.0f ||
           in->recolor.sat_boost > 0.0f ||
           in->recolor.sat_floor > 0.0f ||
           in->recolor.value_gain != 0.0f ||
           in->recolor.value_contrast != 0.0f ||
           in->recolor.emiss_amount > 0.0f ||
           in->recolor.rim_amount > 0.0f;
}

/* Ruling 2 predicate: the quad lies completely outside the current viewport
 * (or has no area). Reads only the 32 B prefix fields. */
static bool zcsr_gl_inst_offscreen(const zcsr_gl_renderer* r, const zcsr_gl_instance* in) {
    float l, t, rr, b;
    if (in->w <= 0.0f || in->h <= 0.0f) return true;
    l = in->cx - in->w * 0.5f;
    t = in->cy - in->h * 0.5f;
    rr = l + in->w;
    b = t + in->h;
    return l >= (float)r->width || rr <= 0.0f ||
           t >= (float)r->height || b <= 0.0f;
}

/* Pass 1 (write-side gate): classify inside the existing select traversal —
 * the dead / offscreen / alpha0 counters are accumulated here with no second
 * scan. Retained indices go to the 4 B index array and the culling bitmap.
 * *out_mul receives the multiply-only classification; *out_skipped the rejected
 * count. Returns the retained count. */
static size_t zcsr_gl_select_instances(zcsr_gl_renderer* r,
                                       const zcsr_gl_instance* instances,
                                       size_t count,
                                       bool* out_mul, size_t* out_skipped) {
    size_t retained = 0, skipped = 0, i;
    size_t dead = 0, offscreen = 0, alpha0 = 0;
    bool mul = true;
    float culled_ratio;
    /* Both predicates live in this non-compact block; reference them even when
     * the other tier's #if is inactive, so -Werror sees them as used. */
    (void)zcsr_gl_instance_pos_uv_compatible;
    (void)zcsr_gl_instance_recolor_active;
    if (count > ZCSR_CULL_BITMAP_CAPACITY) {
        ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_ERROR, "glrender",
            "instance select received %zu > %d; caller must batch",
            count, (int)ZCSR_CULL_BITMAP_CAPACITY);
        return 0;
    }
    zcsr_bitmap_clear(r->inst_vis, ZCSR_CULL_BITMAP_CAPACITY);
    for (i = 0; i < count; ++i) {
        const zcsr_gl_instance* in = &instances[i];
        bool drop = false;
#if ZCSR_DEBUG_VALIDATE
        if (!zcsr_gl_instance_sanitize(in)) {
            ++dead;
            ++skipped;
            drop = true;
        }
#endif
        /* Error-path consistency: a ramp-weighted instance with no atlas bound
         * cannot sample a valid row. Skip that instance; never drop the frame. */
        if (!drop && in->recolor.ramp_amount > 0.0f && r->color_ramp_tex == 0u) {
            ++dead;
            ++skipped;
            drop = true;
        }
#if ZCSR_COLOR_TIER == ZCSR_COLOR_OPT_DIRECT_SRGB
        /* B2: the slim DIRECT_SRGB fragment compiles no recolor/ramp/glow/
         * emiss/rim stage. Reject such an instance with a one-time ERROR
         * instead of silently drawing the untransformed (wrong) color. The
         * whole block is compiled out in the LINEAR_HDR default tier. */
        if (!drop && zcsr_gl_instance_recolor_active(in)) {
            ++dead;
            ++skipped;
            drop = true;
            ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_ERROR, "glrender",
                "DIRECT_SRGB tier: recolor/ramp/emiss/rim stage is not compiled; instance rejected (no silent recolor)");
        }
#endif
#if ZCSR_LAYOUT_IS_POS_UV
        /* C2: the 32 B record carries no mode/amount/tint/rotation/recolor.
         * Reject such an instance with a one-time ERROR instead of silently
         * dropping the transform or drawing a white-wrong quad. Compiled out
         * in the FULL default tier. */
        if (!drop && !zcsr_gl_instance_pos_uv_compatible(in)) {
            ++dead;
            ++skipped;
            drop = true;
            ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_ERROR, "glrender",
                "POS_UV tier: mode/amount/tint/rotation/recolor stage is not compiled; instance rejected (no silent drop)");
        }
#endif
        if (!drop && zcsr_gl_inst_offscreen(r, in)) ++offscreen;
        if (!drop && in->a <= 0.0f) ++alpha0;
        if (drop) continue;
        if (!zcsr_gl_instance_is_mul(in)) mul = false;
        r->inst_sel[retained++] = (uint32_t)i;
        zcsr_bitmap_set(r->inst_vis, i);
    }
    r->stat_inst_scanned += count;
    r->stat_inst_skipped += skipped;
    r->stat_inst_dead += dead;
    r->stat_inst_offscreen += offscreen;
    r->stat_inst_alpha0 += alpha0;

    /* Gate (ruling 2): single threshold macro, unlikely branch, no per-frame
     * bool switch. Below the ratio the bitmap path keeps every live candidate;
     * at/above it the index-only full-cull sweep drops offscreen / alpha0
     * candidates in a second pass that walks only the 4 B index array. */
    culled_ratio = (count > 0u)
        ? (float)(dead + offscreen + alpha0) / (float)count : 0.0f;
    if (ZCSR_UNLIKELY(culled_ratio >= ZCSR_CULL_FULL_SCAN_RATIO)) {
        size_t w = 0, k;
        r->stat_inst_cull_path = 1;
        for (k = 0; k < retained; ++k) {
            const zcsr_gl_instance* q = &instances[r->inst_sel[k]];
            if (zcsr_gl_inst_offscreen(r, q) || q->a <= 0.0f) continue;
            r->inst_sel[w++] = r->inst_sel[k];
        }
        retained = w;
    } else {
        r->stat_inst_cull_path = 0;
    }

    if (out_mul) *out_mul = mul;
    if (out_skipped) *out_skipped = skipped;
    if (skipped > 0u) {
        /* One-time warning: static atomic latch at this call site, so a bad
         * batch never floods the log frame after frame. */
        ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_WARN, "glrender",
                      "draw_instances: %zu instance(s) skipped (invalid / unbound ramp); frame not dropped",
                      skipped);
    }
    return retained;
}

/* Pass 2: walk the 4 B index array and gather one upload chunk at a time. The
 * second pass touches only uint32 indices (4 B each); it never re-scans the
 * 168 B instance structs. */
static size_t zcsr_gl_draw_selected(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                     const zcsr_gl_instance* instances,
                                     size_t retained, bool* out_refused) {
    size_t done = 0, submitted = 0;
    if (out_refused) *out_refused = false;
    if (!r || !instances || retained == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    while (done < retained) {
        size_t n = retained - done;
        size_t k;
        if (n > (size_t)ZCSR_GL_MAX_INSTANCES) n = (size_t)ZCSR_GL_MAX_INSTANCES;
        for (k = 0; k < n; ++k) {
            r->inst_stage[k] = instances[r->inst_sel[done + k]];
        }
        if (!zcsr_gl_draw_instances_prepared(r, texture, r->inst_stage, n)) {
            if (out_refused) *out_refused = true;
            break;
        }
        submitted += n;
        done += n;
    }
    r->stat_inst_touch_bytes += retained * sizeof(uint32_t);
    return submitted;
}

/* Draw one texture run, splitting it into upload-cap-sized chunks. Shared state
 * (framebuffer/program/VAO) is already set by the caller. Returns submitted count. */
static size_t zcsr_gl_draw_run_batched(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                       const zcsr_gl_instance* instances, size_t count,
                                       bool* out_refused) {
    size_t done = 0, submitted = 0;
    if (out_refused) *out_refused = false;
    if (!r || !instances || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    while (done < count) {
        size_t n = count - done;
        size_t retained;
        bool refused = false;
        if (n > ZCSR_CULL_BITMAP_CAPACITY) n = ZCSR_CULL_BITMAP_CAPACITY;
        retained = zcsr_gl_select_instances(r, instances + done, n, NULL, NULL);
        submitted += zcsr_gl_draw_selected(r, texture, instances + done, retained, &refused);
        done += n;
        if (refused) {
            if (out_refused) *out_refused = true;
            break;
        }
    }
    return submitted;
}

size_t zcsr_gl_draw_instances(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                              const zcsr_gl_instance* instances, size_t count) {
    size_t done = 0, submitted = 0;
    if (!r || r->render_failed || !instances || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_instanced_begin_state(r, zcsr_gl_batch_is_mul(instances, count))) return 0;
    while (done < count) {
        size_t n = count - done;
        size_t retained;
        bool refused = false;
        if (n > ZCSR_CULL_BITMAP_CAPACITY) n = ZCSR_CULL_BITMAP_CAPACITY;
        retained = zcsr_gl_select_instances(r, instances + done, n, NULL, NULL);
        submitted += zcsr_gl_draw_selected(r, texture, instances + done, retained, &refused);
        done += n;
        if (refused) break;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

/* No-cull sibling entry: the caller guarantees all `count` instances are
 * visible. No select, no per-instance bitmap test, no gather/reorder — the
 * 168 B records are uploaded consecutively and drawn in submission order. It
 * reuses the same slot/orphan/upload/bind/draw state machine as the generic
 * entry (zcsr_gl_draw_instances_prepared); there is no second copy of that
 * state machine and no extra entry parameter. The game chooses which of the
 * two entries to call; the engine never routes between them. */
size_t zcsr_gl_draw_instances_visible(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                      const zcsr_gl_instance* instances, size_t count) {
    size_t done = 0, submitted = 0;
    if (!r || r->render_failed || !instances || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    if (!zcsr_gl_instanced_begin_state(r, zcsr_gl_batch_is_mul(instances, count))) return 0;
    while (done < count) {
        size_t n = count - done;
        if (n > (size_t)ZCSR_GL_MAX_INSTANCES) n = (size_t)ZCSR_GL_MAX_INSTANCES;
        if (!zcsr_gl_draw_instances_prepared(r, texture, instances + done, n)) break;
        submitted += n;
        done += n;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

/* Shared GL state for the plain entry: make current / active target / viewport /
 * plain program / uniforms. No ramp sampler and no second texture unit. */
static bool zcsr_gl_plain_begin_state(zcsr_gl_renderer* r) {
    if (!r || r->render_failed) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_bind_active_target(r)) return false;
    inst_cache_viewport(r);
    inst_cache_program(r, r->plain_program, r->plain_uniform_view,
                       r->plain_uniform_tex, -1);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

/* No plain_run / chunk entry: measured 65 draw of 1,023 against 1 draw of
 * 65,535 was equal (0.835 vs 0.833 ms), so splitting has zero benefit and
 * negative ROI. One call carries the whole range; the only split left is the
 * internal ZCSR_GL_MAX_INSTANCES chunking above, which the caller cannot tune. */

/* Plain instanced entry: 4-vertex GL_TRIANGLE_STRIP, per-instance center /
 * size / UV / rotation / alpha. No cull, no select, no bitmap test, no
 * gather/reorder, no sort. Records are uploaded consecutively into the plain
 * ring and drawn in submission order. A batch larger than
 * ZCSR_GL_MAX_INSTANCES splits into consecutive chunks; no record is dropped. */
size_t zcsr_gl_draw_instances_plain(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                    const zcsr_gl_instance_plain* records, size_t count) {
    const size_t stride = sizeof(zcsr_gl_instance_plain);
    size_t done = 0, submitted = 0;
    size_t plain_slot_cap;
    if (!r || r->render_failed || !records || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    if (!zcsr_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, stride, &plain_slot_cap)) return 0;
    if (!zcsr_gl_plain_begin_state(r)) return 0;
    while (done < count) {
        size_t n = count - done;
        size_t base;
        size_t off;
        size_t need;
        if (n > (size_t)ZCSR_GL_MAX_INSTANCES) n = (size_t)ZCSR_GL_MAX_INSTANCES;
        need = n * stride;
        if (r->plain_frame_off > plain_slot_cap ||
            need > plain_slot_cap - r->plain_frame_off) {
            /* Mid-frame wrap: rotate the plain slot, reset offset, warn once.
             * In-flight slots may be overwritten; the plain ring has no
             * tearing/overwrite guarantee and uses no fences or GPU waits. */
            r->plain_slot = (r->plain_slot + 1u) % (unsigned int)ZCSR_GL_INSTANCE_SLOTS;
            r->plain_frame_off = 0u;
            ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_WARN, "glrender",
                "plain instance ring wrapped mid-frame: slot=%u chunk=%zu bytes",
                r->plain_slot, need);
        }
        off = r->plain_frame_off;
        base = (size_t)r->plain_slot * plain_slot_cap + off;
        r->plain_frame_off = off + need;

        glBindBuffer(GL_ARRAY_BUFFER, r->plain_vbo);
        glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)base, (GLsizeiptr)need,
                        records + done);
        zcsr_gl_plain_bind_slot_attribs(r, base);
        inst_cache_tex0(r, texture);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)n);
        submitted += n;
        done += n;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

#endif /* generic (FULL / POS_UV) entry chain */

/* COMPACT 36 B entry chain (zcsr_gl_draw_instances_compact) and its private
 * select / begin-state / upload-draw helpers live in
 * glrender_instanced_compact.c. That TU compiles only for the COMPACT layout
 * tier; this TU holds the shared instanced layer and the generic 168 B chain.
 */

void zcsr_gl_set_instance_upload(zcsr_gl_renderer* r, bool enabled) {
    if (r) r->inst_skip_upload = !enabled;
}

void zcsr_gl_set_instance_orphan(zcsr_gl_renderer* r, bool enabled) {
    if (r) r->inst_orphan = enabled;
}

/* Instanced-path diagnostics (rulings 1/2/3/4/9). Read-only getters for probes
 * and tests; counters accumulate since renderer creation and are cleared by
 * the reset call. Getters return 0 on a NULL renderer. */
size_t zcsr_gl_instance_scanned(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_scanned : 0u;
}

size_t zcsr_gl_instance_touch_bytes(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_touch_bytes : 0u;
}

size_t zcsr_gl_instance_upload_bytes(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_upload_bytes : 0u;
}

size_t zcsr_gl_instance_skipped(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_skipped : 0u;
}

size_t zcsr_gl_instance_dead(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_dead : 0u;
}

size_t zcsr_gl_instance_offscreen(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_offscreen : 0u;
}

size_t zcsr_gl_instance_alpha0(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_alpha0 : 0u;
}

int zcsr_gl_instance_cull_path(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_cull_path : 0;
}

size_t zcsr_gl_instance_upload_calls(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_upload_calls : 0u;
}

size_t zcsr_gl_instance_map_writes(const zcsr_gl_renderer* r) {
    return r ? r->stat_inst_map_writes : 0u;
}

bool zcsr_gl_instance_persistent_ready(const zcsr_gl_renderer* r) {
    return r && r->inst_persist_ready;
}

void zcsr_gl_instance_stats_reset(zcsr_gl_renderer* r) {
    if (!r) return;
    r->stat_inst_scanned = 0u;
    r->stat_inst_touch_bytes = 0u;
    r->stat_inst_upload_bytes = 0u;
    r->stat_inst_skipped = 0u;
    r->stat_inst_dead = 0u;
    r->stat_inst_offscreen = 0u;
    r->stat_inst_alpha0 = 0u;
    r->stat_inst_cull_path = 0;
    r->stat_inst_upload_calls = 0u;
    r->stat_inst_map_writes = 0u;
}

void zcsr_gl_set_color_ramp(zcsr_gl_renderer* r, zcsr_gl_texture texture, int rows) {
    zcsr_gl_tex_entry* e;
    if (!r) return;
    if (texture == 0) {
        r->color_ramp_tex = 0;
        r->color_ramp_rows = 0;
        return;
    }
    if (rows < 1 || !zcsr_gl_tex_path_a_compatible(r, texture)) {
        ZCSR_LOG_ERROR("glrender", "set_color_ramp: invalid ramp texture=%u rows=%d",
                       (unsigned)texture, rows);
        return;
    }
    e = zcsr_gl_find_tex(r, texture);
    if (!e || e->h < rows) {
        ZCSR_LOG_ERROR("glrender",
                       "set_color_ramp: ramp must be at least `rows` high (tex=%u h=%d rows=%d)",
                       (unsigned)texture, e ? e->h : 0, rows);
        return;
    }
    r->color_ramp_tex = texture;
    r->color_ramp_rows = rows;
}

/* ===========================================================================================
 * Sort pipeline stage: 4 B key + 4 B index order, pure CPU, no heap.
 * The public wrappers keep the original in-place contract so existing
 * callers and contract tests are unaffected.
 * =========================================================================================== */

static uint32_t zcsr_key_tex(const zcsr_gl_instance* in) { return in->tex; }

/* Map a float to a monotonic uint32 key, then invert for descending (far z first). */
static uint32_t zcsr_key_z_desc(const zcsr_gl_instance* in) {
    uint32_t u;
    uint32_t k;
    memcpy(&u, &in->z, 4);
    k = (u & 0x80000000u) ? ~u : (u | 0x80000000u);
    return ~k;
}

/* Run the sort stage over `items[0..n)` using `key_of`, then apply the resulting
 * stable permutation in place. `temp` is the caller-provided scratch of at least
 * count*sizeof(instance) bytes; the stage uses only n*4 B order, n*4 B radix
 * scratch and n*4 B keys from its front (12 n*4 B total, well inside the
 * 168 B-per-instance contract). The permutation is written back by cycle
 * rotation, so no second 168 B scratch is required. */
static void zcsr_gl_stage_sort(zcsr_gl_instance* items, size_t n, void* temp,
                               uint32_t (*key_of)(const zcsr_gl_instance*)) {
    uint32_t* order;
    uint32_t* scratch;
    uint32_t* keys;
    size_t i;
    if (n < 2u) return;
    order = (uint32_t*)temp;
    scratch = order + n;
    keys = scratch + n;
    for (i = 0; i < n; ++i) keys[i] = key_of(&items[i]);
    zcsr_sort_instance_order(keys, order, scratch, n);
    /* In-place cycle rotation: order[i] is the source slot that belongs at i.
     * Traverse each cycle, shifting values forward and restoring the saved
     * head at the cycle tail; slots are marked fixed as the loop goes. */
    for (i = 0; i < n; ++i) {
        if (order[i] == (uint32_t)i) continue;
        zcsr_gl_instance saved = items[i];
        uint32_t cur = (uint32_t)i;
        while (order[cur] != (uint32_t)i) {
            uint32_t nxt = order[cur];
            items[cur] = items[nxt];
            order[cur] = cur;
            cur = nxt;
        }
        items[cur] = saved;
        order[cur] = cur;
    }
}

static bool zcsr_scratch_ok(size_t count, size_t temp_bytes) {
    if (count == 0) return true;
    if (count > ((size_t)-1) / sizeof(zcsr_gl_instance)) return false;
    return temp_bytes >= count * sizeof(zcsr_gl_instance);
}

size_t zcsr_sort_instances(zcsr_gl_instance* instances, size_t count, void* temp, size_t temp_bytes) {
    size_t runs = 1u, i;
    if (!instances || !temp || count == 0) return 0;
    if (!zcsr_scratch_ok(count, temp_bytes)) return 0;
    zcsr_gl_stage_sort(instances, count, temp, zcsr_key_tex);
    for (i = 1; i < count; ++i) {
        if (instances[i].tex != instances[i - 1].tex) ++runs;
    }
    return count == 0u ? 0u : runs;
}

void zcsr_instance_run(const zcsr_gl_instance* sorted, size_t count, size_t run_index,
                       zcsr_gl_texture* out_texture, size_t* out_start, size_t* out_len) {
    size_t runs = 0, start = 0, i;
    if (!sorted || !out_texture || !out_start || !out_len) return;
    for (i = 0; i <= count; ++i) {
        if (i == count || (i > 0 && sorted[i].tex != sorted[i - 1].tex)) {
            if (runs == run_index) {
                *out_texture = sorted[start].tex;
                *out_start = start;
                *out_len = i - start;
                return;
            }
            ++runs;
            start = i;
        }
    }
    *out_texture = 0;
    *out_start = 0;
    *out_len = 0;
}

#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
/* 168 B-record submission conveniences. Generic-tier only: these feed the
 * general entry chain (select / prepared / draw_run_batched), which does not
 * exist in the COMPACT tier. No symbols are produced for them there. */
size_t zcsr_gl_submit_instance_batch(zcsr_gl_renderer* r, zcsr_gl_instance* instances,
                                     size_t count, void* temp, size_t temp_bytes) {
    size_t i, submitted = 0;
    if (!r || !instances || !temp || count == 0) return 0;
    if (!zcsr_scratch_ok(count, temp_bytes)) return 0;
    zcsr_sort_instances(instances, count, temp, temp_bytes);

    /* Shared GL state once for all texture runs (O2: state hoisting). Walk the
     * already sorted array once: zcsr_instance_run is a random-access query
     * (O(n) per call), so calling it per run would make this O(runs*count). */
    if (!zcsr_gl_instanced_begin_state(r, zcsr_gl_batch_is_mul(instances, count))) return 0;
    i = 0;
    while (i < count) {
        zcsr_gl_texture tex = instances[i].tex;
        size_t start = i;
        bool refused = false;
        while (i < count && instances[i].tex == tex) ++i;
        submitted += zcsr_gl_draw_run_batched(r, tex, instances + start, i - start,
                                              &refused);
        if (refused) break;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

size_t zcsr_gl_submit_sorted_runs(zcsr_gl_renderer* r, const zcsr_gl_sorted_run* runs,
                                  size_t run_count) {
    size_t i, submitted = 0;
    if (!r || !runs || run_count == 0) return 0;
    if (!zcsr_gl_instanced_begin_state(r, zcsr_gl_runs_are_mul(runs, run_count))) return 0;
    for (i = 0; i < run_count; ++i) {
        bool refused = false;
        submitted += zcsr_gl_draw_run_batched(r, runs[i].texture,
                                              runs[i].instances, runs[i].count,
                                              &refused);
        if (refused) break;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}
#endif /* generic-tier 168 B submit conveniences */

/* ===========================================================================================
 * Full state sort (opaque vs translucent)
 * =========================================================================================== */

static int zcsr_is_translucent(const zcsr_gl_instance* in) {
    return in->has_alpha ||
           in->a < 0.9999f ||
           in->mode == (float)ZCSR_MOD_MIX || in->mode == (float)ZCSR_MOD_ADD;
}

size_t zcsr_sort_state(zcsr_gl_instance* instances, size_t count, void* temp, size_t temp_bytes,
                       size_t* out_opaque) {
    zcsr_gl_instance* scratch = temp;
    size_t i = 0, j = count;
    if (!instances || !temp || count == 0) {
        if (out_opaque) *out_opaque = 0;
        return 0;
    }
    /* Keep the scratch-size multiplication below in range on 32-bit size_t. */
    if (!zcsr_scratch_ok(count, temp_bytes)) {
        if (out_opaque) *out_opaque = 0;
        return 0;
    }
    /* partition: opaque to the front, translucent to the back */
    while (i < j) {
        if (zcsr_is_translucent(&instances[i])) {
            zcsr_gl_instance t;
            --j;
            t = instances[i]; instances[i] = instances[j]; instances[j] = t;
        } else {
            ++i;
        }
    }
    {
        size_t opaque = i;
        /* Tier gating: NONE keeps the opaque/translucent partition only, leaving the
         * draw order as submission order; KEY/FULL keep the existing two-stage sort
         * (opaque by texture ascending, translucent by z far-to-near). */
#if ZCSR_SORT_TIER != ZCSR_SORT_TIER_NONE
        if (opaque > 0)
            zcsr_gl_stage_sort(instances, opaque, scratch, zcsr_key_tex);
        if (count - opaque > 0)
            zcsr_gl_stage_sort(instances + opaque, count - opaque, scratch, zcsr_key_z_desc);
#else
        /* Sort stage compiled out: the caller scratch view stays unused here. */
        (void)scratch;
#endif
        if (out_opaque) *out_opaque = opaque;
        return opaque;
    }
}

#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
size_t zcsr_gl_submit_state(zcsr_gl_renderer* r, zcsr_gl_instance* instances, size_t count,
                            void* temp, size_t temp_bytes) {
    size_t opaque;
    size_t i, submitted = 0;
    if (!r || !instances || !temp || count == 0) return 0;
    if (!zcsr_scratch_ok(count, temp_bytes)) return 0;
    zcsr_sort_state(instances, count, temp, temp_bytes, &opaque);

    /* One shared state setup for both opaque and translucent runs. */
    if (!zcsr_gl_instanced_begin_state(r, zcsr_gl_batch_is_mul(instances, count))) return 0;

    /* opaque: draw in texture runs (order irrelevant) */
    i = 0;
    while (i < opaque) {
        size_t start = i;
        uint32_t tex = instances[i].tex;
        bool refused = false;
        while (i < opaque && instances[i].tex == tex) ++i;
        submitted += zcsr_gl_draw_run_batched(r, tex, instances + start, i - start,
                                              &refused);
        if (refused) {
            zcsr_gl_instanced_end_state(r);
            return submitted;
        }
    }
    /* translucent: back-to-front, gather only adjacent same-texture (z order preserved) */
    i = opaque;
    while (i < count) {
        size_t start = i;
        uint32_t tex = instances[i].tex;
        bool refused = false;
        while (i < count && instances[i].tex == tex) ++i;
        submitted += zcsr_gl_draw_run_batched(r, tex, instances + start, i - start,
                                              &refused);
        if (refused) break;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}
#endif /* generic-tier submit_state */
