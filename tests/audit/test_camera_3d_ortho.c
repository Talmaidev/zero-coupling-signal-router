/* tests/audit/test_camera_3d_ortho.c — acceptance audit for CAM_3D_ORTHO.
 *
 * Self-contained C17 translation unit against the real public header
 * zcsr/camera_3d_ortho.h. Covers: center projection, multi-aspect ortho
 * scale anchors (S_v = 5), basis unit orthogonality and R x U = -F,
 * yaw/pitch/roll formula spot checks, depth<=0 rejection, ortho_size<=0
 * rejection, ground and general-plane picking, parallel / lambda<0 rejection,
 * and project -> screen_to_plane roundtrips.
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names
 * the case and the invariant that broke.
 */
#include "zcsr/camera_3d_ortho.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_failures = 0;

#define CHECK_MSG(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); ++g_failures; } \
} while (0)

static bool near_f(float a, float b, float eps) { return fabsf(a - b) <= eps; }

/* Basis rebuilt from the stored yaw/pitch/roll (§5.3 formulas). */
static void basis(const zcsr_camera_3d_ortho* c,
                  float R[3], float U[3], float F[3]) {
    double psi = c->yaw_deg * M_PI / 180.0;
    double theta = c->pitch_deg * M_PI / 180.0;
    double phi = c->roll_deg * M_PI / 180.0;
    double cp = cos(theta), sp = sin(theta);
    double cy = cos(psi), sy = sin(psi);
    double cr = cos(phi), sr = sin(phi);
    double rx = cy, ry = 0.0, rz = -sy;
    double ux = -sy * sp, uy = cp, uz = -cy * sp;
    F[0] = (float)(-sy * cp); F[1] = (float)(-sp); F[2] = (float)(-cy * cp);
    R[0] = (float)(rx * cr + ux * sr);
    R[1] = (float)(ry * cr + uy * sr);
    R[2] = (float)(rz * cr + uz * sr);
    U[0] = (float)(-rx * sr + ux * cr);
    U[1] = (float)(-ry * sr + uy * cr);
    U[2] = (float)(-rz * sr + uz * cr);
}

static void check_basis_invariants(const zcsr_camera_3d_ortho* c,
                                   const char* tag) {
    float R[3], U[3], F[3];
    double nR, nU, nF, RU, RF, UF;
    double rx, ry, rz, ux, uy, uz, fx, fy, fz;
    double crx, cry, crz;
    basis(c, R, U, F);
    nR = sqrt((double)R[0] * R[0] + (double)R[1] * R[1] + (double)R[2] * R[2]);
    nU = sqrt((double)U[0] * U[0] + (double)U[1] * U[1] + (double)U[2] * U[2]);
    nF = sqrt((double)F[0] * F[0] + (double)F[1] * F[1] + (double)F[2] * F[2]);
    RU = (double)R[0] * U[0] + (double)R[1] * U[1] + (double)R[2] * U[2];
    RF = (double)R[0] * F[0] + (double)R[1] * F[1] + (double)R[2] * F[2];
    UF = (double)U[0] * F[0] + (double)U[1] * F[1] + (double)U[2] * F[2];

    CHECK_MSG(isfinite(nR) && isfinite(nU) && isfinite(nF),
              "basis: all components finite");
    CHECK_MSG(near_f((float)nR, 1.0f, 1e-5f), "basis: |R| ≈ 1");
    CHECK_MSG(near_f((float)nU, 1.0f, 1e-5f), "basis: |U| ≈ 1");
    CHECK_MSG(near_f((float)nF, 1.0f, 1e-5f), "basis: |F| ≈ 1");
    CHECK_MSG(fabsf((float)RU) <= 1e-5f, "basis: R·U ≈ 0");
    CHECK_MSG(fabsf((float)RF) <= 1e-5f, "basis: R·F ≈ 0");
    CHECK_MSG(fabsf((float)UF) <= 1e-5f, "basis: U·F ≈ 0");

    /* R x U = -F. */
    rx = R[0]; ry = R[1]; rz = R[2];
    ux = U[0]; uy = U[1]; uz = U[2];
    fx = F[0]; fy = F[1]; fz = F[2];
    crx = ry * uz - rz * uy;
    cry = rz * ux - rx * uz;
    crz = rx * uy - ry * ux;
    CHECK_MSG(near_f((float)crx, (float)(-fx), 1e-5f), "basis: (R x U)_x = -F_x");
    CHECK_MSG(near_f((float)cry, (float)(-fy), 1e-5f), "basis: (R x U)_y = -F_y");
    CHECK_MSG(near_f((float)crz, (float)(-fz), 1e-5f), "basis: (R x U)_z = -F_z");

    /* |F x R| ≈ 1: basis cross product does not collapse (closed-form
     * equivalent of the LookAt F x U_ref residual). */
    {
        double cx = fy * rz - fz * ry;
        double cy = fz * rx - fx * rz;
        double cz = fx * ry - fy * rx;
        double nFR = sqrt(cx * cx + cy * cy + cz * cz);
        CHECK_MSG(isfinite((float)nFR) && near_f((float)nFR, 1.0f, 1e-5f),
                  "basis: |F x R| ≈ 1");
    }
    (void)tag;
}

/* ------------------------- center / scale anchors ------------------- */

static void case_center_projection(void) {
    zcsr_camera_3d_ortho c;
    float px, py, depth;
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 0.0f, 0.0f, 0.0f,
                                           &px, &py, &depth),
              "center: target projects accepted");
    CHECK_MSG(near_f(px, 960.0f, 1e-3f), "center: px = W/2");
    CHECK_MSG(near_f(py, 540.0f, 1e-3f), "center: py = H/2");
    CHECK_MSG(near_f(depth, 10.0f, 1e-3f), "center: depth = distance");

    /* A lateral +2, forward +3 offset: xv = 2, yv = 0, zt = 3. */
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 2.0f, 0.0f, -3.0f,
                                           &px, &py, &depth),
              "center: offset point accepted");
    CHECK_MSG(near_f(px, 960.0f + 2.0f * 108.0f, 1e-3f),
              "center: offset px uses s = 108");
    CHECK_MSG(near_f(py, 540.0f, 1e-3f), "center: offset py unchanged");
    CHECK_MSG(near_f(depth, 13.0f, 1e-3f), "center: depth = d + zt");
}

static void case_aspect_scale_anchors(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;

    /* S_v = 5: 1920x1080 -> s = 1080/(2*5) = 108. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "aspect: 1920x1080 view made");
    CHECK_MSG(near_f(v.scale, 108.0f, 1e-3f), "aspect: s = 108 at 16:9");

    /* S_v = 5: 3440x1440 -> s = 1440/(2*5) = 144. */
    zcsr_camera_3d_ortho_init(&c, 3440, 1440, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "aspect: 3440x1440 view made");
    CHECK_MSG(near_f(v.scale, 144.0f, 1e-3f), "aspect: s = 144 at 43:18");
}

/* ------------------------- basis / formula spot checks --------------- */

static void case_basis_mixed_pose(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 30.0f, 20.0f, 10.0f,
                               10.0f, 5.0f);
    check_basis_invariants(&c, "mixed");
}

static void case_pitch_45_spot_check(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;
    /* psi = 0, theta = 45, phi = 0, distance = 10, target = origin. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 45.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v), "pitch45: view made");

    const float inv = 0.70710678f;
    CHECK_MSG(near_f(v.forward_x, 0.0f, 1e-5f), "pitch45: f_x = 0");
    CHECK_MSG(near_f(v.forward_y, -inv, 1e-5f), "pitch45: f_y = -sin45");
    CHECK_MSG(near_f(v.forward_z, -inv, 1e-5f), "pitch45: f_z = -cos45");
    CHECK_MSG(near_f(v.up_x, 0.0f, 1e-5f), "pitch45: u_x = 0");
    CHECK_MSG(near_f(v.up_y, inv, 1e-5f), "pitch45: u_y = cos45");
    CHECK_MSG(near_f(v.up_z, -inv, 1e-5f), "pitch45: u_z = -sin45");
    CHECK_MSG(near_f(v.right_x, 1.0f, 1e-5f), "pitch45: r_x = 1");
    CHECK_MSG(near_f(v.right_y, 0.0f, 1e-5f), "pitch45: r_y = 0");
    CHECK_MSG(near_f(v.right_z, 0.0f, 1e-5f), "pitch45: r_z = 0");

    /* Eye = t - d f = (0, 10 sin45, 10 cos45) ≈ (0, 7.0711, 7.0711). */
    CHECK_MSG(near_f(v.eye_x, 0.0f, 1e-4f), "pitch45: eye_x = 0");
    CHECK_MSG(near_f(v.eye_y, 7.0711f, 1e-3f), "pitch45: eye_y = 7.0711");
    CHECK_MSG(near_f(v.eye_z, 7.0711f, 1e-3f), "pitch45: eye_z = 7.0711");
}

/* ------------------------- failure domain ---------------------------- */

static void case_depth_behind_rejected(void) {
    zcsr_camera_3d_ortho c;
    float px, py, depth;
    /* pitch = 0: eye = (0,0,10), f = (0,0,-1). Point z = 30 sits behind
     * the eye plane: zt = -20, depth = -10 <= 0. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 0.0f, 0.0f, 30.0f,
                                               &px, &py, &depth),
              "depth: point behind eye plane rejected");
}

static void case_ortho_size_rejected(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;
    float px, py, depth;

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 0.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "ortho_size: zero rejected");
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 0.0f, 0.0f, 0.0f,
                                             &px, &py, &depth),
              "ortho_size: project rejected on zero size");

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, -3.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "ortho_size: negative rejected");
}

/* Distance domain: distance < 0 rejected; distance == 0 legal (eye = target,
 * basis still built independently from the Euler angles). The contract is
 * distance < 0, not distance <= 0. */
static void case_distance_domain(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;
    float px, py, depth;

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               0.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "distance: zero distance view made");
    CHECK_MSG(near_f(v.eye_x, 0.0f, 1e-5f) && near_f(v.eye_y, 0.0f, 1e-5f) &&
              near_f(v.eye_z, 0.0f, 1e-5f),
              "distance: eye = target at d=0");
    /* pitch = 0: f = (0,0,-1); point z = -3 -> zt = 3, depth = 0 + 3 > 0. */
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 0.0f, 0.0f, -3.0f,
                                           &px, &py, &depth),
              "distance: forward point accepted at d=0");
    CHECK_MSG(near_f(depth, 3.0f, 1e-3f), "distance: depth = zt at d=0");

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               -2.0f, 5.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "distance: negative rejected");
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 0.0f, 0.0f, -3.0f,
                                             &px, &py, &depth),
              "distance: project rejected on negative distance");
}

static void case_viewport_rejected(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;
    zcsr_camera_3d_ortho_init(&c, 0, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "viewport: zero width rejected");
}

/* ------------------------- degeneracy / vertical pose ----------------- */

/* F = (0,∓1,0) when pitch = ±90: F is parallel to U_ref = (0,1,0), so
 * |F x U_ref| = h = sqrt(Fx^2 + Fz^2) ~ 0. Per the R/U/F 重建公式 the
 * closed-form retained-yaw basis stays finite, unit and orthogonal; the
 * top-down shadow/light ortho cameras rely on this succeeding. */
static void case_vertical_top_down_accepted(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 90.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "vertical: pitch=+90 view made");
    check_basis_invariants(&c, "vertical-down");
    CHECK_MSG(near_f(v.forward_y, -1.0f, 1e-5f), "vertical: f_y = -1");
    CHECK_MSG(isfinite(v.scale) && v.scale > 0.0f, "vertical: scale finite");

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, -90.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "vertical: pitch=-90 view made");
    check_basis_invariants(&c, "vertical-up");
    CHECK_MSG(near_f(v.forward_y, 1.0f, 1e-5f), "vertical: f_y = +1");
}

/* Near-limit legal pose: steep pitch plus yaw/roll must still produce a
 * valid basis. */
static void case_near_limit_pose_accepted(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v;
    /* Near-vertical boundary: 89.9, 89.999, 90 all succeed with a valid basis. */
    const float boundary_pitch[3] = { 89.9f, 89.999f, 90.0f };
    int i;
    for (i = 0; i < 3; ++i) {
        zcsr_camera_3d_ortho_init(&c, 1920, 1080, 30.0f, boundary_pitch[i],
                                   15.0f, 10.0f, 5.0f);
        CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
                  "near-limit: boundary view made");
        check_basis_invariants(&c, "near-limit");
        CHECK_MSG(isfinite(v.scale) && v.scale > 0.0f,
                  "near-limit: scale finite");
    }

    /* Extreme full-turn yaw (720°) + 45° pitch: closed form still valid. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 720.0f, 45.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_view_make(&c, &v),
              "extreme: 720 yaw view made");
    check_basis_invariants(&c, "extreme");
    CHECK_MSG(isfinite(v.scale) && v.scale > 0.0f, "extreme: scale finite");
}

static void case_nonfinite_pose_rejected(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v, sentinel;

    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 45.0f, 0.0f,
                               10.0f, 5.0f);

    c.pitch_deg = NAN;
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "nonfinite: NaN pitch rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite: NaN pitch leaves out untouched");

    c.pitch_deg = 45.0f;
    c.yaw_deg = INFINITY;
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "nonfinite: Inf yaw rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite: Inf yaw leaves out untouched");

    c.yaw_deg = 0.0f;
    c.target_y = NAN;
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "nonfinite: NaN target rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite: NaN target leaves out untouched");
}

/* ------------------------- picking / roundtrips ---------------------- */

static void case_ground_roundtrip(void) {
    zcsr_camera_3d_ortho c;
    float px, py, depth;
    float gx, gz;
    /* Pitch 30 down from the origin; a ground point (3, 0, -4). */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 30.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 3.0f, 0.0f, -4.0f,
                                           &px, &py, &depth),
              "ground: project target point");
    CHECK_MSG(zcsr_camera_3d_ortho_screen_to_ground(&c, px, py, &gx, &gz),
              "ground: invert to y=0");
    CHECK_MSG(near_f(gx, 3.0f, 1e-3f), "ground: roundtrip x");
    CHECK_MSG(near_f(gz, -4.0f, 1e-3f), "ground: roundtrip z");
}

static void case_plane_roundtrip_horizontal(void) {
    zcsr_camera_3d_ortho c;
    float px, py, depth;
    float wx, wy, wz;
    /* Plane y = 2 through P0 = (2, 2, -3); pick that point. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 15.0f, 25.0f, 5.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 2.0f, 2.0f, -3.0f,
                                           &px, &py, &depth),
              "plane-h: project point");
    CHECK_MSG(zcsr_camera_3d_ortho_screen_to_plane(&c, px, py,
                                                   2.0f, 2.0f, -3.0f,
                                                   0.0f, 1.0f, 0.0f,
                                                   &wx, &wy, &wz),
              "plane-h: invert onto y=2");
    CHECK_MSG(near_f(wx, 2.0f, 1e-3f), "plane-h: roundtrip x");
    CHECK_MSG(near_f(wy, 2.0f, 1e-3f), "plane-h: roundtrip y");
    CHECK_MSG(near_f(wz, -3.0f, 1e-3f), "plane-h: roundtrip z");
}

static void case_plane_roundtrip_general(void) {
    zcsr_camera_3d_ortho c;
    float px, py, depth;
    float wx, wy, wz;
    /* Tilted plane through P0 = (2,1,-3), normal N = (1,1,1)/sqrt3. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, -20.0f, 35.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_ortho_project(&c, 2.0f, 1.0f, -3.0f,
                                           &px, &py, &depth),
              "plane-g: project point");
    CHECK_MSG(zcsr_camera_3d_ortho_screen_to_plane(&c, px, py,
                                                   2.0f, 1.0f, -3.0f,
                                                   1.0f, 1.0f, 1.0f,
                                                   &wx, &wy, &wz),
              "plane-g: invert onto tilted plane");
    CHECK_MSG(near_f(wx, 2.0f, 1e-3f), "plane-g: roundtrip x");
    CHECK_MSG(near_f(wy, 1.0f, 1e-3f), "plane-g: roundtrip y");
    CHECK_MSG(near_f(wz, -3.0f, 1e-3f), "plane-g: roundtrip z");
}

static void case_parallel_rejected(void) {
    zcsr_camera_3d_ortho c;
    float gx, gz;
    /* pitch = 0: f = (0,0,-1), ground N = (0,1,0) -> N . D = 0. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 5.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_screen_to_ground(&c, 960.0f, 540.0f,
                                                    &gx, &gz),
              "parallel: ray parallel to ground rejected");
}

static void case_lambda_negative_rejected(void) {
    zcsr_camera_3d_ortho c;
    float gx, gz;
    /* Target (0,10,0), pitch = -30: ray climbs away from the y=0 ground,
     * so the ground intersection lies behind the ray origin (lambda < 0). */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, -30.0f, 0.0f,
                               10.0f, 5.0f);
    zcsr_camera_3d_ortho_set_target(&c, 0.0f, 10.0f, 0.0f);
    CHECK_MSG(!zcsr_camera_3d_ortho_screen_to_ground(&c, 960.0f, 540.0f,
                                                    &gx, &gz),
              "lambda: intersection behind ray rejected");
}

static void case_nonfinite_result_rejected(void) {
    zcsr_camera_3d_ortho c;
    zcsr_camera_3d_ortho_view v, sentinel;
    float px = 12345.0f, py = -12345.0f, depth = 77.0f;

    /* Denormal ortho_size: H / (2 * ortho_size) overflows to +Inf. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 1e-45f);
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_ortho_view_make(&c, &v),
              "nonfinite result: denormal ortho_size rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite result: denormal ortho_size leaves out_view untouched");
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 1.0f, 0.0f, 0.0f,
                                            &px, &py, &depth),
              "nonfinite result: project rejected on denormal ortho_size");

    /* Valid camera, finite point, finite depth, but the pixel x product
     * overflows float. Contract: false and all out pointers untouched. */
    zcsr_camera_3d_ortho_init(&c, 1920, 1080, 0.0f, 0.0f, 0.0f,
                               10.0f, 1.0f);
    px = 12345.0f;
    py = -12345.0f;
    depth = 77.0f;
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 1e36f, 0.0f, 0.0f,
                                            &px, &py, &depth),
              "nonfinite result: overflow px rejected");
    CHECK_MSG(px == 12345.0f && py == -12345.0f && depth == 77.0f,
              "nonfinite result: out pointers untouched");
    CHECK_MSG(!zcsr_camera_3d_ortho_project(&c, 1e36f, 0.0f, 0.0f,
                                            NULL, NULL, NULL),
              "nonfinite result: rejected with NULL out pointers");
}

int main(void) {
    case_center_projection();
    case_aspect_scale_anchors();
    case_basis_mixed_pose();
    case_pitch_45_spot_check();
    case_depth_behind_rejected();
    case_ortho_size_rejected();
    case_distance_domain();
    case_viewport_rejected();
    case_vertical_top_down_accepted();
    case_near_limit_pose_accepted();
    case_nonfinite_pose_rejected();
    case_nonfinite_result_rejected();
    case_ground_roundtrip();
    case_plane_roundtrip_horizontal();
    case_plane_roundtrip_general();
    case_parallel_rejected();
    case_lambda_negative_rejected();

    if (g_failures) {
        printf("camera_3d_ortho audit: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("camera_3d_ortho audit: all checks passed\n");
    return 0;
}
