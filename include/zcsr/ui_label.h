#ifndef ZCSR_UI_LABEL_H
#define ZCSR_UI_LABEL_H
/* Neutral label primitive: stores the UTF-8 text and text color that the
 * neutral draw list turns into a TEXT command. No interaction behavior. */
#include "zcsr/ui_types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ZCSR_UI ZCSR_UI;
ZCSR_Result zcsr_label_set_text(ZCSR_UI*, ZCSR_NodeId, const char*, uint32_t);
ZCSR_Result zcsr_label_set_color(ZCSR_UI*, ZCSR_NodeId, ZCSR_Color);
#ifdef __cplusplus
}
#endif
#endif
