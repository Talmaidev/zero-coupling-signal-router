#ifndef ZCSR_UI_DRAW_V2_H
#define ZCSR_UI_DRAW_V2_H
/* ZCSR UI neutral base — abstract geometry draw command list.
 * No GPU handles, no GL/VK/DX calls in this layer. A host backend consumes
 * the command list and turns it into real rendering. The commands carry
 * neutral geometry only; widget interaction visuals are owned by the UIM
 * Runtime. */
#include "zcsr/ui_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ZCSR_DrawCommandType {
    ZCSR_DRAW_RECT,
    ZCSR_DRAW_BORDER,
    ZCSR_DRAW_TEXT,
    ZCSR_DRAW_IMAGE,
    ZCSR_DRAW_CLIP_PUSH,
    ZCSR_DRAW_CLIP_POP,
    /* Reserved: no runtime command pushes a LINE today. The GL backend keeps a
     * branch for it; do not emit this type from the runtime yet. */
    ZCSR_DRAW_LINE
} ZCSR_DrawCommandType;

typedef struct ZCSR_DrawCommand {
    ZCSR_DrawCommandType type;
    ZCSR_NodeId          source_node;
    ZCSR_Rect            rect;
    ZCSR_Color           color;
    float                thickness;
    uint32_t             resource_key;
    const char*          text_utf8;
    uint32_t             text_bytes;
    ZCSR_Rect            uv_rect;
    int32_t              layer;
    /* ZCSR_ImageFit (ui_types.h) carried by IMAGE commands; 0 = stretch. The v2
     * backend honors contain/cover using the source pixel size supplied in the
     * zcsr_ui_gl_resource binding; when that size is unknown (0) it falls back
     * to stretch rather than guessing an aspect ratio. */
    int32_t              image_fit;
} ZCSR_DrawCommand;

typedef struct ZCSR_UI ZCSR_UI;

ZCSR_Result zcsr_ui_build_draw_list(ZCSR_UI* ui);
ZCSR_Result zcsr_ui_get_draw_command_count(const ZCSR_UI* ui, uint32_t* out_count);
ZCSR_Result zcsr_ui_get_draw_command(const ZCSR_UI* ui, uint32_t index, ZCSR_DrawCommand* out);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_UI_DRAW_V2_H */
