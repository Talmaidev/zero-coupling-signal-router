#ifndef ZCSR_UI_PAINT_H
#define ZCSR_UI_PAINT_H

/* zcsr/ui_paint.h — neutral Paint primitive contract (C2, DEC-PAINT-ROLES).
 *
 * This layer defines "what to draw" as an immutable command list. It owns no
 * GPU, no GL state, no window and no widget semantics (no hover/pressed/focus);
 * the UIM page translator assembles these primitives, and the engine GL renderer
 * consumes the finalized, read-only view.
 *
 * 中立 Paint 原语契约：本层只定义"画什么"的不可变命令列表，不持有 GPU、GL 状态、
 * 窗口或控件语义（无 hover/pressed/focus）。UIM 页面翻译者组装这些原语，引擎 GL
 * 渲染器消费 finalized 后的只读视图。
 *
 * Coordinate contract (runtime_ui.md §DPI):
 *   - Input / Layout  : client logical / parent content logical units
 *   - Paint           : Root Logical units (this header's rects/points)
 *   - Renderer        : Physical Pixel / NDC; the renderer performs the only
 *                       logical -> physical multiply. UIM and Paint must not
 *                       multiply by DPI a second time.
 *   坐标契约：Paint 命令全部使用 Root Logical 坐标；DPI 缩放只在渲染器侧做一次，
 *   UIM/Paint 不得重复乘。DPI 变化时调用方必须作废布局缓存与渲染缓存（不能只改 scissor）。
 *
 * Lifecycle contract (C2 §1, §8):
 *   Build (append, mutable) -> Finalize (immutable) -> Submit (read-only view lent to
 *   a renderer) -> Release (view returned) -> Destroy. A submitted view must not be
 *   retained after release; the renderer must not read arrays that the next frame may
 *   rewrite. Texture/font retirement goes through the fence retire queue, so a resource
 *   is not destroyed while a prior frame may still reference it.
 *   生命周期：构建（可变追加）→ finalize（不可变）→ submit（借出只读视图）→ release
 *   （归还视图）→ destroy。release 后不得保留视图指针；资源退役走 fence 延迟回收队列，
 *   上一帧可能仍引用的纹理不得立即销毁。
 *
 * This header has no GL dependency and is includable from C17 and C++17 translation
 * units. The opaque renderer pointer below is forwarded only; its full definition
 * lives in the engine glrender contract.
 * 本头文件无 GL 依赖，可被 C17 与 C++17 TU 包含；渲染器指针仅前向声明，完整定义在
 * 引擎 glrender 契约头中。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zcsr/ui_types.h"      /* ZCSR_Result, ZCSR_Rect, ZCSR_Color, ZCSR_Alignment */
#include "zcsr/texture.h"       /* zcsr_texture_color_space (pure enum, no GL) */

#ifdef __cplusplus
extern "C" {
#endif

/* Forwarded only: the GL renderer type belongs to the glrender contract. Including
 * this header must not pull any GL header.
 * 前向声明：GL 渲染器类型归 glrender 契约；包含本头文件不得拉入任何 GL 头。 */
typedef struct zcsr_gl_renderer zcsr_gl_renderer;

/* ==========================================================================
 * Texture handle + generation (C2 §6)
 *
 * A stable reference, never a bare GLuint. When a slot is reused after release the
 * generation is incremented, so a stale handle (same index, old generation) cannot
 * resolve to the new resource.
 * 纹理句柄 + 代际：稳定引用，不是裸 GLuint。槽位释放复用后 generation 递增，旧句柄
 * （同 index、旧 generation）不能误指新资源。
 * ========================================================================== */
typedef struct zcsr_paint_texture_handle {
    uint32_t index;
    uint32_t generation;
} zcsr_paint_texture_handle;

/* Valid handle: index and generation both nonzero. */
bool zcsr_paint_texture_handle_valid(zcsr_paint_texture_handle handle);

/* Two handles match only when index and generation both agree. */
bool zcsr_paint_texture_handle_equal(zcsr_paint_texture_handle a, zcsr_paint_texture_handle b);

/* Invalid zero handle (index 0, generation 0). */
static inline zcsr_paint_texture_handle zcsr_paint_texture_handle_invalid(void) {
    zcsr_paint_texture_handle h = { 0u, 0u };
    return h;
}

/* ==========================================================================
 * Blend / sampling / command enums
 * ========================================================================== */

/* Blend mode boundary (C2 §7). Ordering is explicit: commands always execute in
 * submission order; batch merging must not reorder transparent draws.
 * 混合模式边界：命令严格按提交顺序执行；批次合并不得改变透明绘制的视觉顺序。 */
typedef enum zcsr_paint_blend_mode {
    ZCSR_PAINT_BLEND_SOURCE_OVER = 0,  /* source-over alpha blend (default) */
    ZCSR_PAINT_BLEND_OPAQUE,           /* opaque write, source alpha ignored */
    ZCSR_PAINT_BLEND_MULTIPLY          /* modulate: color tints the sampled texture */
} zcsr_paint_blend_mode;

/* Texture sampling filter (C2 §6). */
typedef enum zcsr_paint_filter {
    ZCSR_PAINT_FILTER_NEAREST = 0,
    ZCSR_PAINT_FILTER_LINEAR
} zcsr_paint_filter;

/* Primitive kinds (C2 §2). The command list is fixed; no arbitrary mask path. */
typedef enum zcsr_paint_command_type {
    ZCSR_PAINT_CMD_NONE = 0,
    ZCSR_PAINT_CMD_FILL_RECT,     /* solid axis-aligned rectangle */
    ZCSR_PAINT_CMD_ROUNDED_RECT,  /* rounded rectangle (radius in payload) */
    ZCSR_PAINT_CMD_STROKE_RECT,   /* rectangle outline (thickness in payload) */
    ZCSR_PAINT_CMD_LINE,          /* line segment, p0 -> p1, thickness in payload */
    ZCSR_PAINT_CMD_TEXT,          /* TextRun (shaping request or precomputed run) */
    ZCSR_PAINT_CMD_TEXTURE,       /* texture region with UV / filter / color space */
    ZCSR_PAINT_CMD_CLIP_PUSH,     /* push a rectangle clip onto the stack */
    ZCSR_PAINT_CMD_CLIP_POP       /* pop the current clip */
} zcsr_paint_command_type;

/* 2D point in Root Logical units. */
typedef struct zcsr_paint_point {
    float x;
    float y;
} zcsr_paint_point;

/* TextRun (C2 §5, DEC-TEXT-SHAPING-PROVIDER).
 *
 * Shaping/measurement is provided by engine zcsr/font.h + UIM uim_text_layout.h;
 * the translator only assembles this request/run and must not implement a second
 * font or shaping system. UTF-8 bytes are copied into the paint buffer's owned
 * arena at append time, so the finalized buffer stays self-contained and the
 * renderer never reads a UIM array that the next frame may rewrite.
 * 排版/度量由 engine font.h + UIM uim_text_layout.h 提供；翻译者只组装本请求/run，
 * 不自建第二套字体/排版。追加时 UTF-8 字节复制进 paint 缓冲自有的字节区，finalized
 * 缓冲自包含，渲染器不读取下一帧可能被改写的 UIM 内部数组。
 */
typedef struct zcsr_paint_text_run {
    const char*  utf8;          /* borrowed view into the buffer arena; valid while buffer alive */
    size_t       byte_count;    /* UTF-8 byte count; may be 0 (empty run) */
    uint32_t     font_index;    /* font slot in the renderer font registry; 0 = default bound font */
    uint32_t     font_generation; /* bumped on font reload/invalidation; stale font rejected */
    float        font_size;      /* logical pixels; renderer applies DPI once */
    ZCSR_Color   color;
    ZCSR_Alignment align;
    ZCSR_Rect    clip;           /* text-local logical clip; w<=0 or h<=0 => no text clip */
    bool         shaped;         /* true = line offsets below are precomputed; false = shaping request */
    size_t       line_count;
    const float* line_y_offsets; /* borrowed logical offsets; only valid when shaped */
    float        measured_width;  /* layout result (uim_text_layout) in logical units; 0 = unknown */
    float        measured_height; /* layout result line height; 0 = unknown */
} zcsr_paint_text_run;

/* Texture region payload (C2 §6). uv_rect is normalized 0..1; {0,0,1,1} covers the
 * whole texture. source_w/source_h are the resource's pixel size (0 = unknown).
 * has_alpha declares whether any texel may carry alpha < 1.
 * 纹理区域负载：uv_rect 归一化 0..1；source_w/h 为资源像素尺寸（0 = 未知）；
 * has_alpha 声明是否存在 alpha < 1 的 texel。 */
typedef struct zcsr_paint_texture_slot {
    zcsr_paint_texture_handle texture;
    ZCSR_Rect                 uv_rect;
    zcsr_paint_filter         filter;
    zcsr_texture_color_space  color_space;
    uint32_t                  source_w;
    uint32_t                  source_h;
    bool                      has_alpha;
    ZCSR_Color               tint;  /* applied under MULTIPLY blend */
} zcsr_paint_texture_slot;

/* One immutable draw command. The union payload is interpreted by `type`. */
typedef struct zcsr_paint_command {
    zcsr_paint_command_type type;
    ZCSR_Rect                rect;
    ZCSR_Color               color;
    zcsr_paint_blend_mode    blend;
    union {
        struct { float radius; }                rounded;
        struct { float thickness; }             stroke;
        struct { zcsr_paint_point p0, p1; float thickness; } line;
        zcsr_paint_text_run                     text;
        zcsr_paint_texture_slot                 texture;
    } u;
} zcsr_paint_command;

/* Render-target snapshot applied at submit time. dpi_scale > 0; the renderer is
 * the only place logical units are converted to physical pixels.
 * submit 时固化的渲染目标快照：dpi_scale > 0；逻辑→物理像素只在渲染器侧转换。 */
typedef struct zcsr_paint_target {
    float          dpi_scale;
    int            target_width_px;
    int            target_height_px;
    ZCSR_Rect      root_clip;   /* root logical clip (page viewport); w<=0|h<=0 => root open */
} zcsr_paint_target;

/* ==========================================================================
 * Command buffer lifecycle
 * ========================================================================== */

typedef struct zcsr_paint_buffer zcsr_paint_buffer;

typedef struct zcsr_paint_buffer_config {
    uint32_t command_capacity;     /* initial command array capacity; 0 = default */
    uint32_t byte_arena_capacity;   /* initial UTF-8 arena capacity; 0 = default */
} zcsr_paint_buffer_config;

/* Create a buffer in the mutable build state. NULL config uses defaults.
 * Returns NULL on out-of-memory.
 * 创建处于可变构建态的缓冲；NULL config 用默认容量；OOM 返回 NULL。 */
zcsr_paint_buffer* zcsr_paint_buffer_create(const zcsr_paint_buffer_config* config);

/* Destroy the buffer and every command/byte it owns. */
void zcsr_paint_buffer_destroy(zcsr_paint_buffer* buffer);

/* Drop all commands and arena bytes, keep allocated capacity. Back to the
 * mutable build state. Safe to call on a finalized/submitted buffer.
 * 清空全部命令与字节区、保留容量，回到可变构建态；finalize/submit 后也可调用。 */
void zcsr_paint_buffer_reset(zcsr_paint_buffer* buffer);

/* ---- Build phase: append primitives (mutable) -----------------------------
 * Appends are rejected with ZCSR_ERR_INVALID_STATE once the buffer is finalized.
 * Invalid arguments (NULL pointer, non-finite geometry, negative thickness)
 * are rejected and leave the buffer unchanged. */

ZCSR_Result zcsr_paint_append_fill_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                        ZCSR_Color color, zcsr_paint_blend_mode blend);

ZCSR_Result zcsr_paint_append_rounded_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                          float radius, ZCSR_Color color,
                                          zcsr_paint_blend_mode blend);

ZCSR_Result zcsr_paint_append_stroke_rect(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                         float thickness, ZCSR_Color color,
                                         zcsr_paint_blend_mode blend);

ZCSR_Result zcsr_paint_append_line(zcsr_paint_buffer* buffer,
                                   const zcsr_paint_point* p0, const zcsr_paint_point* p1,
                                   float thickness, ZCSR_Color color,
                                   zcsr_paint_blend_mode blend);

/* Assemble a TextRun. The UTF-8 bytes are copied into the owned arena; the run's
 * utf8 view remains valid until the buffer is reset or destroyed. */
ZCSR_Result zcsr_paint_append_text(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                   const zcsr_paint_text_run* run);

ZCSR_Result zcsr_paint_append_texture(zcsr_paint_buffer* buffer, const ZCSR_Rect* rect,
                                      const zcsr_paint_texture_slot* slot);

/* Push a rectangle clip. A NULL clip, or a rect with w<=0/h<=0, is an empty clip
 * (nothing draws while it is active). Out-of-root rects are intersected with the
 * root by the clip stack evaluator.
 * 推矩形裁剪；NULL 或 w/h<=0 表示空裁剪（激活期间不绘制）；越界矩形由裁剪栈与根裁剪相交。 */
ZCSR_Result zcsr_paint_append_clip_push(zcsr_paint_buffer* buffer, const ZCSR_Rect* clip);

/* Pop the current clip. A pop below the stack root is rejected (underflow). */
ZCSR_Result zcsr_paint_append_clip_pop(zcsr_paint_buffer* buffer);

/* Seal the build phase: afterwards the command list is immutable. Returns
 * ZCSR_ERR_INVALID_STATE if already finalized. */
ZCSR_Result zcsr_paint_buffer_finalize(zcsr_paint_buffer* buffer);

/* Read-only view lent to a renderer. Valid from zcsr_paint_submit until
 * zcsr_paint_release; pointers inside must not be dereferenced after release.
 * 借出给渲染器的只读视图：submit 起有效，release 后不得解引用其中指针。 */
typedef struct zcsr_paint_view {
    const zcsr_paint_command* commands;
    size_t                     command_count;
    zcsr_paint_target          target;
} zcsr_paint_view;

/* Submit a finalized buffer. The target snapshot is copied into the view.
 * Returns ZCSR_ERR_INVALID_STATE unless the buffer is finalized. */
ZCSR_Result zcsr_paint_submit(const zcsr_paint_buffer* buffer,
                              const zcsr_paint_target* target, zcsr_paint_view* out_view);

/* Return a previously lent view. The buffer stays finalized; another submit
 * may follow. Does not free any GPU resource — retirement goes through the
 * retire queue below.
 * 归还已借出的视图；缓冲保持 finalized，可再次 submit。不释放 GPU 资源——资源退役走
 * 下面的 retire 队列。 */
void zcsr_paint_release(zcsr_paint_buffer* buffer, zcsr_paint_view* view);

/* Inspection accessors (valid after finalize; NULL-safe on an empty buffer). */
size_t zcsr_paint_command_count(const zcsr_paint_buffer* buffer);
ZCSR_Result zcsr_paint_get_command(const zcsr_paint_buffer* buffer, size_t index,
                                  zcsr_paint_command* out);

/* ==========================================================================
 * Clip stack evaluator (CPU; shared by tests and the GL consumer)
 *
 * First version: rectangle clips only. Push intersects with the active clip;
 * pop restores the previous level. An empty clip is preserved as an empty
 * scissor; it never widens an outer clip.
 * 裁剪栈求值器（CPU；测试与 GL 消费者共用）。首版仅矩形裁剪：push 与当前裁剪相交，
 * pop 恢复上一层；空裁剪保持空 scissor，不会放大外层裁剪。
 * ========================================================================== */
#define ZCSR_PAINT_CLIP_STACK_DEPTH 16

typedef struct zcsr_paint_clip_stack {
    ZCSR_Rect  stack[ZCSR_PAINT_CLIP_STACK_DEPTH];
    int        depth;
    ZCSR_Rect  root;
} zcsr_paint_clip_stack;

void zcsr_paint_clip_stack_init(zcsr_paint_clip_stack* stack, const ZCSR_Rect* root);
bool zcsr_paint_clip_stack_push(zcsr_paint_clip_stack* stack, const ZCSR_Rect* clip,
                                ZCSR_Rect* out_current);
bool zcsr_paint_clip_stack_pop(zcsr_paint_clip_stack* stack, ZCSR_Rect* out_current);
const ZCSR_Rect* zcsr_paint_clip_stack_current(const zcsr_paint_clip_stack* stack);

/* Logical -> physical pixel scissor (C2 §3, §4). Applies dpi_scale once, rounds to
 * the nearest pixel, and clamps to the render target. An empty logical rect yields
 * an empty scissor (w=0, h=0). Returns false on NULL arguments.
 * 逻辑→物理像素 scissor：DPI 只乘一次，就近取整并钳制到渲染目标；空逻辑矩形产出
 * 空 scissor。 */
typedef struct zcsr_paint_scissor {
    int x, y, w, h;
} zcsr_paint_scissor;

bool zcsr_paint_logical_to_scissor(const ZCSR_Rect* logical, const zcsr_paint_target* target,
                                   zcsr_paint_scissor* out);

/* Rounded-rectangle corner inset (pure CPU, shared by the GL consumer and tests).
 *
 * For a rounded rect of height `height` and corner radius `radius`, returns the
 * left/right inset of the silhouette at vertical offset `dy` from the top edge
 * (logical units). At the top/bottom edge the inset equals the radius; at the
 * middle band the inset is zero. Radius is clamped to half the height by this
 * helper; the GL consumer additionally clamps it to half the width.
 * 圆角矩形角部内缩量（纯 CPU，渲染消费者与测试共用）：height 高、radius 圆角，
 * 返回距顶边 dy 处轮廓左右内缩量；边沿处内缩等于 radius，中段为 0。 */
float zcsr_paint_rounded_inset(float radius, float height, float dy);

/* Maximum number of horizontal strips a rounded rect decomposes into. */
#define ZCSR_PAINT_ROUNDED_MAX_BANDS 48u

/* One horizontal strip of the rounded-rectangle silhouette, in the same
 * coordinate space as `height` (logical or physical; the GL consumer multiplies
 * coordinates by DPI). y_offset is the strip center from the top edge; inset is
 * the left/right corner inset along that strip.
 * 圆角矩形轮廓的一条水平条带；y_offset 为距顶边中心，inset 为该条左右角部内缩。 */
typedef struct zcsr_paint_span {
    float y_offset;
    float inset;
} zcsr_paint_span;

/* Plan the rounded-rectangle strip decomposition (pure CPU). Fills `out` with
 * up to `cap` strips; `band_count` is the requested number of strips (0 lets
 * the helper pick ceil(height)). Returns the number of usable strips, 0 when
 * the geometry is degenerate. The GL consumer loops this plan and submits one
 * fill_rect per strip; it must not recompute the inset separately.
 * 规划圆角矩形条带分解（纯 CPU）：按 band_count 填充 out，返回可用条数；GL 消费者
 * 逐条提交 fill_rect，不得另算内缩。 */
size_t zcsr_paint_rounded_spans(float radius, float height, size_t band_count,
                               zcsr_paint_span* out, size_t cap);

/* ==========================================================================
 * Fence retire queue (C2 §8, Lifetime)
 *
 * The producer queues resources that may still be referenced by a frame whose
 * GPU work has not completed, tagged with the submission fence the GPU must
 * pass before the resource can be destroyed. The consumer drains entries once
 * the completed fence is advanced past them. A stale texture handle still
 * carries its generation, so a reused slot cannot be confused with a live one.
 * 延迟回收队列：生产者把 GPU 尚未完成的帧可能引用的资源入队，附带必须越过的 fence；
 * 消费者在已完成 fence 推进后取出退役资源。退役句柄仍带 generation，槽位复用不会
 * 与现役资源混淆。
 *
 * The queue itself does not call GL; destroying a queued texture is the caller's
 * step after drain.
 * 队列本身不调用 GL；取出退役句柄后由调用方执行实际销毁。
 * ========================================================================== */
typedef struct zcsr_paint_retire_entry {
    zcsr_paint_texture_handle texture;
    uint64_t                  fence_value;
    uint32_t                  tag;
} zcsr_paint_retire_entry;

typedef struct zcsr_paint_retire_queue zcsr_paint_retire_queue;

/* Create a retire queue with the given initial slot capacity (0 = default). */
zcsr_paint_retire_queue* zcsr_paint_retire_create(uint32_t capacity);

/* Destroy the queue. Any still-pending entries are dropped without destroying
 * their textures; the caller must own that lifecycle. */
void zcsr_paint_retire_destroy(zcsr_paint_retire_queue* queue);

/* Queue a retired resource with its fence. Fence values are opaque submission
 * tokens; monotonicity is the caller's contract. */
ZCSR_Result zcsr_paint_retire_submit(zcsr_paint_retire_queue* queue,
                                    zcsr_paint_texture_handle texture,
                                    uint64_t fence_value, uint32_t tag);

/* Pop every entry with fence_value <= completed_fence into out[]. Returns the
 * number written (never more than capacity). Entries above the fence stay queued. */
size_t zcsr_paint_retire_drain(zcsr_paint_retire_queue* queue, uint64_t completed_fence,
                               zcsr_paint_retire_entry* out, size_t capacity);

/* Number of entries still waiting for a fence. */
size_t zcsr_paint_retire_pending(const zcsr_paint_retire_queue* queue);

/* ==========================================================================
 * GL consumer bridge (implemented in modules/ui/ui_paint_gl.c)
 *
 * The binding table maps neutral texture handles to engine glrender texture
 * handles (uint32, matching zcsr_gl_texture; 0 = missing resource). The
 * renderer consumes the finalized view read-only inside the glrender begin/flush
 * batch, mirroring the existing engine UI backend contract.
 * 绑定表把中立纹理句柄映射到 glrender 纹理句柄（uint32，与 zcsr_gl_texture 一致；
 * 0 = 缺资源）。渲染器在 glrender begin/flush 批次内只读消费 finalized 视图。
 * ========================================================================== */
typedef struct zcsr_paint_gl_binding {
    zcsr_paint_texture_handle handle;
    uint32_t                  gl_texture;
} zcsr_paint_gl_binding;

/* Consume one immutable paint view. Must be called inside zcsr_gl_begin /
 * zcsr_gl_flush (the glrender batch contract). Does not mutate the paint buffer.
 * A missing texture renders an explicit placeholder rather than a gray block.
 * 在 zcsr_gl_begin/zcsr_gl_flush 批次内调用；不改动 paint 缓冲；缺纹理画明确占位。 */
ZCSR_Result zcsr_paint_gl_render(zcsr_gl_renderer* renderer, const zcsr_paint_view* view,
                                 const zcsr_paint_gl_binding* bindings, size_t binding_count);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_UI_PAINT_H */
