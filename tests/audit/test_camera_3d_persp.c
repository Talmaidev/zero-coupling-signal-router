/* tests/audit/test_camera_3d_persp.c — acceptance audit for CAM_3D_PERSP.
 *
 * Self-contained C17 translation unit against the real public header
 * zcsr/camera_3d_persp.h. Covers: the §5.4 off-axis anchor, center
 * projection, yaw/pitch formulas, LookAt ordinary / +/-Y parallel / near
 * vertical / Eye=Target state preservation / first vertical yaw=0 / recover
 * from vertical, near/far rejection, illegal fov rejection, billboard size
 * scaling with depth, px_per_unit, ground and general-plane picking
 * roundtrips, and parallel / backward rejection.
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names
 * the case and the invariant that broke.
 */
#include "zcsr/camera_3d_persp.h"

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

/* Basis rebuilt from stored yaw/pitch (§4.2 formulas, R x U = -F). */
static void basis(const zcsr_camera_3d_persp* c,
                  float R[3], float U[3], float F[3]) {
    double psi = c->yaw_deg * M_PI / 180.0;
    double theta = c->pitch_deg * M_PI / 180.0;
    double cp = cos(theta), sp = sin(theta);
    double cy = cos(psi), sy = sin(psi);
    R[0] = (float)cy; R[1] = 0.0f;       R[2] = (float)(-sy);
    U[0] = (float)(-sy * sp); U[1] = (float)cp; U[2] = (float)(-cy * sp);
    F[0] = (float)(-sy * cp); F[1] = (float)(-sp); F[2] = (float)(-cy * cp);
}

static void check_basis_invariants(const zcsr_camera_3d_persp* c,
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

/* ------------------------- projection anchors ------------------------ */

static void case_off_axis_anchor(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    /* W=1920, H=1080, fov_y=60, eye=0, yaw=pitch=0, P_view=(1,1,-10). */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 1.0f, 1.0f, -10.0f,
                                           &px, &py, &depth),
              "anchor: off-axis point accepted");
    CHECK_MSG(near_f(px, 1053.53f, 0.02f), "anchor: px ≈ 1053.53");
    CHECK_MSG(near_f(py, 446.47f, 0.02f), "anchor: py ≈ 446.47");
    CHECK_MSG(near_f(depth, 10.0f, 1e-3f), "anchor: depth = 10");
}

static void case_center_projection(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f,
                                           &px, &py, &depth),
              "center: target accepted");
    CHECK_MSG(near_f(px, 960.0f, 1e-3f), "center: px = W/2");
    CHECK_MSG(near_f(py, 540.0f, 1e-3f), "center: py = H/2");
    CHECK_MSG(near_f(depth, 10.0f, 1e-3f), "center: depth = 10");
}

/* ------------------------- LookAt matrix ---------------------------- */

static void case_look_at_ordinary(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 10.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 0.0f, 0.0f),
              "look-at: ordinary pose accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "look-at: yaw ≈ 0");
    CHECK_MSG(near_f(c.pitch_deg, 0.0f, 1e-2f), "look-at: pitch ≈ 0");
    check_basis_invariants(&c, "ordinary");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, 0.0f,
                                           &px, &py, &depth),
              "look-at: target projects");
    CHECK_MSG(near_f(px, 960.0f, 1e-2f), "look-at: target at screen center x");
    CHECK_MSG(near_f(py, 540.0f, 1e-2f), "look-at: target at screen center y");
}

static void case_look_at_up_parallel(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 1.0f, 0.0f),
              "look-at: +Y parallel accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "look-at: +Y keeps yaw = 0");
    CHECK_MSG(near_f(c.pitch_deg, -90.0f, 1e-2f), "look-at: +Y pitch = -90");
    check_basis_invariants(&c, "+Y");
}

static void case_look_at_down_parallel(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, -1.0f, 0.0f),
              "look-at: -Y parallel accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "look-at: -Y keeps yaw = 0");
    CHECK_MSG(near_f(c.pitch_deg, 90.0f, 1e-2f), "look-at: -Y pitch = +90");
    check_basis_invariants(&c, "-Y");
}

static void case_look_at_near_vertical(void) {
    zcsr_camera_3d_persp c;
    /* Horizontal offset 1e-3 gives h ≈ 1e-3 > 1e-4: non-vertical branch. */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              1e-3f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 0.0f, 0.0f),
              "look-at: near-vertical accepted");
    CHECK_MSG(isfinite(c.yaw_deg) && isfinite(c.pitch_deg),
              "look-at: near-vertical angles finite");
    check_basis_invariants(&c, "near-vertical");
}

static void case_look_at_first_vertical_yaw_zero(void) {
    zcsr_camera_3d_persp c;
    /* Fresh camera, first pose straight up: yaw must stay 0. */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 1.0f, 0.0f),
              "look-at: first vertical accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "look-at: first vertical yaw = 0");
}

static void case_look_at_eye_equals_target_keeps_state(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              1.0f, 2.0f, 3.0f,
                              15.0f, 10.0f, 60.0f);
    CHECK_MSG(!zcsr_camera_3d_persp_look_at(&c, 1.0f, 2.0f, 3.0f),
              "look-at: Eye=Target rejected");
    CHECK_MSG(near_f(c.yaw_deg, 15.0f, 1e-3f), "look-at: old yaw preserved");
    CHECK_MSG(near_f(c.pitch_deg, 10.0f, 1e-3f), "look-at: old pitch preserved");
}

static void case_look_at_recover_from_vertical(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 1.0f, 0.0f),
              "recover: vertical pose accepted");
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 0.0f, -10.0f),
              "recover: non-vertical pose accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "recover: yaw recomputed ≈ 0");
    CHECK_MSG(near_f(c.pitch_deg, 0.0f, 1e-2f), "recover: pitch recomputed ≈ 0");
    check_basis_invariants(&c, "recover");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f,
                                           &px, &py, &depth),
              "recover: target projects");
    CHECK_MSG(near_f(px, 960.0f, 1e-2f), "recover: target center x");
    CHECK_MSG(near_f(py, 540.0f, 1e-2f), "recover: target center y");
}

/* ------------------------- failure domain ---------------------------- */

static void case_clip_rejection(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);

    /* Inside default [0.1, 10000]. */
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f,
                                           &px, &py, &depth),
              "clip: in-range point accepted");

    /* Depth <= near. */
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -0.05f,
                                             &px, &py, &depth),
              "clip: depth <= near rejected");

    /* Depth > far. */
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -20000.0f,
                                             &px, &py, &depth),
              "clip: depth > far rejected");

    /* set_clip: invalid ranges leave state untouched. */
    CHECK_MSG(!zcsr_camera_3d_persp_set_clip(&c, 0.0f, 10.0f),
              "clip: near <= 0 rejected");
    CHECK_MSG(!zcsr_camera_3d_persp_set_clip(&c, 5.0f, 5.0f),
              "clip: far <= near rejected");
    CHECK_MSG(!zcsr_camera_3d_persp_set_clip(&c, -1.0f, 10.0f),
              "clip: negative near rejected");
    CHECK_MSG(near_f(c.near_z, 0.1f, 1e-6f), "clip: near preserved after reject");
    CHECK_MSG(near_f(c.far_z, 10000.0f, 1e-3f), "clip: far preserved after reject");
    CHECK_MSG(zcsr_camera_3d_persp_set_clip(&c, 1.0f, 500.0f),
              "clip: valid range accepted");
    CHECK_MSG(near_f(c.near_z, 1.0f, 1e-6f), "clip: near updated");
    CHECK_MSG(near_f(c.far_z, 500.0f, 1e-6f), "clip: far updated");

    /* Half-open clip interval endpoints: depth == near rejected,
     * depth == far accepted. Eye at origin, pitch/yaw 0, looks toward -Z:
     * point z = -d projects to depth = d. */
    CHECK_MSG(zcsr_camera_3d_persp_set_clip(&c, 1.0f, 10.0f),
              "clip: endpoint range accepted");
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -1.0f,
                                             &px, &py, &depth),
              "clip: depth == near rejected");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f,
                                            &px, &py, &depth),
              "clip: depth == far accepted");
    CHECK_MSG(near_f(depth, 10.0f, 1e-5f), "clip: far-end depth preserved");
}

static void case_fov_rejection(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_view v, sentinel;
    /* 1e-45f is > 0 and < 180 but its half-angle underflows to zero radians,
     * so q = 1/tan(0) would be +Inf: must fail closed, not accept. */
    float bad_fovs[5] = { 0.0f, 180.0f, 200.0f, -10.0f, 1e-45f };
    int i;
    for (i = 0; i < 5; ++i) {
        zcsr_camera_3d_persp_init(&c, 1920, 1080,
                                  0.0f, 0.0f, 0.0f,
                                  0.0f, 0.0f, bad_fovs[i]);
        CHECK_MSG(!zcsr_camera_3d_persp_view_make(&c, &v),
                  "fov: illegal fov rejected");
    }
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 1e-45f);
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_persp_view_make(&c, &v),
              "fov: tiny positive fov with non-finite q rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "fov: tiny positive fov leaves out_view untouched");
}

static void case_nonfinite_result_rejected(void) {
    zcsr_camera_3d_persp c;
    float px = 12345.0f, py = -12345.0f, depth = 77.0f;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    /* Finite input, finite camera, finite depth, but the pixel x product
     * overflows float. Contract: false and all out pointers untouched. */
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 1e36f, 0.0f, -1.0f,
                                           &px, &py, &depth),
              "nonfinite result: overflow px rejected");
    CHECK_MSG(px == 12345.0f && py == -12345.0f && depth == 77.0f,
              "nonfinite result: out pointers untouched");
    /* The same coordinate through NULL-safe out pointers still rejects. */
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 1e36f, 0.0f, -1.0f,
                                           NULL, NULL, NULL),
              "nonfinite result: rejected with NULL out pointers");
}

/* ------------------------- degeneracy / vertical pose ----------------- */

/* Stored pitch = +/-90: F = (0,∓1,0) is parallel to U_ref = (0,1,0), so
 * |F x U_ref| ~ 0. Per the FINAL RULE the previous yaw is retained and the
 * closed-form R/U stay finite, unit and orthogonal; view_make must still
 * succeed and produce no NaN/Inf. */
static void case_vertical_stored_pitch_accepted(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_view v;
    /* Near-vertical boundary: 89.9, 89.999, +90, -90 all succeed with a
     * finite, unit, orthogonal basis. */
    const float boundary_pitch[4] = { 89.9f, 89.999f, 90.0f, -90.0f };
    int i;
    for (i = 0; i < 4; ++i) {
        zcsr_camera_3d_persp_init(&c, 1920, 1080,
                                  0.0f, 0.0f, 0.0f,
                                  0.0f, boundary_pitch[i], 60.0f);
        CHECK_MSG(zcsr_camera_3d_persp_view_make(&c, &v),
                  "vertical: boundary view made");
        check_basis_invariants(&c, "vertical");
        CHECK_MSG(isfinite(v.q) && isfinite(v.half_h),
                  "vertical: q/half_h finite");
    }
    CHECK_MSG(near_f(v.forward_y, 1.0f, 1e-5f), "vertical: f_y = +1");

    /* Extreme full-turn yaw (720°) + 45° pitch: closed form still valid. */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              720.0f, 45.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_view_make(&c, &v),
              "extreme: 720 yaw view made");
    check_basis_invariants(&c, "extreme");
    CHECK_MSG(isfinite(v.q) && isfinite(v.half_h), "extreme: q/half_h finite");
}

static void case_nonfinite_pose_rejected(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_view v, sentinel;

    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);

    c.pitch_deg = NAN;
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_persp_view_make(&c, &v),
              "nonfinite: NaN pitch rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite: NaN pitch leaves out untouched");

    c.pitch_deg = 0.0f;
    c.eye_x = INFINITY;
    memset(&v, 0xA5, sizeof(v));
    memset(&sentinel, 0xA5, sizeof(sentinel));
    CHECK_MSG(!zcsr_camera_3d_persp_view_make(&c, &v),
              "nonfinite: Inf eye rejected");
    CHECK_MSG(memcmp(&v, &sentinel, sizeof(v)) == 0,
              "nonfinite: Inf eye leaves out untouched");
}

/* ------------------------- billboard / px per unit ------------------- */

static void case_billboard_scales_with_depth(void) {
    zcsr_camera_3d_persp c;
    float x1, y1, w1, h1, x2, y2, w2, h2;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -5.0f,
                                             2.0f, 1.0f,
                                             &x1, &y1, &w1, &h1),
              "billboard: depth 5 accepted");
    CHECK_MSG(zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -10.0f,
                                             2.0f, 1.0f,
                                             &x2, &y2, &w2, &h2),
              "billboard: depth 10 accepted");
    CHECK_MSG(near_f(w1 / w2, 2.0f, 1e-3f), "billboard: width halves over doubled depth");
    CHECK_MSG(near_f(h1 / h2, 2.0f, 1e-3f), "billboard: height halves over doubled depth");
    CHECK_MSG(w1 > 0.0f && h1 > 0.0f, "billboard: size positive");
}

static void case_billboard_nonfinite_rejected(void) {
    zcsr_camera_3d_persp c;
    float bx = 12345.0f, by = -12345.0f, bw = 77.0f, bh = -88.0f;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    /* world_w = 1e38 overflows the pixel size even at finite depth: the
     * derived billboard must be rejected, and every out pointer untouched. */
    CHECK_MSG(!zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -10.0f,
                                             1e38f, 1e38f,
                                             &bx, &by, &bw, &bh),
              "billboard: overflow world size rejected");
    CHECK_MSG(bx == 12345.0f && by == -12345.0f &&
              bw == 77.0f && bh == -88.0f,
              "billboard: overflow leaves out pointers untouched");

    /* NaN world size must be rejected too, outs untouched. */
    bx = 12345.0f; by = -12345.0f; bw = 77.0f; bh = -88.0f;
    CHECK_MSG(!zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -10.0f,
                                             NAN, 1.0f,
                                             &bx, &by, &bw, &bh),
              "billboard: NaN world width rejected");
    CHECK_MSG(bx == 12345.0f && by == -12345.0f &&
              bw == 77.0f && bh == -88.0f,
              "billboard: NaN leaves out pointers untouched");
}

static void case_px_per_unit(void) {
    zcsr_camera_3d_persp c;
    float expected;
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 0.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    /* half_h = 540, q = 1/tan30 = 1.7320508, depth = 10. */
    expected = 540.0f * 1.7320508f / 10.0f;
    CHECK_MSG(near_f(zcsr_camera_3d_persp_px_per_unit(&c, 10.0f),
                     expected, 1e-3f),
              "px_per_unit: value at depth 10");
    CHECK_MSG(near_f(zcsr_camera_3d_persp_px_per_unit(&c, 0.05f), 0.0f, 1e-6f),
              "px_per_unit: depth <= near -> 0");
    CHECK_MSG(near_f(zcsr_camera_3d_persp_px_per_unit(&c, -5.0f), 0.0f, 1e-6f),
              "px_per_unit: negative depth -> 0");
}

/* ------------------------- picking / roundtrips ---------------------- */

static void case_ground_roundtrip(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    float gx, gz;
    /* Eye (0,8,0), looking -Z; ground point (3, 0, -10). */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 8.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 3.0f, 0.0f, -10.0f,
                                           &px, &py, &depth),
              "ground: project target point");
    CHECK_MSG(zcsr_camera_3d_persp_screen_to_ground(&c, px, py, &gx, &gz),
              "ground: invert to y=0");
    CHECK_MSG(near_f(gx, 3.0f, 1e-3f), "ground: roundtrip x");
    CHECK_MSG(near_f(gz, -10.0f, 1e-3f), "ground: roundtrip z");
}

static void case_plane_roundtrip_general(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth;
    float wx, wy, wz;
    /* Horizontal plane y = 2 through P0 = (1, 2, 3); pick (1, 2, -4). */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 8.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 1.0f, 2.0f, -4.0f,
                                           &px, &py, &depth),
              "plane: project point");
    CHECK_MSG(zcsr_camera_3d_persp_screen_to_plane(&c, px, py,
                                                   1.0f, 2.0f, 3.0f,
                                                   0.0f, 1.0f, 0.0f,
                                                   &wx, &wy, &wz),
              "plane: invert onto y=2");
    CHECK_MSG(near_f(wx, 1.0f, 1e-3f), "plane: roundtrip x");
    CHECK_MSG(near_f(wy, 2.0f, 1e-3f), "plane: roundtrip y");
    CHECK_MSG(near_f(wz, -4.0f, 1e-3f), "plane: roundtrip z");
}

static void case_parallel_and_backward_rejected(void) {
    zcsr_camera_3d_persp c;
    float gx, gz;

    /* Horizontal ray: pitch = 0 from y = 5 -> parallel to ground. */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 5.0f, 0.0f,
                              0.0f, 0.0f, 60.0f);
    CHECK_MSG(!zcsr_camera_3d_persp_screen_to_ground(&c, 960.0f, 540.0f,
                                                    &gx, &gz),
              "parallel: horizontal ray rejected");

    /* Pitch up: ray climbs away from the y=0 ground (lambda < 0). */
    zcsr_camera_3d_persp_init(&c, 1920, 1080,
                              0.0f, 5.0f, 0.0f,
                              0.0f, -20.0f, 60.0f);
    CHECK_MSG(!zcsr_camera_3d_persp_screen_to_ground(&c, 960.0f, 540.0f,
                                                    &gx, &gz),
              "backward: upward ray rejected");
}

int main(void) {
    case_off_axis_anchor();
    case_center_projection();

    case_look_at_ordinary();
    case_look_at_up_parallel();
    case_look_at_down_parallel();
    case_look_at_near_vertical();
    case_look_at_first_vertical_yaw_zero();
    case_look_at_eye_equals_target_keeps_state();
    case_look_at_recover_from_vertical();

    case_clip_rejection();
    case_fov_rejection();
    case_nonfinite_result_rejected();
    case_vertical_stored_pitch_accepted();
    case_nonfinite_pose_rejected();

    case_billboard_scales_with_depth();
    case_billboard_nonfinite_rejected();
    case_px_per_unit();

    case_ground_roundtrip();
    case_plane_roundtrip_general();
    case_parallel_and_backward_rejected();

    if (g_failures) {
        printf("camera_3d_persp audit: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("camera_3d_persp audit: all checks passed\n");
    return 0;
}
