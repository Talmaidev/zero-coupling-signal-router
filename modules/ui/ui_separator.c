/* modules/ui/ui_separator.c — Separator/Divider component. */
#include "ui_internal.h"
#include "zcsr/diagnostics.h"

/* Orientation is derived from the node rect's aspect ratio at draw time; there
 * is no separate orientation flag to store. The setter is kept for API
 * compatibility but reports unsupported rather than silently succeeding. */
ZCSR_Result zcsr_separator_set_orientation(ZCSR_UI* ui, ZCSR_NodeId id, bool v)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    (void)v;
    ZCSR_LOG_ERROR("ui_separator", "set_orientation: unsupported (rect aspect decides)");
    return ZCSR_ERR_UNSUPPORTED;
}

ZCSR_Result zcsr_separator_set_color(ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_Color c)
{
    return zcsr_node_set_color(ui, id, ZCSR_COLOR_BG, c);
}

/* Thickness is fixed at the draw path; a custom thickness has no storage. */
ZCSR_Result zcsr_separator_set_thickness(ZCSR_UI* ui, ZCSR_NodeId id, float t)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    (void)t;
    ZCSR_LOG_ERROR("ui_separator", "set_thickness: unsupported");
    return ZCSR_ERR_UNSUPPORTED;
}
