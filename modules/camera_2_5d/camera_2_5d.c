/* modules/camera_2_5d/camera_2_5d.c — CAM_2_5D affine height-shear camera.
 *
 * Own complete computation process: parameters -> shear View -> forward ->
 * known-height / ground inverse -> domain / failure conditions. This file
 * does not include the 2D camera header and does not reuse a shared formula;
 * the height-shear is its own type boundary. Zero heap, pure float math,
 * no GL / platform calls.
 *
 * CAM_2_5D 仿射高度剪切相机。
 * 拥有完整计算过程：参数 -> 剪切 View -> forward -> 已知高度/地面逆变换 -> 定义域/失败条件。
 * 此文件不包含 2D 相机头，也不复用共享公式；高度剪切是自身类型边界。零堆、纯浮点数学、
 * 无 GL/平台调用。
 */
#include "zcsr/camera_2_5d.h"
#include "zcsr/generated/camera_2_5d_forward.h"

#include <stddef.h> /* NULL */
#include <math.h>   /* isfinite, cosf, sinf, atan2f */

static const float ZCSR_2_5D_PI = 3.14159265358979323846f;

/* Fail-closed camera state check: finite centre, finite positive PPU,
 * positive viewport, and a finite non-negative shear k. */
static bool zcsr_cam25_valid(const zcsr_camera_2_5d* c)
{
    if (c == NULL) return false;
    if (!isfinite(c->center_x) || !isfinite(c->center_y)) return false;
    if (!isfinite(c->px_per_unit) || c->px_per_unit <= 0.0f) return false;
    if (!isfinite(c->height_shear) || c->height_shear < 0.0f) return false;
    if (c->view_w <= 0 || c->view_h <= 0) return false;
    return true;
}

bool zcsr_camera_2_5d_init(zcsr_camera_2_5d* c, int view_w, int view_h,
                           float center_x, float center_y,
                           float px_per_unit, float height_shear)
{
    if (c == NULL) return false;
    if (!isfinite(center_x) || !isfinite(center_y)) return false;
    if (!isfinite(px_per_unit) || px_per_unit <= 0.0f) return false;
    if (!isfinite(height_shear) || height_shear < 0.0f) return false;
    if (view_w <= 0 || view_h <= 0) return false;

    c->center_x = center_x;
    c->center_y = center_y;
    c->px_per_unit = px_per_unit;
    c->height_shear = height_shear;
    c->view_w = view_w;
    c->view_h = view_h;
    return true;
}

bool zcsr_camera_2_5d_set_viewport(zcsr_camera_2_5d* c, int w, int h)
{
    if (c == NULL) return false;
    if (w <= 0 || h <= 0) return false;
    c->view_w = w;
    c->view_h = h;
    return true;
}

bool zcsr_camera_2_5d_move_to(zcsr_camera_2_5d* c, float wx, float wy)
{
    if (c == NULL) return false;
    if (!isfinite(wx) || !isfinite(wy)) return false;
    c->center_x = wx;
    c->center_y = wy;
    return true;
}

/* Single-source pitch -> shear conversion. The math domain is theta in
 * (0°, 90°]; a finite pitch outside it, a non-finite pitch, or a non-finite /
 * negative k is rejected. No other module may re-derive cot(theta).
 *
 * out_shear receives k = cot(theta); out_ground_sin receives sin(theta), the
 * ground foreshortening factor an adapter multiplies its orthographic scale by.
 * 90° is pure top-down: k = 0, sin = 1.
 */
static bool pitch_to_shear(float pitch_deg, float* out_shear,
                           float* out_ground_sin)
{
    float rad, sin_v, cos_v, k;
    if (out_shear == NULL) return false;
    if (!isfinite(pitch_deg) || pitch_deg <= 0.0f || pitch_deg > 90.0f) {
        return false;
    }
    if (pitch_deg >= 90.0f) {
        *out_shear = 0.0f;
        if (out_ground_sin != NULL) *out_ground_sin = 1.0f;
        return true;
    }
    rad = pitch_deg * ZCSR_2_5D_PI / 180.0f;
    sin_v = sinf(rad);
    cos_v = cosf(rad);
    /* Near 90° the cosine can round to a tiny negative through triangle
     * rounding; that residue is not a real negative shear. Flatten only a
     * sub-ULP-sized negative back to 0 so k stays non-negative and approaches
     * 0 monotonically toward top-down. */
    if (cos_v < 0.0f && cos_v > -1.0e-6f) cos_v = 0.0f;
    k = cos_v / sin_v;
    if (!isfinite(k) || k < 0.0f) return false;
    *out_shear = k;
    if (out_ground_sin != NULL) *out_ground_sin = sin_v;
    return true;
}

bool zcsr_camera_2_5d_pitch_to_shear(float pitch_deg,
                                     float* out_shear,
                                     float* out_ground_sin)
{
    return pitch_to_shear(pitch_deg, out_shear, out_ground_sin);
}

bool zcsr_camera_2_5d_set_pitch_deg(zcsr_camera_2_5d* c, float pitch_deg)
{
    float shear;
    if (c == NULL) return false;
    /* Non-finite or out-of-domain pitch is rejected without touching the
     * stored state; there is no convenience clamp. */
    if (!pitch_to_shear(pitch_deg, &shear, NULL)) return false;
    c->height_shear = shear;
    return true;
}

float zcsr_camera_2_5d_get_pitch_deg(const zcsr_camera_2_5d* c)
{
    float k;
    if (c == NULL) return 90.0f;
    k = c->height_shear;
    if (!isfinite(k) || k <= 0.0f) return 90.0f;
    return atan2f(1.0f, k) * 180.0f / ZCSR_2_5D_PI;
}

bool zcsr_camera_2_5d_view_make(const zcsr_camera_2_5d* c,
                                zcsr_camera_2_5d_view* out_view)
{
    if (!zcsr_cam25_valid(c) || out_view == NULL) return false;

    out_view->center_x = c->center_x;
    out_view->center_y = c->center_y;
    out_view->px_per_unit = c->px_per_unit;
    out_view->height_shear = c->height_shear;
    out_view->half_width_px = (float)c->view_w * 0.5f;
    out_view->half_height_px = (float)c->view_h * 0.5f;
    return true;
}

bool zcsr_camera_2_5d_world_to_px(const zcsr_camera_2_5d* c,
                                 float wx, float wy, float wz,
                                 float* out_px, float* out_py)
{
    float sx, sy;
    if (!zcsr_cam25_valid(c)) return false;
    if (!isfinite(wx) || !isfinite(wy) || !isfinite(wz)) return false;

    /* §5.2 shear forward: the single CPU arithmetic source generated from
     * projection/camera_2_5d.proj.json. */
    zcsr_generated_camera_2_5d_forward(c, wx, wy, wz, &sx, &sy);
    if (!isfinite(sx) || !isfinite(sy)) return false;

    if (out_px != NULL) *out_px = sx;
    if (out_py != NULL) *out_py = sy;
    return true;
}

bool zcsr_camera_2_5d_px_to_world_at_z(const zcsr_camera_2_5d* c,
                                       float px, float py, float z,
                                       float* out_wx, float* out_wy)
{
    float wx, wy;
    if (!zcsr_cam25_valid(c)) return false;
    if (!isfinite(px) || !isfinite(py) || !isfinite(z)) return false;

    /* x = c_x + (sx - W/2)/p, y = c_y + (sy - H/2)/p + k*z (§5.2 inverse). */
    wx = c->center_x + (px - (float)c->view_w * 0.5f) / c->px_per_unit;
    wy = c->center_y + (py - (float)c->view_h * 0.5f) / c->px_per_unit
         + c->height_shear * z;
    if (!isfinite(wx) || !isfinite(wy)) return false;

    if (out_wx != NULL) *out_wx = wx;
    if (out_wy != NULL) *out_wy = wy;
    return true;
}

bool zcsr_camera_2_5d_px_to_world_ground(const zcsr_camera_2_5d* c,
                                        float px, float py,
                                        float* out_wx, float* out_wy)
{
    float wx, wy;
    if (!zcsr_cam25_valid(c)) return false;
    if (!isfinite(px) || !isfinite(py)) return false;

    /* Ground z = 0: the k*z term vanishes (§5.2 ground inverse). */
    wx = c->center_x + (px - (float)c->view_w * 0.5f) / c->px_per_unit;
    wy = c->center_y + (py - (float)c->view_h * 0.5f) / c->px_per_unit;
    if (!isfinite(wx) || !isfinite(wy)) return false;

    if (out_wx != NULL) *out_wx = wx;
    if (out_wy != NULL) *out_wy = wy;
    return true;
}

float zcsr_camera_2_5d_world_to_px_size(const zcsr_camera_2_5d* c,
                                       float world_size)
{
    float px;
    if (!zcsr_cam25_valid(c)) return 0.0f;
    if (!isfinite(world_size) || world_size < 0.0f) return 0.0f;
    /* Isotropic scalar length in the screen-parallel plane: no shear factor. */
    px = world_size * c->px_per_unit;
    return isfinite(px) ? px : 0.0f;
}

float zcsr_camera_2_5d_sort_key(const zcsr_camera_2_5d* c,
                                float wx, float wy, float wz)
{
    float q;
    (void)wx;
    if (!zcsr_cam25_valid(c)) return 0.0f;
    if (!isfinite(wy) || !isfinite(wz)) return 0.0f;
    q = c->height_shear * (wy - c->center_y) + wz;
    return isfinite(q) ? q : 0.0f;
}
