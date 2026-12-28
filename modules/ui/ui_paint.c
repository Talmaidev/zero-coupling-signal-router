/* modules/ui/ui_paint.c — neutral Paint command buffer, clip stack, DPI scissor
 * helper and fence retire queue (C2, DEC-PAINT-ROLES).
 *
 * Pure CPU implementation: no GL calls, no widget semantics. The GL consumer
 * lives in ui_paint_gl.c.
 * 纯 CPU 实现：无 GL 调用、无控件语义；GL 消费者在 ui_paint_gl.c。
 */
#include "zcsr/ui_paint.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    PAINT_STATE_BUILD = 0,   /* mutable build phase */
    PAINT_STATE_FINALIZED,   /* sealed, immutable, not currently lent out */
    PAINT_STATE_SUBMITTED    /* immutable view currently lent to a renderer */
};

struct zcsr_paint_buffer {
    zcsr_paint_command* commands;
    size_t              command_count;
    size_t              command_capacity;
    char*               arena;
    size_t              arena_count;
    size_t              arena_capacity;
    int                 state;
    int                 clip_depth;   /* build-time push/pop balance for underflow check */
};

/* -------------------------------------------------------------------------- */
/* Small validation helpers                                                    */
/* -------------------------------------------------------------------------- */

static bool paint_finite(float v) {
    return isfinite(v) != 0;
}

static bool paint_valid_rect(const ZCSR_Rect* r) {
    if (r == NULL) return false;
    return paint_finite(r->x) && paint_finite(r->y) &&
           paint_finite(r->width) && paint_finite(r->height) &&
           r->width >= 0.0f && r->height >= 0.0f;
}

static bool paint_valid_color(const ZCSR_Color* c) {
    if (c == NULL) return false;
    return paint_finite(c->r) && paint_finite(c->g) &&
           paint_finite(c->b) && paint_finite(c->a);
}

static ZCSR_Result paint_ensure_command(zcsr_paint_buffer* buffer) {
    if (buffer->command_count >= buffer->command_capacity) {
        size_t new_cap = buffer->command_capacity ? buffer->command_capacity * 2u : 16u;
        zcsr_paint_command* grown = (zcsr_paint_command*)realloc(
            buffer->commands, new_cap * sizeof(*grown));
        if (grown == NULL) return ZCSR_ERR_OUT_OF_MEMORY;
        buffer->commands = grown;
        buffer->command_capacity = new_cap;
    }
    return ZCSR_OK;
}

/* Reserve `bytes` in the UTF-8 arena. On arena growth every existing TextRun's
 * utf8 view is adjusted by the realloc delta so borrowed pointers stay valid.
 * 在字节区预留空间；扩容时按 realloc 偏移修正既有 TextRun 的 utf8 指针。 */
static ZCSR_Result paint_arena_reserve(zcsr_paint_buffer* buffer, size_t bytes, char** out) {
    if (buffer->arena_count + bytes > buffer->arena_capacity) {
        size_t new_cap = buffer->arena_capacity ? buffer->arena_capacity * 2u : 64u;
        while (new_cap < buffer->arena_count + bytes) new_cap *= 2u;
        char* grown = (char*)realloc(buffer->arena, new_cap);
        if (grown == NULL) return ZCSR_ERR_OUT_OF_MEMORY;
        if (buffer->arena != NULL) {
            ptrdiff_t delta = grown - buffer->arena;
            size_t i;
            for (i = 0u; i < buffer->command_count; ++i) {
                if (buffer->commands[i].type == ZCSR_PAINT_CMD_TEXT &&
                    buffer->commands[i].u.text.utf8 != NULL) {
                    const char* fixed =
                        (const char*)((char*)buffer->commands[i].u.text.utf8 + delta);
                    buffer->commands[i].u.text.utf8 = fixed;
                }
            }
        }
        buffer->arena = grown;
        buffer->arena_capacity = new_cap;
    }
    *out = buffer->arena + buffer->arena_count;
    buffer->arena_count += bytes;
    return ZCSR_OK;
}

/* Common fill/line/rect command tail. */
static zcsr_paint_command* paint_command_slot(zcsr_paint_buffer* buffer) {
    zcsr_paint_command* cmd = &buffer->commands[buffer->command_count];
    memset(cmd, 0, sizeof(*cmd));
    ++buffer->command_count;
    return cmd;
}

/* -------------------------------------------------------------------------- */
/* Handle + generation                                                         */
/* -------------------------------------------------------------------------- */

bool zcsr_paint_texture_handle_valid(zcsr_paint_texture_handle handle) {
    return handle.index != 0u && handle.generation != 0u;
}

bool zcsr_paint_texture_handle_equal(zcsr_paint_texture_handle a,
                                     zcsr_paint_texture_handle b) {
    return a.index == b.index && a.generation == b.generation;
}

/* -------------------------------------------------------------------------- */
/* Buffer lifecycle                                                            */
/* -------------------------------------------------------------------------- */

zcsr_paint_buffer* zcsr_paint_buffer_create(const zcsr_paint_buffer_config* config) {
    zcsr_paint_buffer* buffer = (zcsr_paint_buffer*)calloc(1u, sizeof(*buffer));
    size_t cmd_cap;
    size_t arena_cap;
    if (buffer == NULL) return NULL;

    cmd_cap = (config != NULL && config->command_capacity > 0u)
                  ? (size_t)config->command_capacity : 16u;
    arena_cap = (config != NULL && config->byte_arena_capacity > 0u)
                    ? (size_t)config->byte_arena_capacity : 64u;

    buffer->commands = (zcsr_paint_command*)malloc(cmd_cap * sizeof(*buffer->commands));
    buffer->arena = (char*)malloc(arena_cap);
    if (buffer->commands == NULL || buffer->arena == NULL) {
        free(buffer->commands);
        free(buffer->arena);
        free(buffer);
        return NULL;
    }
    buffer->command_capacity = cmd_cap;
    buffer->arena_capacity = arena_cap;
    buffer->state = PAINT_STATE_BUILD;
    return buffer;
}

void zcsr_paint_buffer_destroy(zcsr_paint_buffer* buffer) {
    if (buffer == NULL) return;
    free(buffer->commands);
    free(buffer->arena);
    free(buffer);
}

void zcsr_paint_buffer_reset(zcsr_paint_buffer* buffer) {
    if (buffer == NULL) return;
    buffer->command_count = 0u;
    buffer->arena_count = 0u;
    buffer->clip_depth = 0;
    buffer->state = PAINT_STATE_BUILD;
}

size_t zcsr_paint_command_count(const zcsr_paint_buffer* buffer) {
    return buffer != NULL ? buffer->command_count : 0u;
}

ZCSR_Result zcsr_paint_get_command(const zcsr_paint_buffer* buffer, size_t index,
                                   zcsr_paint_command* out) {
    if (buffer == NULL || out == NULL) return ZCSR_ERR_NULL_POINTER;
    if (index >= buffer->command_count) return ZCSR_ERR_NOT_FOUND;
    *out = buffer->commands[index];
    return ZCSR_OK;
}

/* -------------------------------------------------------------------------- */
/* Build phase: simple primitives                                              */
/* -------------------------------------------------------------------------- */

static ZCSR_Result paint_append_simple(zcsr_paint_buffer* buffer,
                                      zcsr_paint_command_type type,
                                      const ZCSR_Rect* rect, ZCSR_Color color,
                                      zcsr_paint_blend_mode blend) {
    ZCSR_Result rc;
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (rect == NULL) return ZCSR_ERR_NULL_POINTER;
    if (!paint_valid_rect(rect) || !paint_valid_color(&color))
        return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = type;
        cmd->rect = *rect;
        cmd->color = color;
        cmd->blend = blend;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_fill_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                       ZCSR_Color color, zcsr_paint_blend_mode blend) {
    return paint_append_simple(buffer, ZCSR_PAINT_CMD_FILL_RECT, rect, color, blend);
}

ZCSR_Result zcsr_paint_append_rounded_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                           float radius, ZCSR_Color color,
                                           zcsr_paint_blend_mode blend) {
    ZCSR_Result rc;
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (rect == NULL) return ZCSR_ERR_NULL_POINTER;
    if (!paint_valid_rect(rect) || !paint_valid_color(&color) ||
        !paint_finite(radius) || radius < 0.0f) return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_ROUNDED_RECT;
        cmd->rect = *rect;
        cmd->color = color;
        cmd->blend = blend;
        cmd->u.rounded.radius = radius;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_stroke_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                          float thickness, ZCSR_Color color,
                                          zcsr_paint_blend_mode blend) {
    ZCSR_Result rc;
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (rect == NULL) return ZCSR_ERR_NULL_POINTER;
    if (!paint_valid_rect(rect) || !paint_valid_color(&color) ||
        !paint_finite(thickness) || thickness <= 0.0f) return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_STROKE_RECT;
        cmd->rect = *rect;
        cmd->color = color;
        cmd->blend = blend;
        cmd->u.stroke.thickness = thickness;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_line(zcsr_paint_buffer* buffer,
                                   const zcsr_paint_point* p0, const zcsr_paint_point* p1,
                                   float thickness, ZCSR_Color color,
                                   zcsr_paint_blend_mode blend) {
    ZCSR_Result rc;
    if (buffer == NULL || p0 == NULL || p1 == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (!paint_finite(p0->x) || !paint_finite(p0->y) ||
        !paint_finite(p1->x) || !paint_finite(p1->y) ||
        !paint_valid_color(&color) || !paint_finite(thickness) || thickness <= 0.0f)
        return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_LINE;
        cmd->color = color;
        cmd->blend = blend;
        cmd->u.line.p0 = *p0;
        cmd->u.line.p1 = *p1;
        cmd->u.line.thickness = thickness;
    }
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_text(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                   const zcsr_paint_text_run* run) {
    ZCSR_Result rc;
    char* dst = NULL;
    zcsr_paint_command* cmd;
    if (buffer == NULL || rect == NULL || run == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (!paint_valid_rect(rect) || !paint_valid_color(&run->color))
        return ZCSR_ERR_INVALID_ARGUMENT;
    if (run->byte_count > 0u && run->utf8 == NULL) return ZCSR_ERR_INVALID_ARGUMENT;
    if (!paint_finite(run->font_size) || run->font_size < 0.0f)
        return ZCSR_ERR_INVALID_ARGUMENT;
    if (!paint_finite(run->measured_width) || run->measured_width < 0.0f)
        return ZCSR_ERR_INVALID_ARGUMENT;
    if (!paint_finite(run->measured_height) || run->measured_height < 0.0f)
        return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    /* Reserve one extra byte for the NUL terminator so GL consumers that take a
     * C string see a valid termination; byte_count itself stays the UTF-8 length. */
    rc = paint_arena_reserve(buffer, run->byte_count + 1u, &dst);
    if (rc != ZCSR_OK) return rc;
    if (run->byte_count > 0u) memcpy(dst, run->utf8, run->byte_count);
    dst[run->byte_count] = '\0';
    cmd = paint_command_slot(buffer);
    cmd->type = ZCSR_PAINT_CMD_TEXT;
    cmd->rect = *rect;
    cmd->color = run->color;
    cmd->blend = ZCSR_PAINT_BLEND_SOURCE_OVER;
    cmd->u.text = *run;
    cmd->u.text.utf8 = dst;   /* arena-owned copy */
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_texture(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                     const zcsr_paint_texture_slot* slot) {
    ZCSR_Result rc;
    if (buffer == NULL || rect == NULL || slot == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (!paint_valid_rect(rect) || !paint_valid_color(&slot->tint))
        return ZCSR_ERR_INVALID_ARGUMENT;
    if (!paint_valid_rect(&slot->uv_rect)) return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_TEXTURE;
        cmd->rect = *rect;
        cmd->color = slot->tint;
        cmd->blend = ZCSR_PAINT_BLEND_MULTIPLY;
        cmd->u.texture = *slot;
    }
    return ZCSR_OK;
}

/* -------------------------------------------------------------------------- */
/* Clip stack (build phase)                                                    */
/* -------------------------------------------------------------------------- */

ZCSR_Result zcsr_paint_append_clip_push(zcsr_paint_buffer* buffer, const ZCSR_Rect* clip) {
    ZCSR_Result rc;
    ZCSR_Rect empty = { 0.0f, 0.0f, 0.0f, 0.0f };
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (buffer->clip_depth >= ZCSR_PAINT_CLIP_STACK_DEPTH)
        return ZCSR_ERR_BUFFER_TOO_SMALL;
    if (clip != NULL && !paint_valid_rect(clip)) return ZCSR_ERR_INVALID_ARGUMENT;
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_CLIP_PUSH;
        if (clip == NULL || clip->width <= 0.0f || clip->height <= 0.0f) {
            cmd->rect = empty;   /* empty clip */
        } else {
            cmd->rect = *clip;
        }
    }
    ++buffer->clip_depth;
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_append_clip_pop(zcsr_paint_buffer* buffer) {
    ZCSR_Result rc;
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    if (buffer->clip_depth <= 0) return ZCSR_ERR_INVALID_STATE;  /* underflow */
    rc = paint_ensure_command(buffer);
    if (rc != ZCSR_OK) return rc;
    {
        zcsr_paint_command* cmd = paint_command_slot(buffer);
        cmd->type = ZCSR_PAINT_CMD_CLIP_POP;
    }
    --buffer->clip_depth;
    return ZCSR_OK;
}

/* -------------------------------------------------------------------------- */
/* Finalize / submit / release                                                 */
/* -------------------------------------------------------------------------- */

ZCSR_Result zcsr_paint_buffer_finalize(zcsr_paint_buffer* buffer) {
    if (buffer == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_BUILD) return ZCSR_ERR_INVALID_STATE;
    buffer->state = PAINT_STATE_FINALIZED;
    return ZCSR_OK;
}

ZCSR_Result zcsr_paint_submit(const zcsr_paint_buffer* buffer,
                              const zcsr_paint_target* target, zcsr_paint_view* out_view) {
    if (buffer == NULL || target == NULL || out_view == NULL) return ZCSR_ERR_NULL_POINTER;
    if (buffer->state != PAINT_STATE_FINALIZED) return ZCSR_ERR_INVALID_STATE;
    if (target->dpi_scale <= 0.0f || target->target_width_px <= 0 ||
        target->target_height_px <= 0) return ZCSR_ERR_INVALID_ARGUMENT;
    out_view->commands = buffer->commands;
    out_view->command_count = buffer->command_count;
    out_view->target = *target;
    /* Cast away const for the state transition: the buffer's immutable data is
     * lent out; submission state is bookkeeping, not a mutation of the data. */
    ((zcsr_paint_buffer*)buffer)->state = PAINT_STATE_SUBMITTED;
    return ZCSR_OK;
}

void zcsr_paint_release(zcsr_paint_buffer* buffer, zcsr_paint_view* view) {
    if (buffer == NULL) return;
    if (buffer->state == PAINT_STATE_SUBMITTED) buffer->state = PAINT_STATE_FINALIZED;
    if (view != NULL) {
        view->commands = NULL;
        view->command_count = 0u;
    }
}

/* -------------------------------------------------------------------------- */
/* Clip stack evaluator (CPU; tests and GL consumer share it)                  */
/* -------------------------------------------------------------------------- */

static bool paint_rect_empty(const ZCSR_Rect* r) {
    return r == NULL || r->width <= 0.0f || r->height <= 0.0f;
}

static ZCSR_Rect paint_intersect(const ZCSR_Rect* a, const ZCSR_Rect* b) {
    ZCSR_Rect out;
    float right;
    float bottom;
    if (paint_rect_empty(a) || paint_rect_empty(b)) {
        out.x = out.y = out.width = out.height = 0.0f;
        return out;
    }
    out.x = a->x > b->x ? a->x : b->x;
    out.y = a->y > b->y ? a->y : b->y;
    right = a->x + a->width < b->x + b->width ? a->x + a->width : b->x + b->width;
    bottom = a->y + a->height < b->y + b->height ? a->y + a->height : b->y + b->height;
    out.width = right - out.x;
    out.height = bottom - out.y;
    if (out.width <= 0.0f || out.height <= 0.0f) {
        out.x = out.y = out.width = out.height = 0.0f;
    }
    return out;
}

void zcsr_paint_clip_stack_init(zcsr_paint_clip_stack* stack, const ZCSR_Rect* root) {
    if (stack == NULL) return;
    stack->depth = 0;
    if (root != NULL) {
        stack->root = *root;
        stack->stack[0] = *root;
    } else {
        stack->root.x = stack->root.y = stack->root.width = stack->root.height = 0.0f;
        stack->stack[0] = stack->root;
    }
}

bool zcsr_paint_clip_stack_push(zcsr_paint_clip_stack* stack, const ZCSR_Rect* clip,
                                ZCSR_Rect* out_current) {
    ZCSR_Rect current;
    ZCSR_Rect combined;
    if (stack == NULL) return false;
    if (stack->depth >= ZCSR_PAINT_CLIP_STACK_DEPTH) return false;
    current = zcsr_paint_clip_stack_current(stack) != NULL
                  ? *zcsr_paint_clip_stack_current(stack) : stack->root;
    if (paint_rect_empty(clip)) {
        combined.x = combined.y = combined.width = combined.height = 0.0f;
    } else {
        combined = paint_intersect(&current, clip);
    }
    stack->stack[stack->depth] = combined;
    ++stack->depth;
    if (out_current != NULL) *out_current = combined;
    return true;
}

bool zcsr_paint_clip_stack_pop(zcsr_paint_clip_stack* stack, ZCSR_Rect* out_current) {
    if (stack == NULL || stack->depth <= 0) return false;
    --stack->depth;
    if (out_current != NULL) {
        *out_current = zcsr_paint_clip_stack_current(stack) != NULL
                           ? *zcsr_paint_clip_stack_current(stack) : stack->root;
    }
    return true;
}

const ZCSR_Rect* zcsr_paint_clip_stack_current(const zcsr_paint_clip_stack* stack) {
    if (stack == NULL) return NULL;
    if (stack->depth == 0) return &stack->root;
    return &stack->stack[stack->depth - 1];
}

/* -------------------------------------------------------------------------- */
/* DPI -> physical scissor                                                     */
/* -------------------------------------------------------------------------- */

bool zcsr_paint_logical_to_scissor(const ZCSR_Rect* logical, const zcsr_paint_target* target,
                                   zcsr_paint_scissor* out) {
    float dpi;
    int x, y, w, h;
    if (logical == NULL || target == NULL || out == NULL) return false;
    out->x = out->y = out->w = out->h = 0;
    if (target->target_width_px <= 0 || target->target_height_px <= 0) return true;
    if (paint_rect_empty(logical)) return true;   /* empty clip */
    dpi = target->dpi_scale > 0.0f ? target->dpi_scale : 1.0f;
    x = (int)roundf(logical->x * dpi);
    y = (int)roundf(logical->y * dpi);
    w = (int)roundf(logical->width * dpi);
    h = (int)roundf(logical->height * dpi);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > target->target_width_px) x = target->target_width_px;
    if (y > target->target_height_px) y = target->target_height_px;
    if (x + w > target->target_width_px) w = target->target_width_px - x;
    if (y + h > target->target_height_px) h = target->target_height_px - y;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    out->x = x; out->y = y; out->w = w; out->h = h;
    return true;
}

/* -------------------------------------------------------------------------- */
/* Rounded-rectangle corner inset (pure CPU)                                    */
/* -------------------------------------------------------------------------- */

float zcsr_paint_rounded_inset(float radius, float height, float dy) {
    float r;
    float cy;
    if (!paint_finite(radius) || !paint_finite(height) || height <= 0.0f ||
        !paint_finite(dy)) return 0.0f;
    if (radius <= 0.0f) return 0.0f;
    r = radius;
    if (r > height * 0.5f) r = height * 0.5f;
    if (dy < 0.0f) dy = 0.0f;
    if (dy > height) dy = height;
    cy = dy < height * 0.5f ? dy : height - dy;   /* distance to nearest edge */
    if (cy >= r) return 0.0f;
    {
        float d = r - cy;
        float arc = r - sqrtf(r * r - d * d);
        return arc > 0.0f ? arc : 0.0f;
    }
}

size_t zcsr_paint_rounded_spans(float radius, float height, size_t band_count,
                                zcsr_paint_span* out, size_t cap) {
    size_t n, i;
    if (out == NULL || cap == 0u) return 0u;
    if (!paint_finite(height) || height <= 0.0f ||
        !paint_finite(radius) || radius <= 0.0f) return 0u;
    n = band_count;
    if (n == 0u) n = (size_t)ceilf(height);
    if (n < 1u) n = 1u;
    if (n > ZCSR_PAINT_ROUNDED_MAX_BANDS) n = ZCSR_PAINT_ROUNDED_MAX_BANDS;
    if (n > cap) n = cap;
    for (i = 0u; i < n; ++i) {
        float center = (float)(i + 0.5f) * height / (float)n;
        out[i].y_offset = center;
        out[i].inset = zcsr_paint_rounded_inset(radius, height, center);
    }
    return n;
}

/* -------------------------------------------------------------------------- */
/* Fence retire queue                                                           */
/* -------------------------------------------------------------------------- */

struct zcsr_paint_retire_queue {
    zcsr_paint_retire_entry* entries;
    size_t                   count;
    size_t                   capacity;
};

zcsr_paint_retire_queue* zcsr_paint_retire_create(uint32_t capacity) {
    zcsr_paint_retire_queue* queue = (zcsr_paint_retire_queue*)calloc(1u, sizeof(*queue));
    size_t cap = capacity > 0u ? (size_t)capacity : 8u;
    if (queue == NULL) return NULL;
    queue->entries = (zcsr_paint_retire_entry*)malloc(cap * sizeof(*queue->entries));
    if (queue->entries == NULL) {
        free(queue);
        return NULL;
    }
    queue->capacity = cap;
    return queue;
}

void zcsr_paint_retire_destroy(zcsr_paint_retire_queue* queue) {
    if (queue == NULL) return;
    free(queue->entries);
    free(queue);
}

ZCSR_Result zcsr_paint_retire_submit(zcsr_paint_retire_queue* queue,
                                     zcsr_paint_texture_handle texture,
                                     uint64_t fence_value, uint32_t tag) {
    if (queue == NULL) return ZCSR_ERR_NULL_POINTER;
    if (queue->count >= queue->capacity) {
        size_t new_cap = queue->capacity * 2u;
        zcsr_paint_retire_entry* grown = (zcsr_paint_retire_entry*)realloc(
            queue->entries, new_cap * sizeof(*grown));
        if (grown == NULL) return ZCSR_ERR_OUT_OF_MEMORY;
        queue->entries = grown;
        queue->capacity = new_cap;
    }
    queue->entries[queue->count].texture = texture;
    queue->entries[queue->count].fence_value = fence_value;
    queue->entries[queue->count].tag = tag;
    ++queue->count;
    return ZCSR_OK;
}

size_t zcsr_paint_retire_drain(zcsr_paint_retire_queue* queue, uint64_t completed_fence,
                               zcsr_paint_retire_entry* out, size_t capacity) {
    size_t i, keep = 0, written = 0u;
    if (queue == NULL) return 0u;
    for (i = 0u; i < queue->count; ++i) {
        if (queue->entries[i].fence_value <= completed_fence) {
            if (out != NULL && written < capacity) {
                out[written] = queue->entries[i];
                ++written;
            }
        } else {
            queue->entries[keep++] = queue->entries[i];
        }
    }
    queue->count = keep;
    return written;
}

size_t zcsr_paint_retire_pending(const zcsr_paint_retire_queue* queue) {
    return queue != NULL ? queue->count : 0u;
}
