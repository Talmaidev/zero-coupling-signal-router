/* modules/camera_3d_ortho/camera_3d_ortho.c — independent 3D orthographic camera.
 *
 * Pure float math, zero heap, no GL / platform dependency. This module owns
 * its own basis, View, forward projection and ray/plane inverse; it does not
 * call any other camera module.
 *
 * Formulas: docs/CAMERA_MATH_MODEL.md §5.3 / §8.
 */
#include "zcsr/camera_3d_ortho.h"

#include <math.h>
#include <stddef.h>

static const float ZCSR_ORTHO_PI = 3.14159265358979323846f;

#define ZCSR_ORTHO_PLANE_EPS 1e-6f
/* Basis degeneracy backstop tolerances: length² within ±2e-3 of 1 (bilateral),
 * pairwise dots within 1e-3. This rejects a collapsed / non-finite basis the
 * angle-level finite check missed; it is a degeneracy backstop, not a complete
 * unit-orthonormal validation. */
#define ZCSR_ORTHO_BASIS_LEN2_EPS 0.002f
#define ZCSR_ORTHO_BASIS_EPS 1e-3f

static float deg_to_rad(float d) { return d * ZCSR_ORTHO_PI / 180.0f; }

static float dot3(float ax, float ay, float az,
                  float bx, float by, float bz) {
    return ax * bx + ay * by + az * bz;
}

static bool vec3_finite(float x, float y, float z) {
    return isfinite(x) && isfinite(y) && isfinite(z);
}

/* Degeneracy backstop: every component finite, length² within the bilateral
 * tolerance of 1, and pairwise dots near zero. Not a complete orthonormal
 * validation; the closed-form Euler basis is mathematically unit orthogonal. */
static bool basis3_valid(float rx, float ry, float rz,
                         float ux, float uy, float uz,
                         float fx, float fy, float fz) {
    float r2 = rx * rx + ry * ry + rz * rz;
    float u2 = ux * ux + uy * uy + uz * uz;
    float f2 = fx * fx + fy * fy + fz * fz;
    if (!(isfinite(r2) && isfinite(u2) && isfinite(f2))) return false;
    if (fabsf(r2 - 1.0f) > ZCSR_ORTHO_BASIS_LEN2_EPS ||
        fabsf(u2 - 1.0f) > ZCSR_ORTHO_BASIS_LEN2_EPS ||
        fabsf(f2 - 1.0f) > ZCSR_ORTHO_BASIS_LEN2_EPS) return false;
    if (fabsf(dot3(rx, ry, rz, ux, uy, uz)) > ZCSR_ORTHO_BASIS_EPS) return false;
    if (fabsf(dot3(rx, ry, rz, fx, fy, fz)) > ZCSR_ORTHO_BASIS_EPS) return false;
    if (fabsf(dot3(ux, uy, uz, fx, fy, fz)) > ZCSR_ORTHO_BASIS_EPS) return false;
    return true;
}

static bool params_finite(const zcsr_camera_3d_ortho* c) {
    return vec3_finite(c->target_x, c->target_y, c->target_z) &&
           isfinite(c->yaw_deg) && isfinite(c->pitch_deg) &&
           isfinite(c->roll_deg) && isfinite(c->distance) &&
           isfinite(c->ortho_size);
}

bool zcsr_camera_3d_ortho_view_make(const zcsr_camera_3d_ortho* c,
                                    zcsr_camera_3d_ortho_view* out_view) {
    float yaw, pitch, roll;
    float cy, sy, cp, sp, cr, sr;
    float rx, ry, rz, ux, uy, uz;
    float fx, fy, fz;
    float ex, ey, ez;
    float rrx, rry, rrz, uux, uuy, uuz;
    float scale;

    if (c == NULL || out_view == NULL) return false;
    if (c->view_w <= 0 || c->view_h <= 0) return false;
    if (c->ortho_size <= 0.0f || c->distance < 0.0f) return false;
    if (!params_finite(c)) return false;

    yaw = deg_to_rad(c->yaw_deg);
    pitch = deg_to_rad(c->pitch_deg);
    roll = deg_to_rad(c->roll_deg);
    cy = cosf(yaw);  sy = sinf(yaw);
    cp = cosf(pitch); sp = sinf(pitch);
    cr = cosf(roll); sr = sinf(roll);

    /* Forward from eye to target; yaw=0, pitch=0 looks toward -Z.
     * f = (-sin psi cos theta, -sin theta, -cos psi cos theta). */
    fx = -sy * cp;
    fy = -sp;
    fz = -cy * cp;

    /* Pre-roll right: r = (cos psi, 0, -sin psi). */
    rx = cy;
    ry = 0.0f;
    rz = -sy;

    /* Pre-roll up: u = r x f = (-sin psi sin theta, cos theta, -cos psi sin theta). */
    ux = -sy * sp;
    uy = cp;
    uz = -cy * sp;

    /* Roll around the view axis: r' = r cos phi + u sin phi,
     * u' = -r sin phi + u cos phi. */
    rrx = rx * cr + ux * sr;
    rry = ry * cr + uy * sr;
    rrz = rz * cr + uz * sr;
    uux = -rx * sr + ux * cr;
    uuy = -ry * sr + uy * cr;
    uuz = -rz * sr + uz * cr;
    rx = rrx; ry = rry; rz = rrz;
    ux = uux; uy = uuy; uz = uuz;

    /* Degeneracy guard (docs/CAMERA_MATH_MODEL.md, LookAt degeneracy handling /
     * LookAt 退化处理 + R/U/F reconstruction formula / R/U/F 重建公式):
     * the produced Euler basis must be finite, near-unit and
     * pairwise orthogonal. F x U_ref with U_ref=(0,1,0) has length
     * h = sqrt(Fx^2 + Fz^2); a vertical pose (h ~ 0, F parallel to +/-Y)
     * stays accepted here: the closed-form retained-yaw R/U remain unit
     * orthonormal and finite, and the GL top-down shadow/light ortho
     * cameras rely on pitch = 90 succeeding. This guard only rejects a
     * collapsed / non-finite basis the angle-level finite check missed. */
    if (!basis3_valid(rx, ry, rz, ux, uy, uz, fx, fy, fz)) return false;

    /* Closed-form Euler equivalent of the LookAt F x U_ref residual: the
     * basis cross product F x R. In a valid orthonormal basis |F x R| = 1;
     * reject only when it collapses toward zero (degenerate / non-finite
     * pair of axes). Threshold matches the 1e-6 plan EPS: length >= 1e-6. */
    {
        float vx = fy * rz - fz * ry;
        float vy = fz * rx - fx * rz;
        float vz = fx * ry - fy * rx;
        float c2 = vx * vx + vy * vy + vz * vz;
        if (!isfinite(c2) || c2 < 1e-12f) return false;
    }

    /* Eye: e = t - d f. */
    ex = c->target_x - fx * c->distance;
    ey = c->target_y - fy * c->distance;
    ez = c->target_z - fz * c->distance;
    if (!vec3_finite(ex, ey, ez)) return false;

    /* Vertical half-height S_v: s = H / (2 S_v), one scale for both axes.
     * A denormal ortho_size can overflow the quotient to +Inf; validate
     * before writing any field so out_view stays untouched on failure. */
    scale = (float)c->view_h / (2.0f * c->ortho_size);
    if (!isfinite(scale) || scale <= 0.0f) return false;

    out_view->right_x = rx;
    out_view->right_y = ry;
    out_view->right_z = rz;
    out_view->up_x = ux;
    out_view->up_y = uy;
    out_view->up_z = uz;

    out_view->forward_x = fx;
    out_view->forward_y = fy;
    out_view->forward_z = fz;

    out_view->eye_x = ex;
    out_view->eye_y = ey;
    out_view->eye_z = ez;

    out_view->scale = scale;
    return true;
}

void zcsr_camera_3d_ortho_init(zcsr_camera_3d_ortho* c,
                               int view_w, int view_h,
                               float yaw_deg, float pitch_deg, float roll_deg,
                               float distance, float ortho_size) {
    if (c == NULL) return;
    c->target_x = 0.0f;
    c->target_y = 0.0f;
    c->target_z = 0.0f;
    c->yaw_deg = yaw_deg;
    c->pitch_deg = pitch_deg;
    c->roll_deg = roll_deg;
    c->distance = distance;
    c->ortho_size = ortho_size;
    c->view_w = view_w;
    c->view_h = view_h;
}

void zcsr_camera_3d_ortho_set_target(zcsr_camera_3d_ortho* c,
                                     float tx, float ty, float tz) {
    if (c == NULL) return;
    c->target_x = tx;
    c->target_y = ty;
    c->target_z = tz;
}

void zcsr_camera_3d_ortho_set_viewport(zcsr_camera_3d_ortho* c, int w, int h) {
    if (c == NULL) return;
    c->view_w = w;
    c->view_h = h;
}

bool zcsr_camera_3d_ortho_project(const zcsr_camera_3d_ortho* c,
                                  float x, float y, float z,
                                  float* out_px, float* out_py,
                                  float* out_depth) {
    zcsr_camera_3d_ortho_view v;
    float dx, dy, dz;
    float xv, yv, zt, depth;
    float px, py;

    if (!zcsr_camera_3d_ortho_view_make(c, &v)) return false;
    if (!vec3_finite(x, y, z)) return false;

    dx = x - c->target_x;
    dy = y - c->target_y;
    dz = z - c->target_z;

    xv = dot3(dx, dy, dz, v.right_x, v.right_y, v.right_z);
    yv = dot3(dx, dy, dz, v.up_x, v.up_y, v.up_z);
    zt = dot3(dx, dy, dz, v.forward_x, v.forward_y, v.forward_z);
    depth = c->distance + zt;

    if (depth <= 0.0f) return false;
    if (!vec3_finite(xv, yv, zt) || !isfinite(depth)) return false;

    /* Compute pixels into locals first: an extreme world coordinate can
     * overflow the float product, and the contract requires false with every
     * out pointer untouched when a result is non-finite. */
    px = (float)c->view_w * 0.5f + xv * v.scale;
    py = (float)c->view_h * 0.5f - yv * v.scale;
    if (!isfinite(px) || !isfinite(py)) return false;
    if (out_px) *out_px = px;
    if (out_py) *out_py = py;
    if (out_depth) *out_depth = depth;
    return true;
}

bool zcsr_camera_3d_ortho_screen_to_plane(const zcsr_camera_3d_ortho* c,
                                           float px, float py,
                                           float plane_x, float plane_y,
                                           float plane_z,
                                           float nx, float ny, float nz,
                                           float* out_x, float* out_y,
                                           float* out_z) {
    zcsr_camera_3d_ortho_view v;
    float u_px, v_px;
    float ox, oy, oz;
    float denom, lambda;
    float nx2, ny2, nz2;
    float n_len;
    float wx, wy, wz;

    if (!zcsr_camera_3d_ortho_view_make(c, &v)) return false;
    if (!isfinite(px) || !isfinite(py)) return false;
    if (!vec3_finite(plane_x, plane_y, plane_z)) return false;
    if (!vec3_finite(nx, ny, nz)) return false;

    /* Normalize the plane normal so the parallel threshold is meaningful. */
    n_len = sqrtf(nx * nx + ny * ny + nz * nz);
    if (n_len <= 1e-12f) return false;
    nx2 = nx / n_len;
    ny2 = ny / n_len;
    nz2 = nz / n_len;

    /* Screen offset in world units, divided by the orthographic scale. */
    u_px = (px - (float)c->view_w * 0.5f) / v.scale;
    v_px = ((float)c->view_h * 0.5f - py) / v.scale;

    /* Ray origin: O = eye + r' u_px + u' v_px; ray direction: D = f. */
    ox = v.eye_x + v.right_x * u_px + v.up_x * v_px;
    oy = v.eye_y + v.right_y * u_px + v.up_y * v_px;
    oz = v.eye_z + v.right_z * u_px + v.up_z * v_px;
    if (!isfinite(ox) || !isfinite(oy) || !isfinite(oz)) return false;

    denom = dot3(nx2, ny2, nz2, v.forward_x, v.forward_y, v.forward_z);
    if (fabsf(denom) <= ZCSR_ORTHO_PLANE_EPS) return false;

    lambda = dot3(nx2, ny2, nz2,
                  plane_x - ox, plane_y - oy, plane_z - oz) / denom;
    if (lambda < 0.0f) return false;

    wx = ox + v.forward_x * lambda;
    wy = oy + v.forward_y * lambda;
    wz = oz + v.forward_z * lambda;
    if (!vec3_finite(wx, wy, wz)) return false;

    if (out_x) *out_x = wx;
    if (out_y) *out_y = wy;
    if (out_z) *out_z = wz;
    return true;
}

bool zcsr_camera_3d_ortho_screen_to_ground(const zcsr_camera_3d_ortho* c,
                                          float px, float py,
                                          float* out_x, float* out_z) {
    return zcsr_camera_3d_ortho_screen_to_plane(
        c, px, py, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        out_x, NULL, out_z);
}
