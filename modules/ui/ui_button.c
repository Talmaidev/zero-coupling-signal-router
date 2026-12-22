/* modules/ui/ui_button.c — Button component setters.
 * 按钮组件 setter。 */
#include "ui_internal.h"
#include "zcsr/diagnostics.h"

ZCSR_Result ui_node_write_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) {
        ZCSR_LOG_ERROR("ui_node", "set_text: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }
    if (!t && n > 0u) {
        ZCSR_LOG_ERROR("ui_node", "set_text: NULL text with non-zero length");
        return ZCSR_ERR_INVALID_ARGUMENT;
    }
    if (n >= nd->text_cap) {
        ZCSR_LOG_ERROR("ui_node", "set_text: text too long: %u >= %u", n, nd->text_cap);
        return ZCSR_ERR_BUFFER_TOO_SMALL;
    }

    if (n > 0u && t) memcpy(nd->text_buf, t, n);
    nd->text_buf[n] = '\0';
    return ZCSR_OK;
}

ZCSR_Result zcsr_button_set_text(ZCSR_UI* ui, ZCSR_NodeId id, const char* t, uint32_t n)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) {
        ZCSR_LOG_ERROR("ui_button", "set_text: node not found: %u", id);
        return ZCSR_ERR_NOT_FOUND;
    }
    if (nd->component != ZCSR_COMPONENT_BUTTON) {
        ZCSR_LOG_ERROR("ui_button", "set_text: node %u is not a button", id);
        return ZCSR_ERR_TYPE_MISMATCH;
    }
    return ui_node_write_text(ui, id, t, n);
}

/* Note: the former zcsr_button_set_colors(normal/hover/pressed/disabled) has
 * been deprecated and removed. Four-state coloring is component semantics
 * (state machine + visual theme) and belongs to the UIM component property
 * domain; an engine node has only one bg/text/border group plus override flags
 * and no carrying model. Keeping an empty setter that ignores arguments and
 * returns ZCSR_OK would be a fake API, so it was removed directly.
 *
 * 注：原 zcsr_button_set_colors(normal/hover/pressed/disabled) 已废弃并删除。
 * 四态配色是组件语义（状态机 + 视觉主题），属于 UIM 的组件属性域；
 * 引擎 node 只有单组 bg/text/border + override 标志，无实现载体。
 * 留一个 (void)arg; return ZCSR_OK 的空 setter 就是假 API，所以直接删。 */

ZCSR_Result zcsr_button_set_enabled(ZCSR_UI* ui, ZCSR_NodeId id, bool e)
{
    ZCSR_UI_Node* nd = ui_find_node(ui, id);
    if (!nd) return ZCSR_ERR_NOT_FOUND;
    nd->enabled = e;
    if (e) nd->flags |= ZCSR_NODE_ENABLED; else nd->flags &= ~ZCSR_NODE_ENABLED;
    return ZCSR_OK;
}
