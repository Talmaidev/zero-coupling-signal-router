/* modules/camera_2d/camera_2d.c — CAM_2D 2D orthographic similarity camera.
 *
 * Own complete computation process: parameters -> 2D similarity View ->
 * forward -> unique ground inverse -> domain / failure conditions. This file
 * does not include the 2.5D camera header and does not reuse a shared formula;
 * the 2D similarity is its own type boundary. Zero heap, pure float math,
 * no GL / platform calls.
 *
 * CAM_2D 2D 正交相似相机。
 * 拥有完整计算过程：参数 -> 2D 相似 View -> forward -> 唯一地面逆变换 -> 定义域/失败条件。
 * 此文件不包含 2.5D 相机头，也不复用共享公式；2D 相似是自身类型边界。零堆、纯浮点数学、
 * 无 GL/平台调用。
 */
#include "zcsr/camera_2d.h"
#include "zcsr/generated/camera_2d_forward.h"

#include <stddef.h> /* NULL */
#include <math.h>   /* isfinite */

/* Fail-closed camera state check: finite centre, finite positive PPU, and a
 * positive viewport. */
static bool zcsr_cam2d_valid(const zcsr_camera_2d* c)
{
    if (c == NULL) return false;
    if (!isfinite(c->center_x) || !isfinite(c->center_y)) return false;
    if (!isfinite(c->px_per_unit) || c->px_per_unit <= 0.0f) return false;
    if (c->view_w <= 0 || c->view_h <= 0) return false;
    return true;
}

bool zcsr_camera_2d_init(zcsr_camera_2d* c, int view_w, int view_h,
                         float center_x, float center_y, float px_per_unit)
{
    if (c == NULL) return false;
    if (!isfinite(center_x) || !isfinite(center_y)) return false;
    if (!isfinite(px_per_unit) || px_per_unit <= 0.0f) return false;
    if (view_w <= 0 || view_h <= 0) return false;

    c->center_x = center_x;
    c->center_y = center_y;
    c->px_per_unit = px_per_unit;
    c->view_w = view_w;
    c->view_h = view_h;
    return true;
}

bool zcsr_camera_2d_set_viewport(zcsr_camera_2d* c, int w, int h)
{
    if (c == NULL) return false;
    if (w <= 0 || h <= 0) return false;
    c->view_w = w;
    c->view_h = h;
    return true;
}

bool zcsr_camera_2d_set_zoom(zcsr_camera_2d* c, float px_per_unit)
{
    if (c == NULL) return false;
    if (!isfinite(px_per_unit) || px_per_unit <= 0.0f) return false;
    c->px_per_unit = px_per_unit;
    return true;
}

bool zcsr_camera_2d_move_to(zcsr_camera_2d* c, float wx, float wy)
{
    if (c == NULL) return false;
    if (!isfinite(wx) || !isfinite(wy)) return false;
    c->center_x = wx;
    c->center_y = wy;
    return true;
}

bool zcsr_camera_2d_view_make(const zcsr_camera_2d* c,
                              zcsr_camera_2d_view* out_view)
{
    if (!zcsr_cam2d_valid(c) || out_view == NULL) return false;

    out_view->center_x = c->center_x;
    out_view->center_y = c->center_y;
    out_view->px_per_unit = c->px_per_unit;
    out_view->half_width_px = (float)c->view_w * 0.5f;
    out_view->half_height_px = (float)c->view_h * 0.5f;
    return true;
}

bool zcsr_camera_2d_world_to_px(const zcsr_camera_2d* c,
                                float wx, float wy,
                                float* out_px, float* out_py)
{
    float sx, sy;
    if (!zcsr_cam2d_valid(c)) return false;
    if (!isfinite(wx) || !isfinite(wy)) return false;

    /* §5.1 forward: the single CPU arithmetic source generated from
     * projection/camera_2d.proj.json. */
    zcsr_generated_camera_2d_forward(c, wx, wy, &sx, &sy);
    if (!isfinite(sx) || !isfinite(sy)) return false;

    if (out_px != NULL) *out_px = sx;
    if (out_py != NULL) *out_py = sy;
    return true;
}

bool zcsr_camera_2d_px_to_world(const zcsr_camera_2d* c,
                                float px, float py,
                                float* out_wx, float* out_wy)
{
    float wx, wy;
    if (!zcsr_cam2d_valid(c)) return false;
    if (!isfinite(px) || !isfinite(py)) return false;

    /* x = c_x + (sx - W/2)/p, y = c_y + (sy - H/2)/p (§5.1 inverse). */
    wx = c->center_x + (px - (float)c->view_w * 0.5f) / c->px_per_unit;
    wy = c->center_y + (py - (float)c->view_h * 0.5f) / c->px_per_unit;
    if (!isfinite(wx) || !isfinite(wy)) return false;

    if (out_wx != NULL) *out_wx = wx;
    if (out_wy != NULL) *out_wy = wy;
    return true;
}

float zcsr_camera_2d_world_to_px_size(const zcsr_camera_2d* c,
                                      float world_size)
{
    float px;
    if (!zcsr_cam2d_valid(c)) return 0.0f;
    if (!isfinite(world_size) || world_size < 0.0f) return 0.0f;
    px = world_size * c->px_per_unit;
    return isfinite(px) ? px : 0.0f;
}
