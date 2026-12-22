#ifndef ZCSR_UI_INTERNAL_H
#define ZCSR_UI_INTERNAL_H

#include "zcsr/ui.h"
#include "zcsr/ui_event.h"
#include "zcsr/ui_input.h"
#include "zcsr/ui_draw_v2.h"
#include "zcsr/ui_button.h"
#include <string.h>

/* Fixed pool ceilings. These are compile-time constants, not growable limits:
 * create rejects a config that exceeds one, and overflowing events/commands are
 * dropped and counted (dropped_events / dropped_draw) instead of silently kept. */
#define ZCSR_UI_MAX_INSTANCE_COUNT 4
#define ZCSR_UI_MAX_NODE_COUNT 256
#define ZCSR_UI_MAX_EVENT_COUNT 128
#define ZCSR_UI_MAX_DRAW_COMMAND_COUNT 1024
#define ZCSR_UI_TEXT_CAPACITY 256

/* Internal node representation. */
typedef struct ZCSR_UI_Node {
    ZCSR_NodeId       id;
    ZCSR_ComponentId  component;
    uint32_t          flags;
    ZCSR_Rect         local_rect;
    int32_t           z_order;
    ZCSR_NodeId       parent;
    ZCSR_NodeId       first_child;
    ZCSR_NodeId       next_sibling;

    /* Per-component state storage (type-specific). */
    bool              bool_val;
    float             float_val;
    float             float_min, float_max, float_step;
    int32_t           int_val;
    float             scroll_x, scroll_y;
    float             content_w, content_h;
    char              text_buf[ZCSR_UI_TEXT_CAPACITY];
    uint32_t          text_cap;
    uint32_t          caret_byte;
    uint32_t          text_anchor;   /* selection anchor; == caret_byte when collapsed */
    bool              read_only;     /* text input refuses user edits */

    /* Image component state. resource_key belongs to the host texture table
     * (the engine does not interpret image content): 0 = unset (the draw list
     * renders a missing-image style, without pretending an image exists).
     * Image component state. resource_key 属于宿主的纹理表（引擎不认识图片内容）：
     * 0 = 未设置（draw list 会画"缺图"样式，不再假装有图）。 */
    uint32_t          resource_key;
    float             uv_x, uv_y, uv_w, uv_h;   /* normalized 0..1; when unset, treat as whole image / 归一化 0..1；未设置时按整图处理 */
    int32_t           fit_mode;                 /* 0=stretch 1=contain 2=cover */

    /* Style: editor-adjustable colors. */
    ZCSR_Color        bg_color;
    ZCSR_Color        text_color;
    ZCSR_Color        border_color;
    bool              bg_override;      /* true = use bg_color, false = default */
    bool              text_override;
    bool              border_override;

    /* Interaction state. */
    bool              hovered;
    bool              pressed;
    bool              focused;
    bool              enabled;
    bool              visible;
    bool              popup_open;

    /* Dropdown option storage (bounded, no heap). */
#define ZCSR_DROPDOWN_MAX_ITEMS 16
#define ZCSR_DROPDOWN_MAX_TEXT  32
    char              items[ZCSR_DROPDOWN_MAX_ITEMS][ZCSR_DROPDOWN_MAX_TEXT];
    uint32_t          item_count;
    float             popup_max_h;
} ZCSR_UI_Node;

struct ZCSR_UI {
    ZCSR_UI_Node nodes[ZCSR_UI_MAX_NODE_COUNT];
    uint32_t      node_count;
    uint32_t      node_capacity;
    ZCSR_NodeId   next_id;

    ZCSR_UIEvent events[ZCSR_UI_MAX_EVENT_COUNT];
    uint32_t      event_cap;
    uint32_t      event_head;
    uint32_t      event_count;
    uint64_t      event_sequence;
    uint32_t      dropped_events;

    ZCSR_DrawCommand draw_cmds[ZCSR_UI_MAX_DRAW_COMMAND_COUNT];
    uint32_t          draw_cap;
    uint32_t          draw_count;
    uint32_t          dropped_draw;

    float viewport_w, viewport_h;
    ZCSR_NodeId focus_id;
    ZCSR_NodeId pressed_id;
    ZCSR_NodeId scroll_capture_id;
    float       scroll_capture_start_y;
    float       scroll_capture_start_offset;
    uint32_t    captured_pointer;
    bool        in_use;
};

ZCSR_UI_Node* ui_find_node(ZCSR_UI* ui, ZCSR_NodeId id);
const ZCSR_UI_Node* ui_find_node_c(const ZCSR_UI* ui, ZCSR_NodeId id);
/* Component-agnostic text writer: validates NULL / capacity and copies into the
 * node's fixed buffer. Callers that require a specific widget type perform
 * their own component check before calling this. */
ZCSR_Result ui_node_write_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n);
/* Emit an event. `payload` may be NULL (zero payload). Returns ZCSR_OK on
 * success; when the fixed queue is full the event is dropped and counted in
 * dropped_events, and ZCSR_ERR_QUEUE_FULL is returned. */
ZCSR_Result ui_emit_event(ZCSR_UI* ui, ZCSR_EventTypeEnum type, ZCSR_NodeId src,
                          ZCSR_ComponentId comp, const ZCSR_EventPayload* payload);

#endif
