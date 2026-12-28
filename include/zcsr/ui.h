#ifndef ZCSR_UI_H
#define ZCSR_UI_H
/* ZCSR UI neutral base — top-level instance and node-tree API.
 *
 * This engine base owns only the neutral node tree, geometry, colors, focus id
 * and the geometry draw list. Interaction (hover / pressed / popup, input
 * pumping, pointer capture, event dispatch, widget value editing) has been
 * handed over to the UIM Runtime; the engine exposes no interaction state
 * machine and no input/event queue.
 *
 * Zero-heap: instances come from a fixed module pool, and node/draw storage
 * is fixed inside each instance. Capacity above the fixed limits is rejected
 * at create time.
 *
 * Capacity contract: node/draw counts are bounded by the fixed compile-time
 * macros ZCSR_UI_MAX_NODE_COUNT / ZCSR_UI_MAX_DRAW_COMMAND_COUNT
 * (modules/ui/ui_internal.h). A config value above those limits is rejected
 * with ZCSR_ERR_BUFFER_TOO_SMALL; a zero draw capacity falls back to one slot.
 * The runtime does not resize pools on demand.
 *
 * Component state: built-in neutral geometry lives in fixed inline node
 * storage; the base allocates no per-node heap and exposes no callback or
 * registration API. A caller keeps its own product state in caller-provided
 * storage and binds it through the opaque ZCSR_NodeId handle; the handle
 * never exposes the internal node layout. */
#include "zcsr/ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ZCSR_UI ZCSR_UI;

typedef struct ZCSR_UIConfig {
    uint32_t max_nodes;
    uint32_t draw_command_capacity;
    float viewport_width;
    float viewport_height;
} ZCSR_UIConfig;

/* ---- Lifecycle ---- */
ZCSR_Result zcsr_ui_create(const ZCSR_UIConfig* config, ZCSR_UI** out_ui);
void        zcsr_ui_destroy(ZCSR_UI* ui);
ZCSR_Result zcsr_ui_set_viewport(ZCSR_UI* ui, float width, float height);

/* ---- Node tree ---- */
ZCSR_Result zcsr_node_create(ZCSR_UI* ui, ZCSR_ComponentId component_id,
                             ZCSR_NodeId parent_id, ZCSR_NodeId* out_node_id);
ZCSR_Result zcsr_node_destroy(ZCSR_UI* ui, ZCSR_NodeId node_id);

ZCSR_Result zcsr_node_set_rect(ZCSR_UI* ui, ZCSR_NodeId node_id, const ZCSR_Rect* local_rect);
ZCSR_Result zcsr_node_get_rect(const ZCSR_UI* ui, ZCSR_NodeId node_id, ZCSR_Rect* out_local_rect);
ZCSR_Result zcsr_node_get_world_rect(const ZCSR_UI* ui, ZCSR_NodeId node_id, ZCSR_Rect* out_world_rect);
ZCSR_Result zcsr_node_set_flags(ZCSR_UI* ui, ZCSR_NodeId node_id, uint32_t flags);
ZCSR_Result zcsr_node_get_flags(const ZCSR_UI* ui, ZCSR_NodeId node_id, uint32_t* out_flags);
ZCSR_Result zcsr_node_set_z_order(ZCSR_UI* ui, ZCSR_NodeId node_id, int32_t z_order);
ZCSR_Result zcsr_node_set_parent(ZCSR_UI* ui, ZCSR_NodeId node_id, ZCSR_NodeId new_parent_id);

ZCSR_Result zcsr_node_get_component_id(const ZCSR_UI* ui, ZCSR_NodeId node_id, ZCSR_ComponentId* out);
ZCSR_Result zcsr_node_get_parent(const ZCSR_UI* ui, ZCSR_NodeId node_id, ZCSR_NodeId* out);
ZCSR_Result zcsr_node_get_child_count(const ZCSR_UI* ui, ZCSR_NodeId node_id, uint32_t* out);
ZCSR_Result zcsr_node_get_child_at(const ZCSR_UI* ui, ZCSR_NodeId node_id, uint32_t index, ZCSR_NodeId* out);

/* ---- Focus id (neutral; the UIM Runtime owns focus behavior) ---- */
ZCSR_Result zcsr_ui_set_focus(ZCSR_UI* ui, ZCSR_NodeId node_id);
ZCSR_Result zcsr_ui_get_focus(const ZCSR_UI* ui, ZCSR_NodeId* out_node_id);

/* ---- Fixed-pool overflow counter ----
 * The draw list is fixed-size. When it fills, overflowing commands are
 * dropped rather than silently kept; this accessor reports how many were
 * dropped since create (zero after destroy). */
ZCSR_Result zcsr_ui_get_dropped_draw(const ZCSR_UI* ui, uint32_t* out_count);

/* ---- Style colors (editor-adjustable) ---- */
typedef enum ZCSR_ColorRole {
    ZCSR_COLOR_BG = 0,
    ZCSR_COLOR_TEXT,
    ZCSR_COLOR_BORDER
} ZCSR_ColorRole;

ZCSR_Result zcsr_node_set_color(ZCSR_UI* ui, ZCSR_NodeId node_id,
                                ZCSR_ColorRole role, ZCSR_Color color);
ZCSR_Result zcsr_node_get_color(const ZCSR_UI* ui, ZCSR_NodeId node_id,
                                ZCSR_ColorRole role, ZCSR_Color* out_color);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_UI_H */
