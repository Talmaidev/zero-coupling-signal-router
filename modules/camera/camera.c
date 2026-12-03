/* modules/camera/camera.c — 2D/2.5D camera, pure float math.
 * Two explicit formula cases: 2D similarity (height_shear = 0) and 2.5D
 * affine height-shear (height_shear != 0). Zero heap, no GL, no platform
 * calls: a plain coordinate-space helper. */
#include "zcsr/camera.h"
#include "zcsr_projection_height_shear.h"

#include <stddef.h> /* NULL */
#include <math.h>

/* Divisions go through a guarded scale so a caller-broken zoom can never
 * produce inf/NaN coordinates. */
static float zcsr_cam_safe_ppu(const zcsr_camera* c)
{
    return (c->px_per_unit > 0.0f) ? c->px_per_unit : 1.0f;
}

void zcsr_camera_init(zcsr_camera* c, int view_w, int view_h,
                      float center_x, float center_y, float px_per_unit,
                      float height_shear)
{
    if (c == NULL) return;
    c->center_x = center_x;
    c->center_y = center_y;
    c->px_per_unit = px_per_unit;
    c->view_w = view_w;
    c->view_h = view_h;
    c->height_shear = height_shear;
}

void zcsr_camera_set_viewport(zcsr_camera* c, int w, int h)
{
    if (c == NULL) return;
    c->view_w = w;
    c->view_h = h;
}

void zcsr_camera_set_zoom(zcsr_camera* c, float px_per_unit)
{
    if (c == NULL) return;
    if (px_per_unit < 8.0f) px_per_unit = 8.0f;
    if (px_per_unit > 1024.0f) px_per_unit = 1024.0f;
    c->px_per_unit = px_per_unit;
}

void zcsr_camera_move_to(zcsr_camera* c, float wx, float wy)
{
    if (c == NULL) return;
    c->center_x = wx;
    c->center_y = wy;
}

void zcsr_camera_world_to_px(const zcsr_camera* c,
                             float wx, float wy, float wz,
                             float* px, float* py)
{
    float sx = 0.0f;
    float sy = 0.0f;
    if (c == NULL) return;
    if (c->height_shear == 0.0f) {
        zcsr_projection_height_shear_forward_2d(
            wx, wy, c->center_x, c->center_y, c->px_per_unit,
            (float)c->view_w, (float)c->view_h, &sx, &sy);
    } else {
        zcsr_projection_height_shear_forward_height_shear(
            wx, wy, wz, c->center_x, c->center_y, c->px_per_unit,
            c->height_shear, (float)c->view_w, (float)c->view_h, &sx, &sy);
    }
    if (px != NULL) *px = sx;
    if (py != NULL) *py = sy;
}

void zcsr_camera_px_to_world(const zcsr_camera* c,
                             float px, float py, float* wx, float* wy)
{
    const float ppu = (c != NULL) ? zcsr_cam_safe_ppu(c) : 1.0f;
    float gx = 0.0f;
    float gy = 0.0f;
    if (c == NULL) return;
    zcsr_projection_height_shear_inverse_ground(
        px, py, c->center_x, c->center_y, ppu,
        (float)c->view_w, (float)c->view_h, &gx, &gy);
    if (wx != NULL) *wx = gx;
    if (wy != NULL) *wy = gy;
}

void zcsr_camera_view_rect(const zcsr_camera* c,
                           float* min_x, float* min_y,
                           float* max_x, float* max_y)
{
    float half_w;
    float half_h;
    if (c == NULL) return;
    half_w = (float)c->view_w * 0.5f / zcsr_cam_safe_ppu(c);
    half_h = (float)c->view_h * 0.5f / zcsr_cam_safe_ppu(c);
    if (min_x != NULL) *min_x = c->center_x - half_w;
    if (min_y != NULL) *min_y = c->center_y - half_h;
    if (max_x != NULL) *max_x = c->center_x + half_w;
    if (max_y != NULL) *max_y = c->center_y + half_h;
}

float zcsr_camera_world_to_px_size(const zcsr_camera* c, float world_size)
{
    if (c == NULL) return world_size;
    return world_size * c->px_per_unit;
}
/* ---- pitch <-> shear -------------------------------------------------------
 * height_shear stays the single authoritative constant; pitch is a friendlier
 * way to tune "how high the camera looks". k = cot(pitch):
 *   pitch 90 -> k 0 (top-down), 63.4 -> k 0.5 (old debug look), 45 -> k 1. */
void zcsr_camera_set_pitch_deg(zcsr_camera* c, float pitch_deg)
{
    float rad;
    if (c == NULL) return;
    if (pitch_deg < 20.0f) pitch_deg = 20.0f;
    if (pitch_deg > 90.0f) pitch_deg = 90.0f;
    rad = pitch_deg * 3.14159265358979323846f / 180.0f;
    c->height_shear = cosf(rad) / sinf(rad);
}

float zcsr_camera_get_pitch_deg(const zcsr_camera* c)
{
    float k;
    if (c == NULL) return 90.0f;
    k = c->height_shear;
    if (k <= 0.000001f) return 90.0f;
    return atan2f(1.0f, k) * 180.0f / 3.14159265358979323846f;
}
