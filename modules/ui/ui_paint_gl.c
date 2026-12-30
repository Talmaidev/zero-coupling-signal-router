/* modules/ui/ui_paint_gl.c — GL consumer for the neutral Paint command list (C2).
 *
 * Consumes a finalized, read-only zcsr_paint_view against the engine glrender
 * contract. Only public glrender primitives are used; the glrender module itself
 * is not modified. Must be called inside zcsr_gl_begin / zcsr_gl_flush, matching
 * the existing engine UI backend batch contract.
 * 只读消费 finalized paint 视图；只使用 glrender 公开原语，不改 glrender 模块；须在
 * zcsr_gl_begin / zcsr_gl_flush 批次内调用。
 *
 * Rounded rectangles are decomposed into horizontal physical strips (multi-quad
 * decomposition) through the public zcsr_gl_fill_rect primitive; the corner
 * silhouette follows the rounded-rect inset helper in ui_paint.c. No dedicated
 * rounded-rect glrender primitive is required.
 * 圆角矩形用公开 zcsr_gl_fill_rect 原语按水平条带（多 quad 分解）绘制，角部轮廓
 * 遵循 ui_paint.c 的圆角内缩量 helper；不依赖 glrender 的圆角原语。
 */
#include "zcsr/ui_paint.h"

#include "zcsr/gl_render.h"

#include <math.h>
#include <stddef.h>

/* Resolve a neutral texture handle to the bound glrender texture (0 = missing). */
static uint32_t paint_lookup_texture(const zcsr_paint_gl_binding* bindings,
                                     size_t binding_count,
                                     zcsr_paint_texture_handle handle) {
    size_t i;
    for (i = 0u; i < binding_count; ++i) {
        if (zcsr_paint_texture_handle_equal(bindings[i].handle, handle)) {
            return bindings[i].gl_texture;
        }
    }
    return 0u;
}

/* Apply the active logical clip to the GL scissor. Empty clip disables the test. */
static void paint_apply_scissor(zcsr_gl_renderer* renderer,
                                const zcsr_paint_target* target,
                                const ZCSR_Rect* logical) {
    zcsr_paint_scissor scissor;
    if (!zcsr_paint_logical_to_scissor(logical, target, &scissor)) return;
    if (scissor.w <= 0 || scissor.h <= 0) {
        zcsr_gl_scissor_off(renderer);
        return;
    }
    zcsr_gl_scissor(renderer, scissor.x, scissor.y, scissor.w, scissor.h);
}

/* Intersect two logical rectangles; reports false when the intersection is empty. */
static bool paint_intersect(const ZCSR_Rect* a, const ZCSR_Rect* b, ZCSR_Rect* out) {
    float x1 = fmaxf(a->x, b->x);
    float y1 = fmaxf(a->y, b->y);
    float x2 = fminf(a->x + a->width, b->x + b->width);
    float y2 = fminf(a->y + a->height, b->y + b->height);
    out->x = x1; out->y = y1;
    out->width = x2 - x1;
    out->height = y2 - y1;
    return out->width > 0.0f && out->height > 0.0f;
}

static ZCSR_Rect paint_physical(const ZCSR_Rect* logical, float dpi) {
    ZCSR_Rect out;
    out.x = logical->x * dpi;
    out.y = logical->y * dpi;
    out.width = logical->width * dpi;
    out.height = logical->height * dpi;
    return out;
}

/* Rounded rect: horizontal physical strips following the corner silhouette.
 * The strip plan comes from the shared pure helper; the consumer only multiplies
 * coordinates by DPI and submits one fill_rect per strip. */
static void paint_draw_rounded(zcsr_gl_renderer* renderer, const ZCSR_Rect* logical,
                               float radius, ZCSR_Color c, float dpi) {
    zcsr_paint_span spans[ZCSR_PAINT_ROUNDED_MAX_BANDS];
    float pw = logical->width * dpi;
    float ph = logical->height * dpi;
    float pr = radius * dpi;
    size_t n, i;
    if (logical->width <= 0.0f || logical->height <= 0.0f) return;

    if (pr <= 0.0f) {
        zcsr_gl_fill_rect(renderer, logical->x * dpi, logical->y * dpi, pw, ph,
                          c.r, c.g, c.b, c.a);
        return;
    }
    if (pr > pw * 0.5f) pr = pw * 0.5f;
    if (pr > ph * 0.5f) pr = ph * 0.5f;
    if (pr <= 0.0001f) {
        zcsr_gl_fill_rect(renderer, logical->x * dpi, logical->y * dpi, pw, ph,
                          c.r, c.g, c.b, c.a);
        return;
    }

    n = zcsr_paint_rounded_spans(pr, ph, (size_t)ceilf(ph), spans,
                                 ZCSR_PAINT_ROUNDED_MAX_BANDS);
    if (n == 0u) {
        zcsr_gl_fill_rect(renderer, logical->x * dpi, logical->y * dpi, pw, ph,
                          c.r, c.g, c.b, c.a);
        return;
    }
    {
        float band_h = ph / (float)n;
        float x0 = logical->x * dpi;
        float y0 = logical->y * dpi;
        for (i = 0u; i < n; ++i) {
            float inset = spans[i].inset;
            float bw = pw - 2.0f * inset;
            if (bw <= 0.0f) continue;
            zcsr_gl_fill_rect(renderer, x0 + inset, y0 + spans[i].y_offset - band_h * 0.5f,
                              bw, band_h, c.r, c.g, c.b, c.a);
        }
    }
}

ZCSR_Result zcsr_paint_gl_render(zcsr_gl_renderer* renderer, const zcsr_paint_view* view,
                                 const zcsr_paint_gl_binding* bindings, size_t binding_count) {
    zcsr_paint_clip_stack stack;
    const zcsr_paint_target* target;
    const zcsr_paint_command* cmd;
    size_t i;
    float dpi;

    if (renderer == NULL || view == NULL) return ZCSR_ERR_NULL_POINTER;
    target = &view->target;
    dpi = target->dpi_scale > 0.0f ? target->dpi_scale : 1.0f;

    zcsr_paint_clip_stack_init(&stack, &target->root_clip);
    paint_apply_scissor(renderer, target, zcsr_paint_clip_stack_current(&stack));

    for (i = 0u; i < view->command_count; ++i) {
        cmd = &view->commands[i];
        switch (cmd->type) {
            case ZCSR_PAINT_CMD_CLIP_PUSH: {
                ZCSR_Rect current;
                if (zcsr_paint_clip_stack_push(&stack, &cmd->rect, &current)) {
                    paint_apply_scissor(renderer, target, &current);
                }
                break;
            }
            case ZCSR_PAINT_CMD_CLIP_POP: {
                ZCSR_Rect current;
                if (zcsr_paint_clip_stack_pop(&stack, &current)) {
                    paint_apply_scissor(renderer, target, &current);
                }
                break;
            }
            case ZCSR_PAINT_CMD_FILL_RECT: {
                ZCSR_Rect p = paint_physical(&cmd->rect, dpi);
                zcsr_gl_fill_rect(renderer, p.x, p.y, p.width, p.height,
                                  cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);
                break;
            }
            case ZCSR_PAINT_CMD_ROUNDED_RECT: {
                paint_draw_rounded(renderer, &cmd->rect, cmd->u.rounded.radius,
                                   cmd->color, dpi);
                break;
            }
            case ZCSR_PAINT_CMD_STROKE_RECT: {
                ZCSR_Rect p = paint_physical(&cmd->rect, dpi);
                zcsr_gl_draw_rect(renderer, p.x, p.y, p.width, p.height,
                                  cmd->u.stroke.thickness * dpi,
                                  cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);
                break;
            }
            case ZCSR_PAINT_CMD_LINE: {
                zcsr_gl_draw_line(renderer,
                                  cmd->u.line.p0.x * dpi, cmd->u.line.p0.y * dpi,
                                  cmd->u.line.p1.x * dpi, cmd->u.line.p1.y * dpi,
                                  cmd->u.line.thickness * dpi,
                                  cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);
                break;
            }
            case ZCSR_PAINT_CMD_TEXT: {
                ZCSR_Rect p = paint_physical(&cmd->rect, dpi);
                const ZCSR_Rect* active = zcsr_paint_clip_stack_current(&stack);
                const ZCSR_Rect* text_clip = &cmd->u.text.clip;
                bool text_clipped = text_clip->width > 0.0f && text_clip->height > 0.0f;
                bool drew = false;
                if (text_clipped) {
                    ZCSR_Rect inter;
                    bool ok = active != NULL && paint_intersect(active, text_clip, &inter);
                    if (ok) {
                        zcsr_paint_scissor s;
                        if (zcsr_paint_logical_to_scissor(&inter, target, &s) &&
                            s.w > 0 && s.h > 0) {
                            zcsr_gl_scissor(renderer, s.x, s.y, s.w, s.h);
                        } else {
                            zcsr_gl_scissor_off(renderer);
                        }
                    } else {
                        /* Empty intersection with the active clip: draw nothing. */
                        zcsr_gl_scissor_off(renderer);
                        break;
                    }
                }
                {
                    /* run.font_size is logical pixels; zcsr_gl_draw_text takes a
                     * multiplier of the bound font's native raster height. */
                    float px = cmd->u.text.font_size * dpi;
                    float base_px = (float)zcsr_gl_font_pixel_height(renderer);
                    float scale = base_px > 0.0f ? px / base_px : px;
                    float tw = cmd->u.text.measured_width * dpi;
                    float tx = p.x;
                    switch (cmd->u.text.align) {
                        case ZCSR_ALIGN_CENTER:
                            if (tw > 0.0f) tx = p.x + (p.width - tw) * 0.5f;
                            break;
                        case ZCSR_ALIGN_END:
                            if (tw > 0.0f) tx = p.x + p.width - tw;
                            break;
                        case ZCSR_ALIGN_START:
                        default:
                            break;
                    }
                    zcsr_gl_draw_text(renderer, cmd->u.text.utf8, tx, p.y, scale,
                                      cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);
                    drew = true;
                }
                if (text_clipped) {
                    /* Restore the active stack clip for the following commands. */
                    if (active != NULL) {
                        paint_apply_scissor(renderer, target, active);
                    } else {
                        zcsr_gl_scissor_off(renderer);
                    }
                }
                (void)drew;
                break;
            }
            case ZCSR_PAINT_CMD_TEXTURE: {
                uint32_t tex = paint_lookup_texture(bindings, binding_count,
                                                    cmd->u.texture.texture);
                ZCSR_Rect p = paint_physical(&cmd->rect, dpi);
                if (tex == 0u) {
                    /* Explicit missing-resource placeholder (magenta), not a
                     * silently gray block. */
                    zcsr_gl_fill_rect(renderer, p.x, p.y, p.width, p.height,
                                      0.75f, 0.0f, 0.75f, 1.0f);
                    break;
                }
                zcsr_gl_queue_atlas_sprite(renderer, tex,
                                          p.x, p.y, p.width, p.height,
                                          cmd->u.texture.uv_rect.x, cmd->u.texture.uv_rect.y,
                                          cmd->u.texture.uv_rect.x + cmd->u.texture.uv_rect.width,
                                          cmd->u.texture.uv_rect.y + cmd->u.texture.uv_rect.height,
                                          cmd->u.texture.tint.r, cmd->u.texture.tint.g,
                                          cmd->u.texture.tint.b, cmd->u.texture.tint.a);
                break;
            }
            case ZCSR_PAINT_CMD_NONE:
            default:
                break;
        }
    }

    zcsr_gl_scissor_off(renderer);
    return ZCSR_OK;
}
