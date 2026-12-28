/* tests/test_ui_runtime.c — ZCSR UI neutral base contract.
 *
 * Covers the fixed instance pool, node tree, geometry, flags, colors, focus
 * identity and the neutral geometry draw list (Panel / Label / Separator /
 * Image). Interaction (input pumping, event dispatch, widget product state)
 * has moved to the UIM Runtime and is intentionally not exercised here. */
#include "zcsr/ui.h"
#include "zcsr/ui_label.h"
#include "zcsr/ui_separator.h"
#include "zcsr/ui_image.h"
#include "zcsr/ui_draw_v2.h"

#include <assert.h>
#include <string.h>

static ZCSR_UIConfig make_config(uint32_t max_nodes, uint32_t draws)
{
    ZCSR_UIConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_nodes = max_nodes;
    cfg.draw_command_capacity = draws;
    cfg.viewport_width = 800.0f;
    cfg.viewport_height = 600.0f;
    return cfg;
}

static void test_instance_pool(void)
{
    ZCSR_UIConfig cfg = make_config(32u, 64u);
    ZCSR_UI* uis[4] = { NULL, NULL, NULL, NULL };
    ZCSR_UI* extra = NULL;
    size_t i;

    /* The fixed UI instance pool currently has four slots.  Fill all four,
     * then verify the next acquisition fails cleanly. */
    for (i = 0; i < 4u; ++i) {
        assert(zcsr_ui_create(&cfg, &uis[i]) == ZCSR_OK);
    }
    assert(zcsr_ui_create(&cfg, &extra) == ZCSR_ERR_OUT_OF_MEMORY);

    for (i = 0; i < 4u; ++i)
        zcsr_ui_destroy(uis[i]);
}

static void test_config_capacity_rejection(void)
{
    ZCSR_UI* ui = NULL;
    ZCSR_UIConfig cfgZero = make_config(0u, 64u);
    ZCSR_UIConfig cfgNodes = make_config(300u, 64u);   /* above MAX_NODE_COUNT */
    ZCSR_UIConfig cfgDraws = make_config(32u, 2000u);  /* above MAX_DRAW count */

    assert(zcsr_ui_create(&cfgZero, &ui) == ZCSR_ERR_INVALID_ARGUMENT);
    assert(zcsr_ui_create(&cfgNodes, &ui) == ZCSR_ERR_BUFFER_TOO_SMALL);
    assert(zcsr_ui_create(&cfgDraws, &ui) == ZCSR_ERR_BUFFER_TOO_SMALL);
}

static void test_node_capacity(void)
{
    ZCSR_UIConfig cfg = make_config(2u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId a, b, c;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &a) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &b) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &c) == ZCSR_ERR_BUFFER_TOO_SMALL);

    zcsr_ui_destroy(ui);
}

static void test_tree_and_world_rect(void)
{
    ZCSR_UIConfig cfg = make_config(16u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId parent, child, other;
    ZCSR_Rect rect, world;
    ZCSR_NodeId out;
    uint32_t count;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &parent) == ZCSR_OK);
    rect = (ZCSR_Rect){10.0f, 10.0f, 200.0f, 200.0f};
    assert(zcsr_node_set_rect(ui, parent, &rect) == ZCSR_OK);

    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, parent, &child) == ZCSR_OK);
    rect = (ZCSR_Rect){20.0f, 30.0f, 50.0f, 50.0f};
    assert(zcsr_node_set_rect(ui, child, &rect) == ZCSR_OK);

    assert(zcsr_node_get_child_count(ui, parent, &count) == ZCSR_OK);
    assert(count == 1u);
    assert(zcsr_node_get_child_at(ui, parent, 0u, &out) == ZCSR_OK);
    assert(out == child);

    /* World rect accumulates ancestor offsets; width/height stay the node's own. */
    assert(zcsr_node_get_world_rect(ui, child, &world) == ZCSR_OK);
    assert(world.x == 30.0f && world.y == 40.0f);
    assert(world.width == 50.0f && world.height == 50.0f);

    /* Detach the child; it becomes a root node. */
    assert(zcsr_node_set_parent(ui, child, ZCSR_NODE_INVALID) == ZCSR_OK);
    assert(zcsr_node_get_child_count(ui, parent, &count) == ZCSR_OK);
    assert(count == 0u);
    assert(zcsr_node_get_world_rect(ui, child, &world) == ZCSR_OK);
    assert(world.x == 20.0f && world.y == 30.0f);

    /* Cycle guard: a node cannot adopt one of its own descendants. */
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, child, &other) == ZCSR_OK);
    assert(zcsr_node_set_parent(ui, child, other) == ZCSR_ERR_INVALID_ARGUMENT);

    zcsr_ui_destroy(ui);
}

static void test_flags_and_colors(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 8u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId n;
    uint32_t flags;
    ZCSR_Color in, out;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &n) == ZCSR_OK);

    assert(zcsr_node_set_flags(ui, n, ZCSR_NODE_VISIBLE | ZCSR_NODE_ENABLED) == ZCSR_OK);
    assert(zcsr_node_get_flags(ui, n, &flags) == ZCSR_OK);
    assert(flags == (ZCSR_NODE_VISIBLE | ZCSR_NODE_ENABLED));

    in = (ZCSR_Color){0.1f, 0.2f, 0.3f, 1.0f};
    assert(zcsr_node_set_color(ui, n, ZCSR_COLOR_BG, in) == ZCSR_OK);
    assert(zcsr_node_get_color(ui, n, ZCSR_COLOR_BG, &out) == ZCSR_OK);
    assert(out.r == in.r && out.g == in.g && out.b == in.b && out.a == in.a);

    in = (ZCSR_Color){0.9f, 0.8f, 0.7f, 1.0f};
    assert(zcsr_node_set_color(ui, n, ZCSR_COLOR_TEXT, in) == ZCSR_OK);
    assert(zcsr_node_get_color(ui, n, ZCSR_COLOR_TEXT, &out) == ZCSR_OK);
    assert(out.r == in.r && out.g == in.g && out.b == in.b);

    in = (ZCSR_Color){0.4f, 0.4f, 0.4f, 1.0f};
    assert(zcsr_node_set_color(ui, n, ZCSR_COLOR_BORDER, in) == ZCSR_OK);
    assert(zcsr_node_get_color(ui, n, ZCSR_COLOR_BORDER, &out) == ZCSR_OK);
    assert(out.r == in.r && out.g == in.g && out.b == in.b);

    zcsr_ui_destroy(ui);
}

static void test_focus(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 8u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId a, b, out;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &a) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &b) == ZCSR_OK);

    assert(zcsr_ui_get_focus(ui, &out) == ZCSR_OK);
    assert(out == ZCSR_NODE_INVALID);

    assert(zcsr_ui_set_focus(ui, a) == ZCSR_OK);
    assert(zcsr_ui_get_focus(ui, &out) == ZCSR_OK);
    assert(out == a);

    assert(zcsr_ui_set_focus(ui, b) == ZCSR_OK);
    assert(zcsr_ui_get_focus(ui, &out) == ZCSR_OK);
    assert(out == b);

    assert(zcsr_ui_set_focus(ui, 9999u) == ZCSR_ERR_NOT_FOUND);
    assert(zcsr_ui_set_focus(ui, ZCSR_NODE_INVALID) == ZCSR_OK);
    assert(zcsr_ui_get_focus(ui, &out) == ZCSR_OK);
    assert(out == ZCSR_NODE_INVALID);

    zcsr_ui_destroy(ui);
}

static void test_draw_panel(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId panel;
    ZCSR_Rect rect;
    uint32_t count, i;
    ZCSR_DrawCommand cmd;
    bool has_rect = false, has_border = false;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &panel) == ZCSR_OK);
    rect = (ZCSR_Rect){10.0f, 20.0f, 100.0f, 40.0f};
    assert(zcsr_node_set_rect(ui, panel, &rect) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 2u);

    for (i = 0; i < count; ++i) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        assert(cmd.source_node == panel);
        if (cmd.type == ZCSR_DRAW_RECT) has_rect = true;
        if (cmd.type == ZCSR_DRAW_BORDER) has_border = true;
    }
    assert(has_rect && has_border);

    zcsr_ui_destroy(ui);
}

static void test_draw_label(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId label;
    ZCSR_Rect rect;
    ZCSR_Color c;
    uint32_t count;
    ZCSR_DrawCommand cmd;
    bool has_text = false;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, ZCSR_NODE_INVALID, &label) == ZCSR_OK);
    rect = (ZCSR_Rect){0.0f, 0.0f, 120.0f, 24.0f};
    assert(zcsr_node_set_rect(ui, label, &rect) == ZCSR_OK);

    assert(zcsr_label_set_text(ui, label, "hi", 2u) == ZCSR_OK);
    c = (ZCSR_Color){0.1f, 0.2f, 0.3f, 1.0f};
    assert(zcsr_label_set_color(ui, label, c) == ZCSR_OK);

    /* Empty text is rejected honestly. */
    assert(zcsr_label_set_text(ui, label, NULL, 3u) == ZCSR_ERR_INVALID_ARGUMENT);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 1u);
    assert(zcsr_ui_get_draw_command(ui, 0u, &cmd) == ZCSR_OK);
    has_text = (cmd.type == ZCSR_DRAW_TEXT && cmd.text_bytes == 2u && cmd.source_node == label);
    assert(has_text);

    zcsr_ui_destroy(ui);
}

static void test_draw_separator(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId sep;
    ZCSR_Rect rect;
    uint32_t count, i;
    ZCSR_DrawCommand cmd;
    bool has_line = false;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_SEPARATOR, ZCSR_NODE_INVALID, &sep) == ZCSR_OK);
    rect = (ZCSR_Rect){10.0f, 10.0f, 200.0f, 2.0f};
    assert(zcsr_node_set_rect(ui, sep, &rect) == ZCSR_OK);
    assert(zcsr_separator_set_color(ui, sep, (ZCSR_Color){0.5f, 0.5f, 0.5f, 1.0f}) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 1u);
    for (i = 0; i < count; ++i) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        has_line = (cmd.type == ZCSR_DRAW_RECT && cmd.source_node == sep);
    }
    assert(has_line);

    zcsr_ui_destroy(ui);
}

static void test_draw_image(void)
{
    ZCSR_UIConfig cfg = make_config(8u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId img;
    ZCSR_Rect rect, uv;
    uint32_t count, i;
    ZCSR_DrawCommand cmd;
    bool has_image = false;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_IMAGE, ZCSR_NODE_INVALID, &img) == ZCSR_OK);
    rect = (ZCSR_Rect){0.0f, 0.0f, 64.0f, 64.0f};
    assert(zcsr_node_set_rect(ui, img, &rect) == ZCSR_OK);

    /* Unset resource: missing-image placeholder (rect + border), no IMAGE. */
    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 2u);

    uv = (ZCSR_Rect){0.1f, 0.2f, 0.5f, 0.5f};
    assert(zcsr_image_set_resource(ui, img, 7u) == ZCSR_OK);
    assert(zcsr_image_set_uv(ui, img, &uv) == ZCSR_OK);
    assert(zcsr_image_set_tint(ui, img, (ZCSR_Color){1.0f, 1.0f, 1.0f, 1.0f}) == ZCSR_OK);
    assert(zcsr_image_set_fit_mode(ui, img, ZCSR_IMAGE_COVER) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 1u);
    assert(zcsr_ui_get_draw_command(ui, 0u, &cmd) == ZCSR_OK);
    for (i = 0; i < count; ++i) {
        assert(zcsr_ui_get_draw_command(ui, i, &cmd) == ZCSR_OK);
        if (cmd.type == ZCSR_DRAW_IMAGE && cmd.resource_key == 7u &&
            cmd.image_fit == ZCSR_IMAGE_COVER) {
            has_image = true;
        }
    }
    assert(has_image);

    zcsr_ui_destroy(ui);
}

static void test_retired_widgets_emit_no_commands(void)
{
    ZCSR_UIConfig cfg = make_config(16u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId id;
    ZCSR_Rect rect;
    uint32_t count;
    const ZCSR_ComponentId retired[] = {
        ZCSR_COMPONENT_BUTTON, ZCSR_COMPONENT_TOGGLE, ZCSR_COMPONENT_SLIDER,
        ZCSR_COMPONENT_DROPDOWN, ZCSR_COMPONENT_TEXT_INPUT, ZCSR_COMPONENT_SCROLL_VIEW
    };
    size_t i;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    rect = (ZCSR_Rect){0.0f, 0.0f, 100.0f, 32.0f};
    for (i = 0; i < sizeof(retired) / sizeof(retired[0]); ++i) {
        assert(zcsr_node_create(ui, retired[i], ZCSR_NODE_INVALID, &id) == ZCSR_OK);
        assert(zcsr_node_set_rect(ui, id, &rect) == ZCSR_OK);
    }

    /* Retired widget identities remain creatable, but the neutral base emits
     * no widget interaction visuals for them. */
    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_draw_command_count(ui, &count) == ZCSR_OK);
    assert(count == 0u);

    zcsr_ui_destroy(ui);
}

static void test_draw_pool_full(void)
{
    ZCSR_UIConfig cfg = make_config(16u, 1u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId a, b;
    ZCSR_Rect rect;
    uint32_t dropped;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    rect = (ZCSR_Rect){0.0f, 0.0f, 100.0f, 32.0f};
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &a) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, a, &rect) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &b) == ZCSR_OK);
    assert(zcsr_node_set_rect(ui, b, &rect) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_ui_get_dropped_draw(ui, &dropped) == ZCSR_OK);
    assert(dropped > 0u);

    zcsr_ui_destroy(ui);
}

static void test_destroy_subtree(void)
{
    ZCSR_UIConfig cfg = make_config(16u, 16u);
    ZCSR_UI* ui = NULL;
    ZCSR_NodeId parent, c1, c2;
    uint32_t count;

    assert(zcsr_ui_create(&cfg, &ui) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_PANEL, ZCSR_NODE_INVALID, &parent) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, parent, &c1) == ZCSR_OK);
    assert(zcsr_node_create(ui, ZCSR_COMPONENT_LABEL, parent, &c2) == ZCSR_OK);

    assert(zcsr_ui_build_draw_list(ui) == ZCSR_OK);
    assert(zcsr_node_destroy(ui, parent) == ZCSR_OK);
    assert(zcsr_node_get_child_count(ui, parent, &count) == ZCSR_ERR_NOT_FOUND);

    zcsr_ui_destroy(ui);
}

int main(void)
{
    test_instance_pool();
    test_config_capacity_rejection();
    test_node_capacity();
    test_tree_and_world_rect();
    test_flags_and_colors();
    test_focus();
    test_draw_panel();
    test_draw_label();
    test_draw_separator();
    test_draw_image();
    test_retired_widgets_emit_no_commands();
    test_draw_pool_full();
    test_destroy_subtree();
    return 0;
}
