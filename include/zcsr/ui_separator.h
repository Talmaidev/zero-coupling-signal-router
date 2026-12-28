#ifndef ZCSR_UI_SEPARATOR_H
#define ZCSR_UI_SEPARATOR_H
/* Neutral separator primitive: a geometric line derived from the node rect.
 * The color routes to the node border color; orientation and thickness are
 * derived at draw time and have no setter storage. */
#include "zcsr/ui_types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ZCSR_UI ZCSR_UI;
ZCSR_Result zcsr_separator_set_color(ZCSR_UI*, ZCSR_NodeId, ZCSR_Color);
#ifdef __cplusplus
}
#endif
#endif
