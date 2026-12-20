/* tests/test_ui_runtime.c — UI fixed-pool contract:
 * instance pool exhaustion, node capacity, embedded text limit, draw list. */
#include "zcsr/ui.h"
#include "zcsr/ui_label.h"
#include "zcsr/ui_toggle.h"
#include "zcsr/ui_slider.h"
#include "zcsr/ui_dropdown.h"
#include "zcsr/ui_text_input.h"
#include "zcsr/ui_scroll_view.h"
#include "zcsr/ui_separator.h"
#include "zcsr/ui_image.h"
#include "zcsr/ui_draw_v2.h"
#include "zcsr/ui_input.h"
#include "zcsr/ui_event.h"

#include <assert.h>
#include <string.h>

static ZCSR_UIConfig make_config(uint32_t max_nodes, uint32_t events, uint32_t draws)
{
    ZCSR_UIConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_nodes = max_nodes;
    cfg.event_queue_capacity = events;
    cfg.draw_command_capacity = draws;
    cfg.viewport_width = 800.0f;
    cfg.viewport_height = 600.0f;
    return cfg;
}

static void test_instance_pool(void)
{
    ZCSR_UIConfig cfg = make_config(32u, 16u, 64u);
    ZCSR_UI* uis[4] = { NULL, NULL, NULL, NULL };
    ZCSR_UI* extra = NULL;
    size_t i;

    /* The fixed UI instance pool currently has four slots.  Fill all four,
     * then verify the next acquisition fails cleanly. */
    for (i = 0; i < 4u; ++i) {
        assert(zcsr_ui_create(&cfg, &uis[i]) == ZCSR_OK);
        assert(uis[i] != NULL);
    }
    assert(zcsr_ui_create(&cfg, &extra) == ZCSR_ERR_OUT_OF_MEMORY);
    assert(extra == NULL);

    for (i = 0; i < 4u; ++i) {
        zcsr_ui_destroy(uis[i]);
    }
    assert(zcsr_ui_create(&cfg, &extra) == ZCSR_OK);
    assert(extra != NULL);
    zcsr_ui_destroy(extra);
}

static void test_capacity_rejection(void)
{
    ZCSR_UIConfig cfg = make_config(257u, 16u, 64u);
    ZCSR_UI* ui = NULL;
    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(ui == NULL);

    cfg = make_config(32u, 129u, 64u);
    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(ui == NULL);

    cfg = make_config(32u, 16u, 1025u);
    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(ui == NULL);
}

static void test_node_capacity(void)
{
    ZCSR_UIConfig cfg = make_config(2u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId first = ZCSR_NODE_INVALID;
    ZCSR_NodeId second = ZCSR_NODE_INVALID;
    ZCSR_NodeId third = ZCSR_NODE_INVALID;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &first) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &second) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &third) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(third == ZCSR_NODE_INVALID);
    zcsr_ui_destroy(ui);
}

static void test_embedded_text_limit(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 32u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId label = ZCSR_NODE_INVALID;
    ZCSR_Rect rect = { 10.0f, 10.0f, 300.0f, 20.0f };
    ZCSR_Rect out = { 0, 0, 0, 0 };
    char text[300];
    uint32_t draw_count = 0;

    memset(text, 'x', sizeof text - 1u);
    text[sizeof text - 1u] = '\0';

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &label) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, label, &rect) == ZCSR_OK);
    assert(zcsr_node_get_rect(ui, label, &out) == ZCSR_OK);
    assert(out.x == rect.x && out.y == rect.y);
    assert(out.width == rect.width && out.height == rect.height);

    assert(zcsr_label_set_text(ui, label, text, 255u) == ZCSR_OK);
    assert(zcsr_label_set_text(ui, label, text, 256u) == ZCSR_ERR_BUFFER_TOO_SMALL);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &draw_count) == ZCSR_OK);
    assert(draw_count == 1u);
    zcsr_ui_destroy(ui);
}

static void test_parent_offset_world_rect(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u, 64u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId parent = ZCSR_NODE_INVALID;
    ZCSR_NodeId child = ZCSR_NODE_INVALID;
    ZCSR_Rect rect;
    ZCSR_Rect world;
    ZCSR_Input in;
    ZCSR_UIEvent ev;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, ZCSR_NODE_INVALID, &parent) == ZCSR_OK);
    rect = (ZCSR_Rect){ 100.0f, 50.0f, 300.0f, 200.0f };
    assert(zcsr_node_set_rect(ui, parent, &rect) == ZCSR_OK);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, parent, &child) == ZCSR_OK);
    rect = (ZCSR_Rect){ 10.0f, 10.0f, 40.0f, 20.0f };
    assert(zcsr_node_set_rect(ui, child, &rect) == ZCSR_OK);

    assert(zcsr_node_get_world_rect(ui, child, &world) == ZCSR_OK);
    assert(world.x == 110.0f && world.y == 60.0f);
    assert(world.width == 40.0f && world.height == 20.0f);

    memset(&in, 0, sizeof(in));
    in.type = ZCSR_INPUT_POINTER_DOWN;
    in.pointer_position = (ZCSR_Vec2){ 120.0f, 70.0f };
    in.pointer_button = ZCSR_POINTER_LEFT;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    memset(&ev, 0, sizeof(ev));
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_BUTTON_CLICKED);
    assert(ev.source_node == child);

    zcsr_ui_destroy(ui);
}

static void test_draw_order_and_world_rect(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u, 64u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId bottom = ZCSR_NODE_INVALID;
    ZCSR_NodeId top = ZCSR_NODE_INVALID;
    ZCSR_NodeId parent = ZCSR_NODE_INVALID;
    ZCSR_NodeId child = ZCSR_NODE_INVALID;
    ZCSR_Rect rect;
    ZCSR_DrawCommand cmd;
    uint32_t count = 0;
    uint32_t i;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &bottom) == ZCSR_OK);
    rect = (ZCSR_Rect){ 0.0f, 0.0f, 50.0f, 10.0f };
    assert(zcsr_node_set_rect(ui, bottom, &rect) == ZCSR_OK);
    assert(zcsr_label_set_text(ui, bottom, "bottom", 6u) == ZCSR_OK);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &top) == ZCSR_OK);
    rect = (ZCSR_Rect){ 0.0f, 20.0f, 50.0f, 10.0f };
    assert(zcsr_node_set_rect(ui, top, &rect) == ZCSR_OK);
    assert(zcsr_label_set_text(ui, top, "top", 3u) == ZCSR_OK);
    assert(zcsr_node_set_z_order(ui, top, 10) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 2u);
    memset(&cmd, 0, sizeof(cmd));
    assert(zcsr_ui_get_draw_command(ui, 0u, &cmd) == ZCSR_OK);
    assert(cmd.source_node == bottom);
    assert(zcsr_ui_get_draw_command(ui, 1u, &cmd) == ZCSR_OK);
    assert(cmd.source_node == top);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, ZCSR_NODE_INVALID, &parent) == ZCSR_OK);
    rect = (ZCSR_Rect){ 100.0f, 50.0f, 300.0f, 200.0f };
    assert(zcsr_node_set_rect(ui, parent, &rect) == ZCSR_OK);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, parent, &child) == ZCSR_OK);
    rect = (ZCSR_Rect){ 10.0f, 10.0f, 40.0f, 20.0f };
    assert(zcsr_node_set_rect(ui, child, &rect) == ZCSR_OK);
    assert(zcsr_label_set_text(ui, child, "child", 5u) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);

    for (i = 0; i < count; i++) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        if (cmd.source_node == child) {
            assert(cmd.rect.x == 110.0f && cmd.rect.y == 60.0f);
            assert(cmd.rect.width == 40.0f && cmd.rect.height == 20.0f);
            break;
        }
    }
    assert(i < count);

    zcsr_ui_destroy(ui);
}

static void test_z_order_hit_matches_draw(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u, 64u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId bottom = ZCSR_NODE_INVALID;
    ZCSR_NodeId top = ZCSR_NODE_INVALID;
    ZCSR_Rect rect;
    ZCSR_Input in;
    ZCSR_UIEvent ev;
    ZCSR_DrawCommand cmd;
    uint32_t count = 0;
    uint32_t i;
    uint32_t first_bottom = 0xFFFFFFFFu;
    uint32_t first_top = 0xFFFFFFFFu;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, ZCSR_NODE_INVALID, &bottom) == ZCSR_OK);
    rect = (ZCSR_Rect){ 10.0f, 10.0f, 100.0f, 100.0f };
    assert(zcsr_node_set_rect(ui, bottom, &rect) == ZCSR_OK);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, ZCSR_NODE_INVALID, &top) == ZCSR_OK);
    rect = (ZCSR_Rect){ 30.0f, 30.0f, 100.0f, 100.0f };
    assert(zcsr_node_set_rect(ui, top, &rect) == ZCSR_OK);
    assert(zcsr_node_set_z_order(ui, top, 10) == ZCSR_OK);

    memset(&in, 0, sizeof(in));
    in.type = ZCSR_INPUT_POINTER_DOWN;
    in.pointer_position = (ZCSR_Vec2){ 50.0f, 50.0f };
    in.pointer_button = ZCSR_POINTER_LEFT;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    memset(&ev, 0, sizeof(ev));
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_BUTTON_CLICKED);
    assert(ev.source_node == top);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    for (i = 0; i < count; i++) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        if (cmd.source_node == bottom && first_bottom == 0xFFFFFFFFu) first_bottom = i;
        if (cmd.source_node == top && first_top == 0xFFFFFFFFu) first_top = i;
    }
    assert(first_bottom != 0xFFFFFFFFu);
    assert(first_top != 0xFFFFFFFFu);
    assert(first_top > first_bottom);

    zcsr_ui_destroy(ui);
}

static void test_event_pool_full(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 2u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId btn = ZCSR_NODE_INVALID;
    ZCSR_Input in;
    ZCSR_UIEvent ev;
    uint32_t dropped = 0;

    ZCSR_Rect btn_rect = { 0.0f, 0.0f, 50.0f, 50.0f };
    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_BUTTON, ZCSR_NODE_INVALID, &btn) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, btn, &btn_rect) == ZCSR_OK);

    memset(&in, 0, sizeof(in));
    in.pointer_button = ZCSR_POINTER_LEFT;
    in.pointer_id = 1u;
    in.pointer_position = (ZCSR_Vec2){ 5.0f, 5.0f };

    /* Two clicks fill the 2-slot queue; the third click overflows and is dropped. */
    in.type = ZCSR_INPUT_POINTER_DOWN;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    in.type = ZCSR_INPUT_POINTER_DOWN;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    in.type = ZCSR_INPUT_POINTER_DOWN;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    assert(zcsr_ui_get_dropped_events(ui, &dropped) == ZCSR_OK);
    assert(dropped >= 1u);

    /* The queue still serves the events that fit; no silent overflow. */
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_BUTTON_CLICKED);
    zcsr_ui_destroy(ui);
}

static void test_draw_pool_full(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 8u, 4u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId labels[6];
    ZCSR_Rect r = { 0.0f, 0.0f, 40.0f, 16.0f };
    uint32_t i;
    uint32_t dropped = 0;
    uint32_t count = 0;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    for (i = 0; i < 6u; i++) {
        assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &labels[i]) == ZCSR_OK);
        assert(zcsr_node_set_rect(ui, labels[i], &r) == ZCSR_OK);
        assert(zcsr_label_set_text(ui, labels[i], "x", 1u) == ZCSR_OK);
    }
    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_dropped_draw(ui, &dropped) == ZCSR_OK);
    assert(dropped >= 1u);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count <= 4u);
    zcsr_ui_destroy(ui);
}

static void test_toggle_set_text(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId tog = ZCSR_NODE_INVALID;
    char buf[32];
    uint32_t bytes = 0;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_TOGGLE, ZCSR_NODE_INVALID, &tog) == ZCSR_OK);
    /* A toggle is a valid text-bearing component: no button-only TYPE_MISMATCH. */
    assert(zcsr_toggle_set_text(ui, tog, "On", 2u) == ZCSR_OK);
    assert(zcsr_text_input_get_text(ui, tog, buf, sizeof buf, &bytes) == ZCSR_OK);
    assert(bytes == 2u && memcmp(buf, "On", 2u) == 0);

    /* NULL text with non-zero length is rejected. */
    assert(zcsr_toggle_set_text(ui, tog, NULL, 3u) == ZCSR_ERR_INVALID_ARGUMENT);
    zcsr_ui_destroy(ui);
}

static void test_slider_validation(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId sl = ZCSR_NODE_INVALID;
    float v = 0.0f;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SLIDER, ZCSR_NODE_INVALID, &sl) == ZCSR_OK);
    assert(zcsr_slider_set_range(ui, sl, 0.0f, 100.0f) == ZCSR_OK);
    assert(zcsr_slider_set_value(ui, sl, 50.0f) == ZCSR_OK);
    assert(zcsr_slider_get_value(ui, sl, &v) == ZCSR_OK && v == 50.0f);
    /* Out-of-range is refused honestly, not silently clamped. */
    assert(zcsr_slider_set_value(ui, sl, 150.0f) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_slider_set_value(ui, sl, -5.0f) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_slider_get_value(ui, sl, &v) == ZCSR_OK && v == 50.0f);
    /* Orientation has no draw path yet. */
    assert(zcsr_slider_set_orientation(ui, sl, true) == ZCSR_ERR_UNSUPPORTED);
    zcsr_ui_destroy(ui);
}

static void test_dropdown_validation(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId dd = ZCSR_NODE_INVALID;
    uint32_t count = 0;
    char long_text[40];

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_DROPDOWN, ZCSR_NODE_INVALID, &dd) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "A", 1u) == ZCSR_OK);
    /* NULL with non-zero length. */
    assert(zcsr_dropdown_add_item(ui, dd, NULL, 2u) == ZCSR_ERR_INVALID_ARGUMENT);
    /* Over-long: refused, no silent truncation (MAX_TEXT = 32). */
    memset(long_text, 'y', sizeof long_text);
    long_text[sizeof long_text - 1u] = '\0';
    assert(zcsr_dropdown_add_item(ui, dd, long_text, 32u) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(zcsr_dropdown_get_item_count(ui, dd, &count) == ZCSR_OK);
    assert(count == 1u);
    zcsr_ui_destroy(ui);
}

static void test_text_input_get_text_overflow(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId ti = ZCSR_NODE_INVALID;
    char small[4];
    uint32_t req = 0;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_TEXT_INPUT, ZCSR_NODE_INVALID, &ti) == ZCSR_OK);
    assert(zcsr_text_input_set_text(ui, ti, "hello", 5u) == ZCSR_OK);
    /* 5 bytes do not fit in a 4-byte buffer (needs 5 + NUL). */
    assert(zcsr_text_input_get_text(ui, ti, small, sizeof small, &req) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(req == 5u);
    zcsr_ui_destroy(ui);
}

static void test_unsupported_stubs(void)
{
    ZCSR_UIConfig cfg = make_config(6u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId label = ZCSR_NODE_INVALID;
    ZCSR_NodeId sep = ZCSR_NODE_INVALID;
    ZCSR_NodeId sv = ZCSR_NODE_INVALID;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &label) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SEPARATOR, ZCSR_NODE_INVALID, &sep) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SCROLL_VIEW, ZCSR_NODE_INVALID, &sv) == ZCSR_OK);

    assert(zcsr_label_set_alignment(ui, label, 0, 0) == ZCSR_ERR_UNSUPPORTED);
    assert(zcsr_separator_set_thickness(ui, sep, 2.0f) == ZCSR_ERR_UNSUPPORTED);
    assert(zcsr_separator_set_orientation(ui, sep, true) == ZCSR_ERR_UNSUPPORTED);
    assert(zcsr_scroll_view_set_scroll_axes(ui, sv, true, true) == ZCSR_ERR_UNSUPPORTED);
    assert(zcsr_scroll_view_set_scrollbar_visibility(ui, sv, true, true) == ZCSR_ERR_UNSUPPORTED);
    assert(zcsr_scroll_view_set_scrollbar_thickness(ui, sv, 4.0f) == ZCSR_ERR_UNSUPPORTED);
    zcsr_ui_destroy(ui);
}

static void test_payload_wiring(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u, 32u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId tog = ZCSR_NODE_INVALID;
    ZCSR_NodeId sl = ZCSR_NODE_INVALID;
    ZCSR_NodeId dd = ZCSR_NODE_INVALID;
    ZCSR_NodeId ti = ZCSR_NODE_INVALID;
    ZCSR_Rect r;
    ZCSR_Input in;
    ZCSR_UIEvent ev;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_TOGGLE, ZCSR_NODE_INVALID, &tog) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SLIDER, ZCSR_NODE_INVALID, &sl) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_DROPDOWN, ZCSR_NODE_INVALID, &dd) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_TEXT_INPUT, ZCSR_NODE_INVALID, &ti) == ZCSR_OK);

    r = (ZCSR_Rect){ 0.0f, 0.0f, 40.0f, 20.0f };
    assert(zcsr_node_set_rect(ui, tog, &r) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, sl, &r) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, dd, &r) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, ti, &r) == ZCSR_OK);

    assert(zcsr_slider_set_range(ui, sl, 0.0f, 100.0f) == ZCSR_OK);
    assert(zcsr_slider_set_value(ui, sl, 25.0f) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "one", 3u) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "two", 3u) == ZCSR_OK);
    assert(zcsr_text_input_set_text(ui, ti, "ab", 2u) == ZCSR_OK);

    memset(&in, 0, sizeof(in));
    in.type = ZCSR_INPUT_KEY_DOWN;

    /* Toggle: focus then space -> TOGGLE_CHANGED with bool payload. */
    assert(zcsr_ui_set_focus(ui, tog) == ZCSR_OK);
    in.key = ZCSR_UI_KEY_SPACE;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_TOGGLE_CHANGED);
    assert(ev.payload.data.toggle.value == true);

    /* Slider: focus then right arrow -> SLIDER_CHANGED with value/normalized. */
    assert(zcsr_ui_set_focus(ui, sl) == ZCSR_OK);
    in.key = ZCSR_UI_KEY_RIGHT;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_SLIDER_CHANGED);
    assert(ev.payload.data.slider.value == 35.0f);
    assert(ev.payload.data.slider.normalized > 0.0f &&
           ev.payload.data.slider.normalized < 1.0f);

    /* Dropdown: focus then space -> DROPDOWN_OPENED with item count. */
    assert(zcsr_ui_set_focus(ui, dd) == ZCSR_OK);
    in.key = ZCSR_UI_KEY_SPACE;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_DROPDOWN_OPENED);
    assert(ev.payload.data.dropdown.item_count == 2u);

    /* Text: focus then type a char -> TEXT_CHANGED with cursor/selection. */
    assert(zcsr_ui_set_focus(ui, ti) == ZCSR_OK);
    in.type = ZCSR_INPUT_TEXT;
    in.text_utf8 = "c";
    in.text_bytes = 1u;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_TEXT_CHANGED);
    assert(ev.payload.data.text.byte_length == 3u);
    assert(ev.payload.data.text.cursor_byte == 3u);

    zcsr_ui_destroy(ui);
}

static void test_nested_popup_hit(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u, 32u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId panel = ZCSR_NODE_INVALID;
    ZCSR_NodeId dd = ZCSR_NODE_INVALID;
    ZCSR_Rect r;
    ZCSR_Input in;
    ZCSR_UIEvent ev;
    int32_t sel = -1;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    /* Panel parent at (100,50); dropdown child at local (10,10) -> world (110,60). */
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &panel) == ZCSR_OK);
    r = (ZCSR_Rect){ 100.0f, 50.0f, 300.0f, 200.0f };
    assert(zcsr_node_set_rect(ui, panel, &r) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_DROPDOWN, panel, &dd) == ZCSR_OK);
    r = (ZCSR_Rect){ 10.0f, 10.0f, 120.0f, 24.0f };
    assert(zcsr_node_set_rect(ui, dd, &r) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "alpha", 5u) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "beta", 4u) == ZCSR_OK);

    memset(&in, 0, sizeof(in));
    in.pointer_button = ZCSR_POINTER_LEFT;
    in.pointer_id = 1u;

    /* Open the dropdown (world rect y 60..84; popup rows start at world y 84). */
    in.type = ZCSR_INPUT_POINTER_DOWN;
    in.pointer_position = (ZCSR_Vec2){ 120.0f, 70.0f };
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    while (zcsr_ui_poll_event(ui, &ev) == ZCSR_OK) { }

    /* Click the second popup row in world space: row 1 spans world y 108..132. */
    in.type = ZCSR_INPUT_POINTER_DOWN;
    in.pointer_position = (ZCSR_Vec2){ 120.0f, 120.0f };
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);
    in.type = ZCSR_INPUT_POINTER_UP;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    assert(zcsr_dropdown_get_selected(ui, dd, &sel) == ZCSR_OK);
    assert(sel == 1);
    zcsr_ui_destroy(ui);
}

static void test_image_fit_command(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId img = ZCSR_NODE_INVALID;
    ZCSR_Rect r = { 0.0f, 0.0f, 40.0f, 20.0f };
    ZCSR_DrawCommand cmd;
    uint32_t count = 0u;
    uint32_t i;
    int32_t fit = -1;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_IMAGE, ZCSR_NODE_INVALID, &img) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, img, &r) == ZCSR_OK);
    assert(zcsr_image_set_resource(ui, img, 7u) == ZCSR_OK);

    /* Out-of-range fit mode is rejected; the command carries the accepted mode. */
    assert(zcsr_image_set_fit_mode(ui, img, 3) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_image_set_fit_mode(ui, img, ZCSR_IMAGE_CONTAIN) == ZCSR_OK);
    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    for (i = 0u; i < count; ++i) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        if (cmd.source_node == img && cmd.type == ZCSR_DRAW_IMAGE) fit = cmd.image_fit;
    }
    assert(fit == ZCSR_IMAGE_CONTAIN);

    assert(zcsr_image_set_fit_mode(ui, img, ZCSR_IMAGE_COVER) == ZCSR_OK);
    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    fit = -1;
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    for (i = 0u; i < count; ++i) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        if (cmd.source_node == img && cmd.type == ZCSR_DRAW_IMAGE) fit = cmd.image_fit;
    }
    assert(fit == ZCSR_IMAGE_COVER);
    zcsr_ui_destroy(ui);
}

static void test_text_input_negative(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId ti = ZCSR_NODE_INVALID;
    char long_text[40];

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_TEXT_INPUT, ZCSR_NODE_INVALID, &ti) == ZCSR_OK);

    /* Placeholder has no draw path yet. */
    assert(zcsr_text_input_set_placeholder(ui, ti, "hint", 4u) == ZCSR_ERR_UNSUPPORTED);

    /* A small payload limit: an over-long set_text is refused and changes
     * nothing, like the other honest widget paths. */
    assert(zcsr_text_input_set_max_bytes(ui, ti, 8u) == ZCSR_OK);
    memset(long_text, 'x', sizeof long_text);
    long_text[sizeof long_text - 1u] = '\0';
    assert(zcsr_text_input_set_text(ui, ti, long_text, 16u) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(zcsr_text_input_set_text(ui, ti, NULL, 3u) == ZCSR_ERR_INVALID_ARGUMENT);
    zcsr_ui_destroy(ui);
}

static void test_dropdown_selected_oob(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId dd = ZCSR_NODE_INVALID;
    int32_t sel = -99;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_DROPDOWN, ZCSR_NODE_INVALID, &dd) == ZCSR_OK);
    assert(zcsr_dropdown_add_item(ui, dd, "A", 1u) == ZCSR_OK);
    assert(zcsr_dropdown_set_selected(ui, dd, -1) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_dropdown_set_selected(ui, dd, 1) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_dropdown_get_selected(ui, dd, &sel) == ZCSR_OK);
    /* add_item auto-selects the first option; rejected set_selected calls
     * (-1 and out-of-range 1) must leave that selection unchanged. */
    assert(sel == 0);
    zcsr_ui_destroy(ui);
}

static void test_scroll_payload_wiring(void)
{
    ZCSR_UIConfig cfg = make_config(4u, 8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId sv = ZCSR_NODE_INVALID;
    ZCSR_Rect r = { 0.0f, 0.0f, 100.0f, 100.0f };
    ZCSR_Input in;
    ZCSR_UIEvent ev;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(ui != NULL);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SCROLL_VIEW, ZCSR_NODE_INVALID, &sv) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, sv, &r) == ZCSR_OK);
    assert(zcsr_scroll_view_set_content_size(ui, sv, 500.0f, 500.0f) == ZCSR_OK);

    memset(&in, 0, sizeof in);
    in.type = ZCSR_INPUT_POINTER_WHEEL;
    in.pointer_position = (ZCSR_Vec2){ 50.0f, 50.0f };
    in.wheel_x = 1.0f;
    in.wheel_y = 2.0f;
    assert(zcsr_ui_process_input(ui, &in) == ZCSR_OK);

    assert(zcsr_ui_poll_event(ui, &ev) == ZCSR_OK);
    assert(ev.type == ZCSR_EVENT_SCROLL_CHANGED);
    assert(ev.payload.data.scroll.content_width == 500.0f);
    assert(ev.payload.data.scroll.content_height == 500.0f);
    assert(ev.payload.data.scroll.offset_x > 0.0f);
    assert(ev.payload.data.scroll.offset_y > 0.0f);
    zcsr_ui_destroy(ui);
}

int main(void)
{
    test_instance_pool();
    test_capacity_rejection();
    test_node_capacity();
    test_embedded_text_limit();
    test_parent_offset_world_rect();
    test_draw_order_and_world_rect();
    test_z_order_hit_matches_draw();
    test_event_pool_full();
    test_draw_pool_full();
    test_toggle_set_text();
    test_slider_validation();
    test_dropdown_validation();
    test_text_input_get_text_overflow();
    test_unsupported_stubs();
    test_payload_wiring();
    test_nested_popup_hit();
    test_image_fit_command();
    test_text_input_negative();
    test_dropdown_selected_oob();
    test_scroll_payload_wiring();
    return 0;
}
