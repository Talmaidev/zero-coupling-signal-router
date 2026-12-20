#ifndef ZCSR_UI_GL_BACKEND_H
#define ZCSR_UI_GL_BACKEND_H
/* GL backend resource binding for the v2 UI runtime. The actual command-list
 * renderer lives in ui_gl_render_v2.h. This header only declares the
 * host-supplied logical-key -> texture table used by that renderer.
 *
 * Removed v1 entry points (no caller in any of the six repos, no definition):
 *   - zcsr_ui_gl_set_font_atlas: the v2 path draws through zcsr_gl_draw_text;
 *     font atlas injection belongs to the renderer level (zcsr_gl_set_font_atlas
 *     in gl_render.h), not to the UI backend.
 *   - zcsr_ui_gl_render: the v1 draw-list renderer has no v2-compatible
 *     signature and no caller; use zcsr_ui_gl_render_v2 instead.
 */
#include "zcsr/gl_render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host-supplied image resource binding.
 * source_w / source_h are the source texture's pixel dimensions, used by the
 * v2 renderer to honor ZCSR_IMAGE_CONTAIN / ZCSR_IMAGE_COVER aspect fit. Leave
 * both zero when the size is unknown: the renderer then falls back to stretch
 * instead of guessing an aspect ratio. The runtime never queries texture size
 * itself. */
typedef struct {
    uint32_t         resource_key;
    zcsr_gl_texture  texture;
    uint32_t         source_w;
    uint32_t         source_h;
} zcsr_ui_gl_resource;

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_UI_GL_BACKEND_H */
