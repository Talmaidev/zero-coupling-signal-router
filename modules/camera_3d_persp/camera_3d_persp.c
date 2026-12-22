/* modules/camera_3d_persp/camera_3d_persp.c — independent 3D perspective camera.
 *
 * Pure float math, zero heap, no GL / platform dependency. This module owns
 * its own basis, View, forward projection with perspective division, and
 * ray/plane inverse; it does not call any other camera module.
 *
 * Formulas: docs/CAMERA_MATH_MODEL.md §4.2 / §5.4 / §8.
 */
#include "zcsr/camera_3d_persp.h"

#include <math.h>
#include <stddef.h>

static const double ZCSR_PERSP_PI = 3.14159265358979323846;

#define ZCSR_PERSP_PLANE_EPS 1e-6f
/* Basis degeneracy backstop tolerances: length² within ±2e-3 of 1 (bilateral),
 * pairwise dots within 1e-3. This rejects a collapsed / non-finite basis the
 * angle-level finite check missed; it is a degeneracy backstop, not a complete
 * unit-orthonormal validation. */
#define ZCSR_PERSP_BASIS_LEN2_EPS 0.002f
#define ZCSR_PERSP_BASIS_EPS 1e-3f

static float deg_to_rad(float d) { return d * (float)ZCSR_PERSP_PI / 180.0f; }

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
    if (fabsf(r2 - 1.0f) > ZCSR_PERSP_BASIS_LEN2_EPS ||
        fabsf(u2 - 1.0f) > ZCSR_PERSP_BASIS_LEN2_EPS ||
        fabsf(f2 - 1.0f) > ZCSR_PERSP_BASIS_LEN2_EPS) return false;
    if (fabsf(dot3(rx, ry, rz, ux, uy, uz)) > ZCSR_PERSP_BASIS_EPS) return false;
    if (fabsf(dot3(rx, ry, rz, fx, fy, fz)) > ZCSR_PERSP_BASIS_EPS) return false;
    if (fabsf(dot3(ux, uy, uz, fx, fy, fz)) > ZCSR_PERSP_BASIS_EPS) return false;
    return true;
}

static bool params_finite(const zcsr_camera_3d_persp* c) {
    return vec3_finite(c->eye_x, c->eye_y, c->eye_z) &&
           isfinite(c->yaw_deg) && isfinite(c->pitch_deg) &&
           isfinite(c->fov_y_deg) && isfinite(c->near_z) &&
           isfinite(c->far_z);
}

/* World -> view: translate, yaw around +Y, then pitch around X.
 * View basis (R x U = -F):
 *   R = ( cos psi, 0, -sin psi )
 *   U = ( -sin psi sin theta, cos theta, -cos psi sin theta )
 *   F = ( -sin psi cos theta, -sin theta, -cos psi cos theta )
 * x_v = R . (P - eye), y_v = U . (P - eye), z_v = -F . (P - eye). */
static void world_to_view(const zcsr_camera_3d_persp* c,
                          float x, float y, float z,
                          float* vx, float* vy, float* vz) {
    float dx = x - c->eye_x;
    float dy = y - c->eye_y;
    float dz = z - c->eye_z;
    float cy = cosf(deg_to_rad(c->yaw_deg));
    float sy = sinf(deg_to_rad(c->yaw_deg));
    float cp = cosf(deg_to_rad(c->pitch_deg));
    float sp = sinf(deg_to_rad(c->pitch_deg));
    float x1, z1;

    /* yaw: rotate around +Y so that yaw=0 keeps looking towards -Z. */
    x1 = dx * cy - dz * sy;
    z1 = dx * sy + dz * cy;

    /* pitch: positive looks down. y' = y cp - z sp, z' = y sp + z cp. */
    *vx = x1;
    *vy = dy * cp - z1 * sp;
    *vz = dy * sp + z1 * cp;
}

bool zcsr_camera_3d_persp_view_make(const zcsr_camera_3d_persp* c,
                                    zcsr_camera_3d_persp_view* out_view) {
    float yaw, pitch;
    float cy, sy, cp, sp;
    float rx, ry, rz;
    float ux, uy, uz;
    float fx, fy, fz;
    float q;

    if (c == NULL || out_view == NULL) return false;
    if (c->view_w <= 0 || c->view_h <= 0) return false;
    if (c->fov_y_deg <= 0.0f || c->fov_y_deg >= 180.0f) return false;
    if (c->near_z <= 0.0f || c->far_z <= c->near_z) return false;
    if (!params_finite(c)) return false;

    yaw = deg_to_rad(c->yaw_deg);
    pitch = deg_to_rad(c->pitch_deg);
    cy = cosf(yaw);  sy = sinf(yaw);
    cp = cosf(pitch); sp = sinf(pitch);

    /* R = (cos psi, 0, -sin psi). */
    rx = cy; ry = 0.0f; rz = -sy;

    /* F = (-sin psi cos theta, -sin theta, -cos psi cos theta). */
    fx = -sy * cp;
    fy = -sp;
    fz = -cy * cp;

    /* U = R x F. */
    ux = ry * fz - rz * fy;
    uy = rz * fx - rx * fz;
    uz = rx * fy - ry * fx;

    /* Degeneracy guard (docs/CAMERA_MATH_MODEL.md, LookAt degeneracy handling /
     * LookAt 退化处理 + FINAL RULE / FINAL 规则): the produced Euler basis must
     * be finite, near-unit and pairwise
     * orthogonal. A vertical pose (F parallel to +/-Y, h = sqrt(Fx^2+Fz^2)
     * ~ 0) stays accepted: the FINAL RULE retains the previous yaw, and the
     * retained-yaw closed-form R/U remain unit orthonormal and finite. This
     * guard only rejects a collapsed / non-finite basis the angle-level
     * finite check missed. */
    if (!basis3_valid(rx, ry, rz, ux, uy, uz, fx, fy, fz)) return false;
    if (!vec3_finite(c->eye_x, c->eye_y, c->eye_z)) return false;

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

    /* q = 1 / tan(fov_y / 2): a finite positive focal scale is part of the
     * contract. Extreme tiny fov (underflow to zero radians) yields an
     * infinite q and must fail closed before touching out_view. */
    q = 1.0f / tanf(deg_to_rad(c->fov_y_deg) * 0.5f);
    if (!isfinite(q) || q <= 0.0f) return false;

    out_view->right_x = rx;  out_view->right_y = ry;  out_view->right_z = rz;
    out_view->up_x = ux;     out_view->up_y = uy;     out_view->up_z = uz;
    out_view->forward_x = fx; out_view->forward_y = fy; out_view->forward_z = fz;

    out_view->eye_x = c->eye_x;
    out_view->eye_y = c->eye_y;
    out_view->eye_z = c->eye_z;

    out_view->q = q;
    out_view->half_h = (float)c->view_h * 0.5f;
    return true;
}

void zcsr_camera_3d_persp_init(zcsr_camera_3d_persp* c,
                               int view_w, int view_h,
                               float eye_x, float eye_y, float eye_z,
                               float yaw_deg, float pitch_deg,
                               float fov_y_deg) {
    if (c == NULL) return;
    c->eye_x = eye_x;
    c->eye_y = eye_y;
    c->eye_z = eye_z;
    c->yaw_deg = yaw_deg;
    c->pitch_deg = pitch_deg;
    c->fov_y_deg = fov_y_deg;
    c->near_z = 0.1f;
    c->far_z = 10000.0f;
    c->view_w = view_w;
    c->view_h = view_h;
}

void zcsr_camera_3d_persp_set_viewport(zcsr_camera_3d_persp* c, int w, int h) {
    if (c == NULL) return;
    c->view_w = w;
    c->view_h = h;
}

bool zcsr_camera_3d_persp_set_clip(zcsr_camera_3d_persp* c,
                                   float near_z, float far_z) {
    if (c == NULL) return false;
    if (!isfinite(near_z) || !isfinite(far_z)) return false;
    if (near_z <= 0.0f || far_z <= near_z) return false;
    c->near_z = near_z;
    c->far_z = far_z;
    return true;
}

bool zcsr_camera_3d_persp_look_at(zcsr_camera_3d_persp* c,
                                  float tx, float ty, float tz) {
    double dx, dy, dz, len2, len, fx, fy, fz, h;
    double yaw_rad, pitch_rad;

    if (c == NULL) return false;

    /* Reject non-finite Eye/Target before any state can be touched. On every
     * failure path the stored pose (all fields) is preserved and no NaN/Inf
     * is written; the caller observes the previous valid state. */
    if (!isfinite(c->eye_x) || !isfinite(c->eye_y) || !isfinite(c->eye_z) ||
        !isfinite(tx) || !isfinite(ty) || !isfinite(tz)) {
        return false;
    }

    dx = (double)tx - (double)c->eye_x;
    dy = (double)ty - (double)c->eye_y;
    dz = (double)tz - (double)c->eye_z;
    len2 = dx * dx + dy * dy + dz * dz;
    if (len2 <= 1e-12) return false;

    len = sqrt(len2);
    fx = dx / len;
    fy = dy / len;
    fz = dz / len;
    h = sqrt(fx * fx + fz * fz);

    if (h > 1e-4) {
        /* Non-vertical pose: recompute yaw from the forward direction. */
        yaw_rad = atan2(-fx, -fz);
    } else {
        /* F parallel to +/-Y: retain the previous valid yaw (the first
         * vertical pose after init keeps the initialized yaw = 0). */
        yaw_rad = (double)c->yaw_deg * ZCSR_PERSP_PI / 180.0;
    }
    pitch_rad = atan2(-fy, h);

    c->yaw_deg = (float)(yaw_rad * 180.0 / ZCSR_PERSP_PI);
    c->pitch_deg = (float)(pitch_rad * 180.0 / ZCSR_PERSP_PI);
    return true;
}

bool zcsr_camera_3d_persp_project(const zcsr_camera_3d_persp* c,
                                  float x, float y, float z,
                                  float* out_px, float* out_py,
                                  float* out_depth) {
    zcsr_camera_3d_persp_view v;
    float vx, vy, vz, depth, q;
    float px, py;

    if (!zcsr_camera_3d_persp_view_make(c, &v)) return false;
    if (!vec3_finite(x, y, z)) return false;

    world_to_view(c, x, y, z, &vx, &vy, &vz);
    /* Camera looks down -Z: visible geometry has vz < 0, depth = -vz. */
    depth = -vz;
    if (depth <= c->near_z || depth > c->far_z) return false;
    if (!vec3_finite(vx, vy, vz) || !isfinite(depth)) return false;

    q = v.q;
    /* Both axes map with the vertical half-height H/2 (aspect-correct).
     * Screen y is down: positive view y subtracts from H/2. Compute into
     * locals first so a non-finite pixel result fails closed and leaves every
     * out pointer untouched. */
    px = (float)c->view_w * 0.5f + (vx * q / depth) * v.half_h;
    py = (float)c->view_h * 0.5f - (vy * q / depth) * v.half_h;
    if (!isfinite(px) || !isfinite(py)) return false;
    if (out_px) *out_px = px;
    if (out_py) *out_py = py;
    if (out_depth) *out_depth = depth;
    return true;
}

/* Pixel -> normalized view ray, then inverse yaw/pitch to a world-space
 * direction D. The view ray at unit depth is (xv, yv, -1), with
 * xv = ((px - W/2)/(H/2))/q, yv = ((H/2 - py)/(H/2))/q. */
static bool pixel_ray(const zcsr_camera_3d_persp* c,
                      const zcsr_camera_3d_persp_view* v,
                      float px, float py,
                      float* dx, float* dy, float* dz) {
    float xv, yv, vz;
    float cp, sp, cy, sy;
    float dy_view, z1;
    float d_len;

    if (!isfinite(px) || !isfinite(py)) return false;

    xv = ((px - (float)c->view_w * 0.5f) / v->half_h) / v->q;
    yv = (((float)c->view_h * 0.5f - py) / v->half_h) / v->q;
    vz = -1.0f;

    cp = cosf(deg_to_rad(c->pitch_deg));
    sp = sinf(deg_to_rad(c->pitch_deg));
    cy = cosf(deg_to_rad(c->yaw_deg));
    sy = sinf(deg_to_rad(c->yaw_deg));

    /* Inverse pitch: dy = yv cp + vz sp, z1 = -yv sp + vz cp. */
    dy_view = yv * cp + vz * sp;
    z1 = -yv * sp + vz * cp;
    /* Inverse yaw: dx = xv cy + z1 sy, dz = -xv sy + z1 cy. */
    *dx = xv * cy + z1 * sy;
    *dy = dy_view;
    *dz = -xv * sy + z1 * cy;

    d_len = sqrtf((*dx) * (*dx) + (*dy) * (*dy) + (*dz) * (*dz));
    if (d_len <= 1e-12f) return false;
    *dx /= d_len;
    *dy /= d_len;
    *dz /= d_len;
    return true;
}

bool zcsr_camera_3d_persp_screen_to_plane(const zcsr_camera_3d_persp* c,
                                          float px, float py,
                                          float plane_x, float plane_y,
                                          float plane_z,
                                          float nx, float ny, float nz,
                                          float* out_x, float* out_y,
                                          float* out_z) {
    zcsr_camera_3d_persp_view v;
    float dx, dy, dz;
    float denom, lambda;
    float nx2, ny2, nz2;
    float n_len;
    float wx, wy, wz;

    if (!zcsr_camera_3d_persp_view_make(c, &v)) return false;
    if (!vec3_finite(plane_x, plane_y, plane_z)) return false;
    if (!vec3_finite(nx, ny, nz)) return false;
    if (!pixel_ray(c, &v, px, py, &dx, &dy, &dz)) return false;

    /* Normalize the plane normal so the parallel threshold is meaningful. */
    n_len = sqrtf(nx * nx + ny * ny + nz * nz);
    if (n_len <= 1e-12f) return false;
    nx2 = nx / n_len;
    ny2 = ny / n_len;
    nz2 = nz / n_len;

    /* Ray: O = eye, direction D = pixel ray. */
    denom = dot3(nx2, ny2, nz2, dx, dy, dz);
    if (fabsf(denom) <= ZCSR_PERSP_PLANE_EPS) return false;

    lambda = dot3(nx2, ny2, nz2,
                  plane_x - v.eye_x, plane_y - v.eye_y,
                  plane_z - v.eye_z) / denom;
    if (lambda < 0.0f) return false;

    wx = v.eye_x + dx * lambda;
    wy = v.eye_y + dy * lambda;
    wz = v.eye_z + dz * lambda;
    if (!vec3_finite(wx, wy, wz)) return false;

    if (out_x) *out_x = wx;
    if (out_y) *out_y = wy;
    if (out_z) *out_z = wz;
    return true;
}

bool zcsr_camera_3d_persp_screen_to_ground(const zcsr_camera_3d_persp* c,
                                             float px, float py,
                                             float* out_x, float* out_z) {
    return zcsr_camera_3d_persp_screen_to_plane(
        c, px, py, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
        out_x, NULL, out_z);
}

bool zcsr_camera_3d_persp_billboard(const zcsr_camera_3d_persp* c,
                                     float x, float y, float z,
                                     float world_w, float world_h,
                                     float* out_x, float* out_y,
                                     float* out_w, float* out_h) {
    zcsr_camera_3d_persp_view v;
    float px, py, depth, k, lx, ly, lw, lh;

    if (!isfinite(world_w) || !isfinite(world_h)) return false;
    if (!zcsr_camera_3d_persp_project(c, x, y, z, &px, &py, &depth)) {
        return false;
    }
    if (!zcsr_camera_3d_persp_view_make(c, &v)) return false;

    /* half_h * q / depth = pixels per world unit at this depth. */
    k = v.half_h * v.q / depth;
    lw = world_w * k;
    lh = world_h * k;
    lx = px - (world_w * k) * 0.5f;
    ly = py - (world_h * k) * 0.5f;
    if (!isfinite(k) || !isfinite(lw) || !isfinite(lh) ||
        !isfinite(lx) || !isfinite(ly)) return false;
    if (out_w) *out_w = lw;
    if (out_h) *out_h = lh;
    if (out_x) *out_x = lx;
    if (out_y) *out_y = ly;
    return true;
}

float zcsr_camera_3d_persp_px_per_unit(const zcsr_camera_3d_persp* c,
                                       float depth) {
    zcsr_camera_3d_persp_view v;
    float ppu;
    if (!zcsr_camera_3d_persp_view_make(c, &v)) return 0.0f;
    if (!isfinite(depth) || depth <= c->near_z) return 0.0f;
    ppu = v.half_h * v.q / depth;
    return isfinite(ppu) ? ppu : 0.0f;
}
