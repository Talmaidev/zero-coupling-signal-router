/* modules/ui/ui_separator.c — Neutral separator primitive.
 *
 * The line orientation is derived from the node rect's aspect ratio at draw
 * time; thickness is fixed. The color routes to the node border color. */
#include "ui_internal.h"

ZCSR_Result zcsr_separator_set_color(ZCSR_UI* ui, ZCSR_NodeId id, ZCSR_Color c)
{
    return zcsr_node_set_color(ui, id, ZCSR_COLOR_BORDER, c);
}
