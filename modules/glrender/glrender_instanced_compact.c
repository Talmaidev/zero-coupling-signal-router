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

#if ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT

/* Module-private helpers implemented in glrender_instanced.c. These are shared
 * instanced-layer internals, not part of the public contract header; the
 * prototypes are kept here in the consuming TU (the module's internal header
 * is owned elsewhere and is not edited by this change). */
extern size_t zcsr_inst_slot_count(const zcsr_gl_renderer* r);
extern void inst_cache_viewport(zcsr_gl_renderer* r);
extern void inst_cache_program(zcsr_gl_renderer* r, unsigned int program,
                               int uni_view, int uni_tex, int uni_ramp);
extern void inst_cache_tex0(zcsr_gl_renderer* r, unsigned int tex);
extern void zcsr_gl_inst_bind_slot_attribs(zcsr_gl_renderer* r, size_t base);
extern void zcsr_gl_instanced_end_state(zcsr_gl_renderer* r);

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
    int uniform_view, uniform_tex;
    if (!r) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_bind_active_target(r)) return false;
    inst_cache_viewport(r);
    if (r->inst_program_mul) {
        program = r->inst_program_mul;
        uniform_view = r->inst_uniform_view_mul;
        uniform_tex = r->inst_uniform_tex_mul;
    } else {
        program = r->inst_program;
        uniform_view = r->inst_uniform_view;
        uniform_tex = r->inst_uniform_tex;
    }
    inst_cache_program(r, program, uniform_view, uniform_tex, -1);
    glActiveTexture(GL_TEXTURE0);
    r->inst_current_mul = (program == r->inst_program_mul);
    return true;
}

/* Pass 2: gather retained 36 B records by index (same-format copy, no field
 * conversion), upload the slot slice and draw. `stage` is a static no-heap
 * buffer; the 168 B inst_stage array is not carried in this tier. */
static size_t zcsr_gl_compact_upload_draw(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                          const zcsr_instance_compact* records,
                                          size_t retained) {
    static zcsr_instance_compact stage[ZCSR_GL_MAX_INSTANCES];
    const size_t stride = ZCSR_INSTANCE_STRIDE_COMPACT;
    const size_t slot_count = zcsr_inst_slot_count(r);
    size_t done = 0, submitted = 0;
    if (!r || !records || retained == 0 || texture == 0) return 0;
    if (!zcsr_gl_tex_path_a_compatible(r, texture)) return 0;
    while (done < retained) {
        size_t n = retained - done;
        size_t k, offset;
        if (n > (size_t)ZCSR_GL_MAX_INSTANCES) n = (size_t)ZCSR_GL_MAX_INSTANCES;
        for (k = 0; k < n; ++k) {
            stage[k] = records[r->inst_sel[done + k]];
        }
        r->stat_inst_upload_bytes += n * stride;
        {
            const size_t slot_cap = (size_t)ZCSR_GL_MAX_INSTANCES * stride;
            const size_t need = n * stride;
            if (r->inst_skip_upload) {
                /* Diagnostic reuse: keep the slot filled before uploads were
                 * disabled. No slot advance; stale slot-0 prefix, offset zero. */
                r->inst_slot = 0;
                r->inst_frame_off = 0;
                offset = 0;
            } else {
                if (r->inst_frame_off + need > slot_cap) {
                    r->inst_slot = (r->inst_slot + 1u) % (unsigned int)slot_count;
                    r->inst_frame_off = 0;
                    ZCSR_LOG_ONCE(ZCSR_LOG_LEVEL_WARN, "glrender",
                        "compact instance ring wrapped mid-frame: slot=%u chunk=%zu bytes",
                        r->inst_slot, need);
                }
                offset = (size_t)r->inst_slot * slot_cap + r->inst_frame_off;
                r->inst_frame_off += need;
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, r->inst_vbo);
#if ZCSR_INST_PERSISTENT_RING
        if (!r->inst_persist_ready)
#endif
        {
#ifdef ZCSR_GL_VBO_ORPHAN
            /* Orphaning: discard old storage before partial upload to avoid GPU sync stall.
             * Same condition/order as the generic prepared path. */
            glBufferData(GL_ARRAY_BUFFER,
                         (size_t)ZCSR_GL_INSTANCE_SLOTS * ZCSR_GL_MAX_INSTANCES * stride, NULL,
                         GL_DYNAMIC_DRAW);
#endif
            if (r->inst_orphan) {
                glBufferData(GL_ARRAY_BUFFER,
                             (size_t)ZCSR_GL_INSTANCE_SLOTS * ZCSR_GL_MAX_INSTANCES * stride, NULL,
                             GL_STREAM_DRAW);
            }
        }
        if (!r->inst_skip_upload) {
#if ZCSR_INST_PERSISTENT_RING
            if (r->inst_persist_ready) {
                memcpy((char*)r->inst_persist_map + offset, stage, n * stride);
                ++r->stat_inst_map_writes;
            } else
#endif
            {
                glBufferSubData(GL_ARRAY_BUFFER, offset, n * stride, stage);
                ++r->stat_inst_upload_calls;
            }
        }
        zcsr_gl_inst_bind_slot_attribs(r, offset);
        inst_cache_tex0(r, texture);
        glDrawArraysInstanced(GL_TRIANGLES, 0, 6, (GLsizei)n);
        submitted += n;
        done += n;
    }
    r->stat_inst_touch_bytes += retained * sizeof(uint32_t);
    return submitted;
}

size_t zcsr_gl_draw_instances_compact(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                      const zcsr_instance_compact* records, size_t count) {
    size_t done = 0, submitted = 0;
    if (!r || !records || count == 0 || texture == 0) return 0;
    if (!zcsr_gl_compact_begin_state(r)) return 0;
    while (done < count) {
        size_t n = count - done;
        size_t retained;
        if (n > ZCSR_CULL_BITMAP_CAPACITY) n = ZCSR_CULL_BITMAP_CAPACITY;
        retained = zcsr_gl_compact_select(r, records + done, n);
        submitted += zcsr_gl_compact_upload_draw(r, texture, records + done, retained);
        done += n;
    }
    zcsr_gl_instanced_end_state(r);
    return submitted;
}

#endif /* ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT */
