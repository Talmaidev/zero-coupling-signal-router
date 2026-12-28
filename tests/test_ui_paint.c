/* tests/test_ui_paint.c — headless CPU contract tests for the neutral Paint
 * command buffer (C2, DEC-PAINT-ROLES). No GL context is required: the GL
 * consumer TU is linked but none of its entries are exercised here.
 * Paint 中立命令缓冲的无头 CPU 契约测试；不需要 GL 上下文。
 */
#include <zcsr/ui_paint.h>

#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static ZCSR_Rect make_rect(float x, float y, float w, float h) {
    ZCSR_Rect r;
    r.x = x; r.y = y; r.width = w; r.height = h;
    return r;
}

static ZCSR_Color make_color(float r, float g, float b, float a) {
    ZCSR_Color c;
    c.r = r; c.g = g; c.b = b; c.a = a;
    return c;
}

static void test_command_order(void) {
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_command cmd;
    ZCSR_Rect r = make_rect(10.0f, 20.0f, 100.0f, 40.0f);
    ZCSR_Color c = make_color(0.2f, 0.3f, 0.4f, 1.0f);
    zcsr_paint_point p0 = { 0.0f, 0.0f };
    zcsr_paint_point p1 = { 10.0f, 20.0f };
    zcsr_paint_text_run run;
    zcsr_paint_texture_slot slot;
    const zcsr_paint_command_type expected[8] = {
        ZCSR_PAINT_CMD_FILL_RECT,
        ZCSR_PAINT_CMD_ROUNDED_RECT,
        ZCSR_PAINT_CMD_STROKE_RECT,
        ZCSR_PAINT_CMD_LINE,
        ZCSR_PAINT_CMD_TEXT,
        ZCSR_PAINT_CMD_TEXTURE,
        ZCSR_PAINT_CMD_CLIP_PUSH,
        ZCSR_PAINT_CMD_CLIP_POP
    };
    size_t i;

    assert(b != NULL);
    memset(&run, 0, sizeof(run));
    run.utf8 = "ok";
    run.byte_count = 2u;
    run.font_size = 14.0f;
    run.color = c;
    run.align = ZCSR_ALIGN_CENTER;
    run.clip = make_rect(0.0f, 0.0f, 0.0f, 0.0f);

    memset(&slot, 0, sizeof(slot));
    slot.texture = zcsr_paint_texture_handle_invalid();
    slot.uv_rect = make_rect(0.0f, 0.0f, 1.0f, 1.0f);
    slot.filter = ZCSR_PAINT_FILTER_LINEAR;
    slot.color_space = ZCSR_COLOR_SPACE_DISPLAY;
    slot.has_alpha = true;
    slot.tint = make_color(1.0f, 1.0f, 1.0f, 1.0f);

    assert(zcsr_paint_append_fill_rect(b, &r, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_append_rounded_rect(b, &r, 6.0f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_append_stroke_rect(b, &r, 1.5f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_append_line(b, &p0, &p1, 2.0f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_append_text(b, &r, &run) == ZCSR_OK);
    assert(zcsr_paint_append_texture(b, &r, &slot) == ZCSR_OK);
    assert(zcsr_paint_append_clip_push(b, &r) == ZCSR_OK);
    assert(zcsr_paint_append_clip_pop(b) == ZCSR_OK);

    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);
    assert(zcsr_paint_command_count(b) == 8u);
    for (i = 0u; i < 8u; ++i) {
        assert(zcsr_paint_get_command(b, i, &cmd) == ZCSR_OK);
        assert(cmd.type == expected[i]);
    }
    /* Rounded radius / stroke thickness survive assembly. */
    assert(zcsr_paint_get_command(b, 1u, &cmd) == ZCSR_OK);
    assert(fabsf(cmd.u.rounded.radius - 6.0f) < 1e-6f);
    assert(zcsr_paint_get_command(b, 2u, &cmd) == ZCSR_OK);
    assert(fabsf(cmd.u.stroke.thickness - 1.5f) < 1e-6f);

    zcsr_paint_buffer_destroy(b);
}

static void test_clip_stack(void) {
    zcsr_paint_clip_stack stack;
    ZCSR_Rect root = make_rect(0.0f, 0.0f, 800.0f, 600.0f);
    ZCSR_Rect inner = make_rect(100.0f, 50.0f, 200.0f, 100.0f);
    ZCSR_Rect nested = make_rect(150.0f, 70.0f, 100.0f, 100.0f);
    ZCSR_Rect out_of_root = make_rect(700.0f, 500.0f, 200.0f, 200.0f);
    ZCSR_Rect empty = make_rect(0.0f, 0.0f, 0.0f, 0.0f);
    ZCSR_Rect current;

    zcsr_paint_clip_stack_init(&stack, &root);
    assert(zcsr_paint_clip_stack_current(&stack) != NULL);
    assert(fabsf(zcsr_paint_clip_stack_current(&stack)->width - 800.0f) < 1e-6f);

    /* Nested push: intersect inner with root. */
    assert(zcsr_paint_clip_stack_push(&stack, &inner, &current) == true);
    assert(fabsf(current.x - 100.0f) < 1e-6f && fabsf(current.y - 50.0f) < 1e-6f);
    assert(fabsf(current.width - 200.0f) < 1e-6f && fabsf(current.height - 100.0f) < 1e-6f);

    /* Deeper nested intersect. */
    assert(zcsr_paint_clip_stack_push(&stack, &nested, &current) == true);
    assert(fabsf(current.x - 150.0f) < 1e-6f && fabsf(current.y - 70.0f) < 1e-6f);
    assert(fabsf(current.width - 100.0f) < 1e-6f && fabsf(current.height - 80.0f) < 1e-6f);

    /* Out-of-root push: clamped to the active clip intersection. */
    assert(zcsr_paint_clip_stack_push(&stack, &out_of_root, &current) == true);
    assert(current.width <= 0.0f || current.height <= 0.0f);  /* empty after intersection */

    /* Empty clip stays empty and never widens the outer clip. */
    assert(zcsr_paint_clip_stack_push(&stack, &empty, &current) == true);
    assert(current.width <= 0.0f && current.height <= 0.0f);

    /* Pop twice back to the nested level, then to inner, then to root. */
    assert(zcsr_paint_clip_stack_pop(&stack, &current) == true);
    assert(current.width <= 0.0f);
    assert(zcsr_paint_clip_stack_pop(&stack, &current) == true);
    assert(fabsf(current.width - 100.0f) < 1e-6f);
    assert(zcsr_paint_clip_stack_pop(&stack, &current) == true);
    assert(fabsf(current.width - 200.0f) < 1e-6f);
    assert(zcsr_paint_clip_stack_pop(&stack, &current) == true);
    assert(fabsf(current.width - 800.0f) < 1e-6f);
    /* Pop below root is rejected. */
    assert(zcsr_paint_clip_stack_pop(&stack, &current) == false);
}

static void check_scissor(const zcsr_paint_scissor* s, int x, int y, int w, int h) {
    assert(s->x == x && s->y == y && s->w == w && s->h == h);
}

static void test_dpi_scissor(void) {
    zcsr_paint_target target;
    ZCSR_Rect r = make_rect(10.0f, 20.0f, 100.0f, 40.0f);
    zcsr_paint_scissor s;

    target.target_width_px = 1000;
    target.target_height_px = 800;
    target.root_clip = make_rect(0.0f, 0.0f, 1000.0f, 800.0f);

    /* 100%: logical maps 1:1. */
    target.dpi_scale = 1.0f;
    assert(zcsr_paint_logical_to_scissor(&r, &target, &s) == true);
    check_scissor(&s, 10, 20, 100, 40);

    /* 125%: 100 logical -> 125 px. */
    target.dpi_scale = 1.25f;
    assert(zcsr_paint_logical_to_scissor(&r, &target, &s) == true);
    check_scissor(&s, 13, 25, 125, 50);

    /* 150%: 100 logical -> 150 px. */
    target.dpi_scale = 1.5f;
    assert(zcsr_paint_logical_to_scissor(&r, &target, &s) == true);
    check_scissor(&s, 15, 30, 150, 60);

    /* Clamp to the render target: a rect spilling past the right/bottom edge. */
    target.dpi_scale = 1.0f;
    r = make_rect(900.0f, 700.0f, 200.0f, 200.0f);
    assert(zcsr_paint_logical_to_scissor(&r, &target, &s) == true);
    check_scissor(&s, 900, 700, 100, 100);

    /* Empty logical rect yields an empty scissor. */
    r = make_rect(0.0f, 0.0f, 0.0f, 0.0f);
    assert(zcsr_paint_logical_to_scissor(&r, &target, &s) == true);
    check_scissor(&s, 0, 0, 0, 0);
}

static void test_text_utf8_chinese(void) {
    const char* zh = "设置面板";   /* 4 Chinese chars, 12 UTF-8 bytes */
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_text_run run;
    zcsr_paint_command cmd;
    ZCSR_Rect r = make_rect(0.0f, 0.0f, 200.0f, 30.0f);

    assert(b != NULL);
    memset(&run, 0, sizeof(run));
    run.utf8 = zh;
    run.byte_count = strlen(zh);
    run.font_size = 16.0f;
    run.color = make_color(1.0f, 1.0f, 1.0f, 1.0f);
    run.align = ZCSR_ALIGN_START;
    run.clip = make_rect(0.0f, 0.0f, 0.0f, 0.0f);

    assert(run.byte_count == 12u);
    assert(zcsr_paint_append_text(b, &r, &run) == ZCSR_OK);
    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);
    assert(zcsr_paint_get_command(b, 0u, &cmd) == ZCSR_OK);
    assert(cmd.type == ZCSR_PAINT_CMD_TEXT);
    assert(cmd.u.text.byte_count == 12u);
    assert(memcmp(cmd.u.text.utf8, zh, 12u) == 0);
    assert(cmd.u.text.utf8[12] == '\0');  /* NUL-terminated arena copy */
    zcsr_paint_buffer_destroy(b);
}

static void test_rounded_geometry(void) {
    /* Radius is preserved on the command, and the corner inset follows a real
     * arc: narrow at the edge, zero in the middle band. Not a plain rectangle. */
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_command cmd;
    ZCSR_Rect r = make_rect(0.0f, 0.0f, 100.0f, 40.0f);
    ZCSR_Color c = make_color(1.0f, 0.0f, 0.0f, 1.0f);
    float edge, middle, band;
    assert(b != NULL);

    assert(zcsr_paint_append_rounded_rect(b, &r, 8.0f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);
    assert(zcsr_paint_get_command(b, 0u, &cmd) == ZCSR_OK);
    assert(cmd.type == ZCSR_PAINT_CMD_ROUNDED_RECT);
    assert(fabsf(cmd.u.rounded.radius - 8.0f) < 1e-6f);

    /* height 40, radius 8: edge inset 8, mid band inset 0, monotonic 0..8. */
    edge = zcsr_paint_rounded_inset(8.0f, 40.0f, 0.0f);
    middle = zcsr_paint_rounded_inset(8.0f, 40.0f, 20.0f);
    band = zcsr_paint_rounded_inset(8.0f, 40.0f, 4.0f);
    assert(fabsf(edge - 8.0f) < 1e-5f);
    assert(middle == 0.0f);
    assert(band < edge && band > 0.0f);

    /* Radius clamped to half the height by the pure helper. */
    assert(zcsr_paint_rounded_inset(100.0f, 20.0f, 0.0f) <= 10.0f + 1e-5f);
    zcsr_paint_buffer_destroy(b);
}

static void test_rounded_spans(void) {
    zcsr_paint_span spans[ZCSR_PAINT_ROUNDED_MAX_BANDS];
    size_t n, i;

    /* height 40, radius 8, one strip per pixel: 40 strips, edge inset 8, the
     * exact middle strip inset 0, and top/bottom rows symmetric. */
    n = zcsr_paint_rounded_spans(8.0f, 40.0f, 40u, spans,
                                 ZCSR_PAINT_ROUNDED_MAX_BANDS);
    assert(n == 40u);
    /* Each strip inset matches the shared helper at the strip center; the outer
     * strips carry the largest inset, the exact middle strip is full width. */
    assert(fabsf(spans[0].inset - zcsr_paint_rounded_inset(8.0f, 40.0f, spans[0].y_offset)) < 1e-5f);
    assert(fabsf(spans[n - 1u].inset - spans[0].inset) < 1e-5f);
    assert(spans[n / 2u].inset == 0.0f);
    for (i = 0u; i < n; ++i) {
        size_t mir = n - 1u - i;
        assert(fabsf(spans[i].inset - spans[mir].inset) < 1e-5f);
        assert(spans[i].inset >= 0.0f && spans[i].inset <= 8.0f + 1e-5f);
    }

    /* band_count 0 picks ceil(height); oversized band_count is capped to MAX. */
    n = zcsr_paint_rounded_spans(8.0f, 40.0f, 0u, spans,
                                 ZCSR_PAINT_ROUNDED_MAX_BANDS);
    assert(n == 40u);
    n = zcsr_paint_rounded_spans(8.0f, 40.0f, 10000u, spans,
                                 ZCSR_PAINT_ROUNDED_MAX_BANDS);
    assert(n == ZCSR_PAINT_ROUNDED_MAX_BANDS);

    /* Degenerate geometry yields no strips. */
    assert(zcsr_paint_rounded_spans(8.0f, 0.0f, 10u, spans,
                                    ZCSR_PAINT_ROUNDED_MAX_BANDS) == 0u);
    assert(zcsr_paint_rounded_spans(0.0f, 40.0f, 10u, spans,
                                    ZCSR_PAINT_ROUNDED_MAX_BANDS) == 0u);

    /* Capsule: radius >= half height rounds to a stadium; edge inset = half
     * height, middle band full width (inset 0). */
    n = zcsr_paint_rounded_spans(100.0f, 20.0f, 20u, spans,
                                 ZCSR_PAINT_ROUNDED_MAX_BANDS);
    assert(n == 20u);
    assert(fabsf(spans[0].inset - zcsr_paint_rounded_inset(100.0f, 20.0f, spans[0].y_offset)) < 1e-5f);
    assert(spans[n / 2u].inset <= 0.02f);
}

static void test_text_utf8_ownership(void) {
    /* The finalized command must hold its own UTF-8 copy; the caller's stack
     * buffer may be freed/overwritten afterwards without corrupting the run. */
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_text_run run;
    zcsr_paint_command cmd;
    ZCSR_Rect r = make_rect(0.0f, 0.0f, 200.0f, 30.0f);
    char scratch[32];
    const char* zh = "设置面板";
    size_t len = strlen(zh);
    assert(b != NULL);
    memcpy(scratch, zh, len + 1u);
    memset(&run, 0, sizeof(run));
    run.utf8 = scratch;
    run.byte_count = len;
    run.font_size = 16.0f;
    run.color = make_color(1.0f, 1.0f, 1.0f, 1.0f);
    run.align = ZCSR_ALIGN_START;
    assert(zcsr_paint_append_text(b, &r, &run) == ZCSR_OK);
    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);
    /* Overwrite the caller scratch; the arena copy must survive. */
    memset(scratch, 'X', sizeof(scratch));
    assert(zcsr_paint_get_command(b, 0u, &cmd) == ZCSR_OK);
    assert(cmd.type == ZCSR_PAINT_CMD_TEXT);
    assert(cmd.u.text.byte_count == len);
    assert(memcmp(cmd.u.text.utf8, zh, len) == 0);
    assert(cmd.u.text.utf8[len] == '\0');
    zcsr_paint_buffer_destroy(b);
}

static void test_text_alignment(void) {
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_text_run run;
    zcsr_paint_command cmd;
    ZCSR_Rect r = make_rect(0.0f, 0.0f, 200.0f, 30.0f);
    const char* text = "Label";
    size_t i;
    ZCSR_Alignment aligns[3] = { ZCSR_ALIGN_START, ZCSR_ALIGN_CENTER, ZCSR_ALIGN_END };
    assert(b != NULL);

    for (i = 0u; i < 3u; ++i) {
        memset(&run, 0, sizeof(run));
        run.utf8 = text;
        run.byte_count = strlen(text);
        run.font_size = 16.0f;
        run.color = make_color(1.0f, 1.0f, 1.0f, 1.0f);
        run.align = aligns[i];
        run.measured_width = 54.0f;
        run.measured_height = 16.0f;
        assert(zcsr_paint_append_text(b, &r, &run) == ZCSR_OK);
    }
    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);
    for (i = 0u; i < 3u; ++i) {
        assert(zcsr_paint_get_command(b, i, &cmd) == ZCSR_OK);
        assert(cmd.type == ZCSR_PAINT_CMD_TEXT);
        assert(cmd.u.text.align == aligns[i]);
        assert(fabsf(cmd.u.text.measured_width - 54.0f) < 1e-6f);
        assert(fabsf(cmd.u.text.measured_height - 16.0f) < 1e-6f);
    }
    zcsr_paint_buffer_destroy(b);
}

static void test_texture_generation(void) {
    zcsr_paint_texture_handle a = { 7u, 1u };
    zcsr_paint_texture_handle b1 = { 7u, 1u };
    zcsr_paint_texture_handle b2 = { 7u, 2u };  /* slot reused, new generation */
    zcsr_paint_texture_handle c = { 9u, 1u };

    assert(zcsr_paint_texture_handle_valid(a) == true);
    assert(zcsr_paint_texture_handle_equal(a, b1) == true);
    assert(zcsr_paint_texture_handle_equal(a, b2) == false);  /* stale generation */
    assert(zcsr_paint_texture_handle_equal(a, c) == false);
    assert(zcsr_paint_texture_handle_valid(zcsr_paint_texture_handle_invalid()) == false);
}

static void test_retire_fence(void) {
    zcsr_paint_retire_queue* q = zcsr_paint_retire_create(4u);
    zcsr_paint_retire_entry out[4];
    zcsr_paint_texture_handle h1 = { 1u, 1u };
    zcsr_paint_texture_handle h2 = { 2u, 1u };
    zcsr_paint_texture_handle h3 = { 3u, 1u };
    size_t n;

    assert(q != NULL);
    assert(zcsr_paint_retire_submit(q, h1, 1u, 0u) == ZCSR_OK);
    assert(zcsr_paint_retire_submit(q, h2, 2u, 1u) == ZCSR_OK);
    assert(zcsr_paint_retire_submit(q, h3, 3u, 2u) == ZCSR_OK);
    assert(zcsr_paint_retire_pending(q) == 3u);

    /* Completed fence 2: only entries with fence <= 2 are retired. */
    n = zcsr_paint_retire_drain(q, 2u, out, 4u);
    assert(n == 2u);
    assert(zcsr_paint_retire_pending(q) == 1u);
    assert(zcsr_paint_texture_handle_equal(out[0].texture, h1) == true);
    assert(zcsr_paint_texture_handle_equal(out[1].texture, h2) == true);

    n = zcsr_paint_retire_drain(q, 3u, out, 4u);
    assert(n == 1u);
    assert(zcsr_paint_retire_pending(q) == 0u);

    zcsr_paint_retire_destroy(q);
}

static void test_lifecycle_immutable(void) {
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    zcsr_paint_view view;
    zcsr_paint_target target;
    ZCSR_Rect r = make_rect(0.0f, 0.0f, 10.0f, 10.0f);
    ZCSR_Color c = make_color(1.0f, 0.0f, 0.0f, 1.0f);
    target.dpi_scale = 1.0f;
    target.target_width_px = 800;
    target.target_height_px = 600;
    target.root_clip = make_rect(0.0f, 0.0f, 800.0f, 600.0f);

    assert(b != NULL);
    assert(zcsr_paint_append_fill_rect(b, &r, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    assert(zcsr_paint_buffer_finalize(b) == ZCSR_OK);

    /* After finalize, further appends are rejected (immutable). */
    assert(zcsr_paint_append_fill_rect(b, &r, c, ZCSR_PAINT_BLEND_SOURCE_OVER) ==
           ZCSR_ERR_INVALID_STATE);

    assert(zcsr_paint_submit(b, &target, &view) == ZCSR_OK);
    assert(view.command_count == 1u);
    /* A second submit while lent out is rejected. */
    assert(zcsr_paint_submit(b, &target, &view) == ZCSR_ERR_INVALID_STATE);

    zcsr_paint_release(b, &view);
    assert(view.commands == NULL);

    /* Reset restores the mutable build phase. */
    zcsr_paint_buffer_reset(b);
    assert(zcsr_paint_command_count(b) == 0u);
    assert(zcsr_paint_append_fill_rect(b, &r, c, ZCSR_PAINT_BLEND_SOURCE_OVER) == ZCSR_OK);
    zcsr_paint_buffer_destroy(b);
}

static void test_invalid_args(void) {
    zcsr_paint_buffer* b = zcsr_paint_buffer_create(NULL);
    ZCSR_Rect good = make_rect(0.0f, 0.0f, 10.0f, 10.0f);
    ZCSR_Color c = make_color(1.0f, 0.0f, 0.0f, 1.0f);
    zcsr_paint_point p0 = { 0.0f, 0.0f };
    zcsr_paint_point p1 = { 10.0f, 10.0f };

    assert(b != NULL);
    /* NULL buffer / NULL rect / negative thickness are rejected. */
    assert(zcsr_paint_append_fill_rect(NULL, &good, c, ZCSR_PAINT_BLEND_SOURCE_OVER) ==
           ZCSR_ERR_NULL_POINTER);
    assert(zcsr_paint_append_fill_rect(b, NULL, c, ZCSR_PAINT_BLEND_SOURCE_OVER) ==
           ZCSR_ERR_NULL_POINTER);
    assert(zcsr_paint_append_stroke_rect(b, &good, -1.0f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) ==
           ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_paint_append_line(b, &p0, &p1, 0.0f, c, ZCSR_PAINT_BLEND_SOURCE_OVER) ==
           ZCSR_ERR_INVALID_ARGUMENT);
    /* Clip pop below root is rejected. */
    assert(zcsr_paint_append_clip_pop(b) == ZCSR_ERR_INVALID_STATE);

    zcsr_paint_buffer_destroy(b);
}

int main(void) {
    test_command_order();
    test_clip_stack();
    test_dpi_scissor();
    test_text_utf8_chinese();
    test_text_alignment();
    test_rounded_geometry();
    test_rounded_spans();
    test_text_utf8_ownership();
    test_texture_generation();
    test_retire_fence();
    test_lifecycle_immutable();
    test_invalid_args();
    return 0;
}
