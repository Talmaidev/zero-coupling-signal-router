/* glrender_instanced_compact.c — COMPACT 36 B instanced entry chain.
 *
 * Independent 36 B path: its own cull/select, its own same-format gather, its
 * own upload and draw. It does not call zcsr_gl_draw_instances, the generic
 * prepared staging helper, or any 168 B record accessor. There is no 168 -> 36
 * conversion on this tier: the caller supplies packed 36 B records directly.
 *
 * The layout tier is a closed compile-time choice (render_tier.h). This TU
 * produces ONLY the COMPACT entry; the generic 168 B entry chain lives in
 * glrender_instanced.c. The tier symbol-absence contract
 * (tests/check_tier_symbol_absence.cmake) relies on this TU being excluded
 * from non-COMPACT assemblies: in a non-COMPACT build the archive must not
 * define zcsr_gl_draw_instances_compact at all.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if ZCSR_LAYOUT_IS_COMPACT

/* Module-private helpers implemented in glrender_instanced.c. These are shared
 * instanced-layer internals, not part of the public contract header; the
 * prototypes are kept here in the consuming TU (the module's internal header
 * is owned elsewhere and is not edited by this change). */
extern size_t zcsr_inst_slot_count(const zcsr_gl_renderer* r);
extern void inst_cache_viewport(zcsr_gl_renderer* r);
extern void inst_cache_program(zcsr_gl_renderer* r, unsigned int program,
                               int uni_view, int uni_tex, int uni_ramp);
extern void inst_cache_tex0(zcsr_gl_renderer* r, unsigned int tex);
extern void inst_cache_tex1(zcsr_gl_renderer* r, unsigned int tex);
extern void zcsr_gl_inst_bind_slot_attribs(zcsr_gl_renderer* r, size_t base);
extern void zcsr_gl_instanced_end_state(zcsr_gl_renderer* r);

static bool zcsr_compact_size_mul(size_t a, size_t b, size_t* out) {
    if (!out) return false;
    if (a != 0u && b > SIZE_MAX / a) return false;
    *out = a * b;
    return true;
}

static bool zcsr_compact_size_fits_glsizeiptr(size_t n) {
    return n <= (size_t)PTRDIFF_MAX;
}

/* Offscreen / zero-area test over a 36 B record: reads only cx, cy, w, h. */
static bool zcsr_gl_compact_offscreen(const zcsr_gl_renderer* r,
                                      const zcsr_instance_compact* in) {
    float l, t, rr, b;
    if (in->w <= 0.0f || in->h <= 0.0f) return true;
    l = in->cx - in->w * 0.5f;
    t = in->cy - in->h * 0.5f;
    rr = l + in->w;
    b = t + in->h;
    return l >= (float)r->width || rr <= 0.0f ||
           t >= (float)r->height || b <= 0.0f;
}

static uint32_t zcsr_gl_compact_alpha8(const zcsr_instance_compact* in) {
    return (in->pack >> ZCSR_COMPACT_PACK_ALPHA_SHIFT) & ZCSR_COMPACT_PACK_ALPHA_MASK;
}

/* Pass 1: cull/select over the 36 B records. Retained indices go to the 4 B
 * index array and the culling bitmap; the second pass walks only indices.
 * Counters keep the same semantics as the generic select; upload_bytes is
 * counted per 36 B record at upload time. */
static size_t zcsr_gl_compact_select(zcsr_gl_renderer* r,
                                     const zcsr_instance_compact* records,
                                     size_t count) {
    size_t retained = 0, i;
    size_t offscreen = 0, alpha0 = 0;
    float culled_ratio;
    if (count > ZCSR_CULL_BITMAP_CAPACITY) {
        ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_ERROR, "glrender",
            "compact select received %zu > %d; caller must batch",
            count, (int)ZCSR_CULL_BITMAP_CAPACITY);
        return 0;
    }
    zcsr_bitmap_clear(r->inst_vis, ZCSR_CULL_BITMAP_CAPACITY);
    for (i = 0; i < count; ++i) {
        const zcsr_instance_compact* in = &records[i];
        if (zcsr_gl_compact_offscreen(r, in)) ++offscreen;
        if (zcsr_gl_compact_alpha8(in) == 0u) ++alpha0;
        r->inst_sel[retained++] = (uint32_t)i;
        zcsr_bitmap_set(r->inst_vis, i);
    }
    r->stat_inst_scanned += count;
    r->stat_inst_offscreen += offscreen;
    r->stat_inst_alpha0 += alpha0;

    culled_ratio = (count > 0u)
        ? (float)(offscreen + alpha0) / (float)count : 0.0f;
    if (ZCSR_UNLIKELY(culled_ratio >= ZCSR_CULL_FULL_SCAN_RATIO)) {
        size_t w = 0, k;
        r->stat_inst_cull_path = 1;
        for (k = 0; k < retained; ++k) {
            const zcsr_instance_compact* q = &records[r->inst_sel[k]];
            if (zcsr_gl_compact_offscreen(r, q) ||
                zcsr_gl_compact_alpha8(q) == 0u) continue;
            r->inst_sel[w++] = r->inst_sel[k];
        }
        retained = w;
    } else {
        r->stat_inst_cull_path = 0;
    }
    return retained;
}

/* Shared GL state for the compact entry: make current / target / viewport /
 * program / uniforms. Plain white multiply with packed alpha matches the slim
 * multiply program when it was created at init. */
static bool zcsr_gl_compact_begin_state(zcsr_gl_renderer* r) {
    unsigned int program;
    int uniform_view, uniform_tex, uniform_ramp;
    if (!r || r->render_failed) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_bind_active_target(r)) return false;
    inst_cache_viewport(r);
    if (r->inst_program_mul) {
        program = r->inst_program_mul;
        uniform_view = r->inst_uniform_view_mul;
        uniform_tex = r->inst_uniform_tex_mul;
        uniform_ramp = r->inst_uniform_ramp_mul;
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

/* Pass 2: gather retained 36 B records by index (same-format copy, no field
 * conversion), upload the slot slice and draw. `stage` is a static no-heap
 * buffer; the 168 B inst_stage array is not carried in this tier. */
static size_t zcsr_gl_compact_upload_draw(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                          const zcsr_instance_compact* records,
                                          size_t retained, bool* out_refused) {
    static zcsr_instance_compact stage[ZCSR_GL_MAX_INSTANCES];
    const size_t stride = ZCSR_INSTANCE_STRIDE_COMPACT;
    size_t done = 0, submitted = 0;
    if (out_refused) *out_refused = false;
    if (!r || !records || retained == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    while (done < retained) {
        size_t n = retained - done;
        size_t k, offset = 0u;
        size_t need;
        bool diag_mode = false;
        if (n > (size_t)ZCSR_GL_MAX_INSTANCES) n = (size_t)ZCSR_GL_MAX_INSTANCES;
        if (!zcsr_inst_ring_reserve(r, n, stride, &offset, &diag_mode)) {
            if (out_refused) *out_refused = true;
            break;
        }
        need = n * stride;
        if (!diag_mode) {
            for (k = 0; k < n; ++k) {
                stage[k] = records[r->inst_sel[done + k]];
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
        if (!diag_mode) {
            if (!r->inst_persist_ready && r->inst_orphan) {
                const size_t slot_count = zcsr_inst_slot_count(r);
                size_t slot_cap = 0;
                size_t ring_bytes = 0;
                if (!zcsr_compact_size_mul((size_t)ZCSR_GL_MAX_INSTANCES, stride,
                                           &slot_cap) ||
                    !zcsr_compact_size_fits_glsizeiptr(slot_cap) ||
                    !zcsr_compact_size_mul(slot_count, slot_cap, &ring_bytes) ||
                    !zcsr_compact_size_fits_glsizeiptr(ring_bytes)) {
                    r->render_failed = true;
                    ZCSR_LOG_ERROR("glrender", "compact ring invalid size for orphan");
                    if (out_refused) *out_refused = true;
                    break;
                }
                glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)ring_bytes, NULL,
                             GL_STREAM_DRAW);
            }
            if (r->inst_persist_ready) {
                memcpy((char*)r->inst_persist_map + offset, stage, need);
                ++r->stat_inst_map_writes;
            } else {
                glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)offset,
                                (GLsizeiptr)need, stage);
                ++r->stat_inst_upload_calls;
            }
            r->stat_inst_upload_bytes += need;
        }
        zcsr_gl_inst_bind_slot_attribs(r, offset);
        inst_cache_tex0(r, texture);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)n);
        if (diag_mode) r->inst_diag_drew = true;
        submitted += n;
        done += n;
    }
    r->stat_inst_touch_bytes += retained * sizeof(uint32_t);
    return submitted;
}

size_t zcsr_gl_draw_instances_compact(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                      const zcsr_instance_compact* records, size_t count) {
    size_t done = 0, submitted = 0;
    if (!r || r->render_failed || !records || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_compact_begin_state(r)) return 0;
    while (done < count) {
        size_t n = count - done;
        size_t retained;
        bool refused = false;
        if (n > ZCSR_CULL_BITMAP_CAPACITY) n = ZCSR_CULL_BITMAP_CAPACITY;
        retained = zcsr_gl_compact_select(r, records + done, n);
        submitted += zcsr_gl_compact_upload_draw(r, texture, records + done, retained,
                                                  &refused);
        done += n;
        if (refused) break;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

#endif /* ZCSR_LAYOUT_IS_COMPACT */
