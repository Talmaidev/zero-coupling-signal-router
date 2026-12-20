/* modules/ui/ui_scroll_view.c — ScrollView component. */
#include "ui_internal.h"
#include "zcsr/diagnostics.h"

ZCSR_Result zcsr_scroll_view_set_content_size(ZCSR_UI* ui, ZCSR_NodeId id, float w, float h)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    nd->content_w = w;
    nd->content_h = h;
    return ZCSR_OK;
}

ZCSR_Result zcsr_scroll_view_set_offset(ZCSR_UI* ui, ZCSR_NodeId id, float x, float y)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    nd->scroll_x = x;
    nd->scroll_y = y;
    return ZCSR_OK;
}

ZCSR_Result zcsr_scroll_view_get_offset(const ZCSR_UI* ui, ZCSR_NodeId id, float* x, float* y)
{
    const ZCSR_UI_Node* nd = ui_find_node_c(ui, id);
    if (!nd || !x || !y) return ZCSR_ERR_NOT_FOUND;
    *x = nd->scroll_x;
    *y = nd->scroll_y;
    return ZCSR_OK;
}

/* Axis enablement has no draw/input path yet; report unsupported honestly. */
ZCSR_Result zcsr_scroll_view_set_scroll_axes(ZCSR_UI* ui, ZCSR_NodeId id, bool h, bool v)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    (void)h; (void)v;
    ZCSR_LOG_ERROR("ui_scroll_view", "set_scroll_axes: unsupported");
    return ZCSR_ERR_UNSUPPORTED;
}

/* Scrollbar visibility is derived from content/view size at draw time. */
ZCSR_Result zcsr_scroll_view_set_scrollbar_visibility(ZCSR_UI* ui, ZCSR_NodeId id, bool h, bool v)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    (void)h; (void)v;
    ZCSR_LOG_ERROR("ui_scroll_view", "set_scrollbar_visibility: unsupported");
    return ZCSR_ERR_UNSUPPORTED;
}

/* Scrollbar thickness is fixed at the draw path; no custom thickness storage. */
ZCSR_Result zcsr_scroll_view_set_scrollbar_thickness(ZCSR_UI* ui, ZCSR_NodeId id, float t)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    (void)t;
    ZCSR_LOG_ERROR("ui_scroll_view", "set_scrollbar_thickness: unsupported");
    return ZCSR_ERR_UNSUPPORTED;
}

ZCSR_Result zcsr_scroll_view_set_enabled(ZCSR_UI* ui, ZCSR_NodeId id, bool v)
{
    return zcsr_button_set_enabled(ui, id, v);
}
