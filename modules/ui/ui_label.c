/* modules/ui/ui_label.c — Neutral label primitive. */
#include "ui_internal.h"
#include "zcsr/diagnostics.h"

ZCSR_Result zcsr_label_set_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) {
        ZCSR_LOG_ERROR("ui_label", "set_text: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }
    if (nd->component != ZCSR_COMPONENT_LABEL) {
        ZCSR_LOG_ERROR("ui_label", "set_text: node %u is not a label", id);
        return ZCSR_ERR_TYPE_MISMATCH;
    }
    return ui_node_write_text(ui, id, t, n);
}

ZCSR_Result zcsr_label_set_color(ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_Color c)
{
    return zcsr_node_set_color(ui, id, ZCSR_COLOR_TEXT, c);
}
