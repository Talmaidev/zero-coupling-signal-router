#ifndef ZCSR_UI_INTERNAL_H
#define ZCSR_UI_INTERNAL_H

#include "zcsr/ui.h"
#include "zcsr/ui_draw_v2.h"
#include <string.h>

/* Fixed pool ceilings. These are compile-time constants, not growable limits:
 * create rejects a config that exceeds one, and overflowing draw commands are
 * dropped and counted (dropped_draw) instead of silently kept. */
#define ZCSR_UI_MAX_INSTANCE_COUNT 4
#define ZCSR_UI_MAX_NODE_COUNT 256
#define ZCSR_UI_MAX_DRAW_COMMAND_COUNT 1024
#define ZCSR_UI_TEXT_CAPACITY 256

/* Internal node representation. The neutral base stores only the node tree,
 * geometry, colors, focus identity and the content needed to emit neutral
 * geometry primitives (label text, image binding). There is no hover/pressed/
 * popup state, no widget product state, no input or event storage. */
typedef struct ZCSR_UI_Node {
    ZCSR_NodeId       id;
    ZCSR_ComponentId  component;
    uint32_t          flags;
    ZCSR_Rect         local_rect;
    int32_t           z_order;
    ZCSR_NodeId       parent;
    ZCSR_NodeId       first_child;
    ZCSR_NodeId       next_sibling;

    /* Label text content (neutral TEXT primitive). Fixed inline buffer; the
     * capacity leaves one byte for the NUL terminator. */
    char              text_buf[ZCSR_UI_TEXT_CAPACITY];
    uint32_t          text_bytes;

    /* Image component binding (neutral IMAGE primitive). resource_key belongs to
     * the host texture table (the engine does not interpret image content):
     * 0 = unset (the draw list renders a missing-image style, without pretending
     * an image exists). */
    uint32_t          resource_key;
    float             uv_x, uv_y, uv_w, uv_h;   /* normalized 0..1; when unset, treat as whole image */
    int32_t           fit_mode;                  /* 0=stretch 1=contain 2=cover */

    /* Style: editor-adjustable colors. */
    ZCSR_Color        bg_color;
    ZCSR_Color        text_color;
    ZCSR_Color        border_color;
    bool              bg_override;      /* true = use bg_color, false = default */
    bool              text_override;
    bool              border_override;
} ZCSR_UI_Node;

struct ZCSR_UI {
    ZCSR_UI_Node nodes[ZCSR_UI_MAX_NODE_COUNT];
    uint32_t      node_count;
    uint32_t      node_capacity;
    ZCSR_NodeId   next_id;

    ZCSR_DrawCommand draw_cmds[ZCSR_UI_MAX_DRAW_COMMAND_COUNT];
    uint32_t          draw_cap;
    uint32_t          draw_count;
    uint32_t          dropped_draw;

    float viewport_w, viewport_h;
    ZCSR_NodeId focus_id;
    bool        in_use;
};

ZCSR_UI_Node* ui_find_node(ZCSR_UI* ui, ZCSR_NodeId id);
const ZCSR_UI_Node* ui_find_node_c(const ZCSR_UI* ui, ZCSR_NodeId id);
/* Component-agnostic text writer: validates NULL / capacity and copies into the
 * node's fixed buffer, recording the stored byte count. Callers that require a
 * specific widget type perform their own component check before calling this. */
ZCSR_Result ui_node_write_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n);

#endif
