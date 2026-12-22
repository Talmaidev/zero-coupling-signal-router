/* light2d_wall.h — zcsr_light2d wall module interface.
 *
 * Reusable minimal wall unit; its parameters may be adjusted freely by an
 * editor:
 *   - position: y coordinate
 *   - height: h
 *   - color: tint
 *
 * light2d_wall.h — zcsr_light2d 墙模块接口
 *
 * 可复用的墙最小单元，参数可由编辑器自由调整：
 *   - 位置：y 坐标
 *   - 高度：h
 *   - 颜色：tint
 */

#ifndef ZCSR_LIGHT2D_WALL_H
#define ZCSR_LIGHT2D_WALL_H

#include "zcsr/gl_render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_light2d_wall zcsr_light2d_wall;

/* Create a wall; returns 0 on success and a negative value on failure.
 * 创建墙，返回 0 成功，负数失败。 */
int zcsr_light2d_wall_create(zcsr_light2d_wall** out_wall);

/* Destroy a wall.
 * 销毁墙。 */
void zcsr_light2d_wall_destroy(zcsr_light2d_wall* wall);

/* Set the wall position and height.
 * 设置墙位置和高度。 */
int zcsr_light2d_wall_set_geometry(zcsr_light2d_wall* wall,
                                    float y, float h,
                                    float min_x, float max_x);

/* Set the wall color.
 * 设置墙颜色。 */
int zcsr_light2d_wall_set_tint(zcsr_light2d_wall* wall,
                                float r, float g, float b, float a);

/* Get the wall parameters.
 * 获取墙参数。 */
int zcsr_light2d_wall_get_geometry(const zcsr_light2d_wall* wall,
                                    float* y, float* h,
                                    float* min_x, float* max_x);

/* Render the wall.
 * 渲染墙。 */
void zcsr_light2d_wall_render(zcsr_light2d_wall* wall, zcsr_gl_renderer* r);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LIGHT2D_WALL_H */
