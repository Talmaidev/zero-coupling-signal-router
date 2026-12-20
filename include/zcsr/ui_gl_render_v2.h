#ifndef ZCSR_UI_GL_RENDER_V2_H
#define ZCSR_UI_GL_RENDER_V2_H
/* OpenGL rendering backend for ZCSR UI v2 runtime.
 * Translates the abstract draw command list into gl_render primitives.
 * Implemented in modules/ui/ui_gl_render_v2.c. */
#include <stddef.h>
#include "zcsr/ui_draw_v2.h"
#include "zcsr/ui_gl_backend.h"
#include "zcsr/gl_render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Render the v2 draw-command list. `res` maps the host's resource_key -> GPU texture;
 * pass NULL/0 when the frame draws no images. Must be called inside
 * zcsr_gl_begin / zcsr_gl_flush.
 *
 * Error channel: this entry returns ZCSR_OK when the command list was translated,
 * and ZCSR_ERR_NULL_POINTER when renderer or ui is NULL. GL batch enqueue/flush
 * failures are the gl_renderer's own contract (see gl_render.h); this layer does
 * not pretend to report per-command GL errors it cannot observe. */
ZCSR_Result zcsr_ui_gl_render_v2(zcsr_gl_renderer* renderer, const ZCSR_UI* ui,
                          const zcsr_ui_gl_resource* res, size_t res_count);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_UI_GL_RENDER_V2_H */
