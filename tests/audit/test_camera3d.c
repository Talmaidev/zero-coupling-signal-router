/* tests/audit/test_camera3d.c — acceptance audit for CAM_3D_PERSP
 * (look_at / project / inverse pick / billboard / boundaries).
 *
 * Self-contained C17 translation unit: links only the real public target
 * zcsr_camera_3d_persp. Covers the A–K look-at matrix cases from
 * docs/CAMERA_MATH_MODEL.md §4.2, the §5.4 off-axis projection anchor, basis
 * orthogonality, the Project / screen_to_ground roundtrip, and the regression
 * semantics (center projection, depth scaling, behind camera, pitch, ground
 * pick, billboard).
 *
 * Coordinate convention (per camera_3d_persp.h): Y-up, ground y = 0, x
 * lateral, z ground depth; yaw = 0 looks toward -Z. Screen origin top-left,
 * y down.
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names the
 * case and the invariant that broke.
 */
#include "zcsr/camera_3d_persp.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_failures = 0;

#define CHECK_MSG(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); ++g_failures; } \
} while (0)

static bool near_f(float a, float b, float eps) { return fabsf(a - b) <= eps; }

/* ------------------------------------------------------------------ */
/* Basis rebuild from stored yaw/pitch (§4.2 formulas).               */
/*   R = ( cos psi,            0, -sin psi )                            */
/*   U = ( -sin psi sin theta, cos theta, -cos psi sin theta )        */
/*   F = ( -sin psi cos theta, -sin theta, -cos psi cos theta )       */
/* ------------------------------------------------------------------ */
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

/* Spec projection from the rebuilt basis (§5.4), top-left origin, y-down. */
static void spec_project(const zcsr_camera_3d_persp* c,
                         float wx, float wy, float wz,
                         float* out_px, float* out_py, float* out_depth) {
    float R[3], U[3], F[3];
    float dx, dy, dz, xv, yv, zv, depth, q;
    basis(c, R, U, F);
    dx = wx - c->eye_x;
    dy = wy - c->eye_y;
    dz = wz - c->eye_z;
    xv = R[0] * dx + R[1] * dy + R[2] * dz;
    yv = U[0] * dx + U[1] * dy + U[2] * dz;
    zv = -(F[0] * dx + F[1] * dy + F[2] * dz);
    depth = -zv;
    q = 1.0f / tanf((float)M_PI / 180.0f * c->fov_y_deg * 0.5f);
    *out_px = (float)c->view_w * 0.5f + (xv * q / depth) * (float)c->view_h * 0.5f;
    *out_py = (float)c->view_h * 0.5f - (yv * q / depth) * (float)c->view_h * 0.5f;
    *out_depth = depth;
}

/* |R|=|U|=|F|≈1, pairwise dots ≈ 0, every component finite. */
static void check_basis_invariants(const zcsr_camera_3d_persp* c, const char* tag) {
    float R[3], U[3], F[3];
    double nR, nU, nF, RU, RF, UF;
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
    (void)tag;
}

/* project must agree with the basis-derived spec projection. */
static void check_project_matches_basis(const zcsr_camera_3d_persp* c,
                                        float x, float y, float z,
                                        const char* tag) {
    float px, py, dep, spx, spy, sdep;
    CHECK_MSG(zcsr_camera_3d_persp_project(c, x, y, z, &px, &py, &dep),
              "project: accepted");
    spec_project(c, x, y, z, &spx, &spy, &sdep);
    CHECK_MSG(near_f(px, spx, 1e-3f), "project: px matches basis projection");
    CHECK_MSG(near_f(py, spy, 1e-3f), "project: py matches basis projection");
    CHECK_MSG(near_f(dep, sdep, 1e-3f), "project: depth matches basis projection");
    (void)tag;
}

static void init_cam(zcsr_camera_3d_persp* c, float ex, float ey, float ez) {
    zcsr_camera_3d_persp_init(c, 1920, 1080, ex, ey, ez, 0.0f, 0.0f, 60.0f);
}

/* ------------------------- LookAt matrix A–K ------------------------ */

/* A: ordinary forward pose. Target on -Z from the origin -> yaw 0, pitch 0. */
static void case_A_ordinary_forward(void) {
    zcsr_camera_3d_persp c;
    float px, py, dep;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 0.0f, -10.0f),
              "A: look_at accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "A: yaw ≈ 0");
    CHECK_MSG(near_f(c.pitch_deg, 0.0f, 1e-2f), "A: pitch ≈ 0");
    check_basis_invariants(&c, "A");

    /* Target projects to screen centre; depth positive. */
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f, &px, &py, &dep),
              "A: project target");
    CHECK_MSG(near_f(px, 960.0f, 0.02f), "A: target at centre x");
    CHECK_MSG(near_f(py, 540.0f, 0.02f), "A: target at centre y");
    CHECK_MSG(near_f(dep, 10.0f, 0.02f), "A: target depth = 10");

    /* §5.4 off-axis anchor: P_view = (1,1,-10) -> (1053.53, 446.47). */
    check_project_matches_basis(&c, 1.0f, 1.0f, -10.0f, "A");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 1.0f, 1.0f, -10.0f, &px, &py, &dep),
              "A: project anchor point");
    CHECK_MSG(near_f(px, 1053.53f, 0.02f), "A: anchor x ≈ 1053.53");
    CHECK_MSG(near_f(py, 446.47f, 0.02f), "A: anchor y ≈ 446.47");
}

/* B: F = +Y (looking up). pitch = -π/2, previous valid yaw retained. */
static void case_B_up_keeps_yaw(void) {
    zcsr_camera_3d_persp c;
    float yaw_before, yaw_after;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    /* Establish a non-zero valid yaw first. */
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 0.0f, -10.0f),
              "B: seed look_at accepted");
    yaw_before = c.yaw_deg;
    CHECK_MSG(!near_f(yaw_before, 0.0f, 1e-2f), "B: seed yaw non-zero");

    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 10.0f, 0.0f),
              "B: look up accepted");
    yaw_after = c.yaw_deg;
    CHECK_MSG(near_f(yaw_after, yaw_before, 1e-2f), "B: yaw retained");
    CHECK_MSG(near_f(c.pitch_deg, -90.0f, 1e-2f), "B: pitch ≈ -π/2");
    check_basis_invariants(&c, "B");
}

/* C: F = -Y (looking down). pitch = +π/2, previous valid yaw retained. */
static void case_C_down_keeps_yaw(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 0.0f, -10.0f),
              "C: seed look_at accepted");
    {
        float yaw_before = c.yaw_deg;
        CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, -10.0f, 0.0f),
                  "C: look down accepted");
        CHECK_MSG(near_f(c.yaw_deg, yaw_before, 1e-2f), "C: yaw retained");
    }
    CHECK_MSG(near_f(c.pitch_deg, 90.0f, 1e-2f), "C: pitch ≈ +π/2");
    check_basis_invariants(&c, "C");
}

/* D: horizontal component < 1e-4 -> yaw retained, pitch ≈ -π/2. */
static void case_D_nearly_vertical_keeps_yaw(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 0.0f, -10.0f),
              "D: seed look_at accepted");
    {
        float yaw_before = c.yaw_deg;
        /* F ≈ (5e-5, 1, 0): h ≈ 5e-5 < 1e-4. */
        CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.00005f, 1.0f, 0.0f),
                  "D: near-vertical accepted");
        CHECK_MSG(near_f(c.yaw_deg, yaw_before, 1e-2f), "D: yaw retained");
    }
    CHECK_MSG(near_f(c.pitch_deg, -90.0f, 1e-2f), "D: pitch ≈ -π/2");
    check_basis_invariants(&c, "D");
}

/* E: horizontal component > 1e-4 -> yaw recomputed from the forward vector. */
static void case_E_horizontal_recompute_yaw(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    /* F = (1,0,-1)/√2: yaw = atan2(-1/√2, 1/√2) = -π/4. */
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 0.0f, -1.0f),
              "E: look_at accepted");
    CHECK_MSG(near_f(c.yaw_deg, -45.0f, 1e-2f), "E: yaw ≈ -45°");
    CHECK_MSG(near_f(c.pitch_deg, 0.0f, 1e-2f), "E: pitch ≈ 0");
    check_basis_invariants(&c, "E");
    check_project_matches_basis(&c, 0.5f, 0.0f, -0.5f, "E");
}

/* F: first vertical pose after init (yaw = 0) keeps yaw = 0. */
static void case_F_first_vertical_yaw_zero(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 10.0f, 0.0f),
              "F: look up accepted");
    CHECK_MSG(near_f(c.yaw_deg, 0.0f, 1e-2f), "F: first vertical yaw = 0");
    CHECK_MSG(near_f(c.pitch_deg, -90.0f, 1e-2f), "F: pitch ≈ -π/2");
    check_basis_invariants(&c, "F");
}

/* G: Eye = Target -> rejected, every old field preserved. */
static void case_G_eye_equals_target(void) {
    zcsr_camera_3d_persp c, snapshot;
    init_cam(&c, 3.0f, 4.0f, 5.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 2.0f, -1.0f),
              "G: seed look_at accepted");
    snapshot = c;
    CHECK_MSG(!zcsr_camera_3d_persp_look_at(&c, c.eye_x, c.eye_y, c.eye_z),
              "G: Eye=Target rejected");
    CHECK_MSG(c.eye_x == snapshot.eye_x && c.eye_y == snapshot.eye_y &&
              c.eye_z == snapshot.eye_z, "G: eye preserved");
    CHECK_MSG(c.yaw_deg == snapshot.yaw_deg, "G: yaw preserved");
    CHECK_MSG(c.pitch_deg == snapshot.pitch_deg, "G: pitch preserved");
    CHECK_MSG(c.fov_y_deg == snapshot.fov_y_deg &&
              c.near_z == snapshot.near_z && c.far_z == snapshot.far_z &&
              c.view_w == snapshot.view_w && c.view_h == snapshot.view_h,
              "G: remaining fields preserved");
}

/* H: NaN Eye / Inf Target -> rejected, pose kept, no NaN written. */
static void case_H_nonfinite_input(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 2.0f, -3.0f),
              "H: seed look_at accepted");
    {
        float yaw_before = c.yaw_deg, pitch_before = c.pitch_deg;
        /* NaN eye component. */
        c.eye_x = NAN;
        CHECK_MSG(!zcsr_camera_3d_persp_look_at(&c, 0.0f, 0.0f, -10.0f),
                  "H: NaN eye rejected");
        CHECK_MSG(near_f(c.yaw_deg, yaw_before, 1e-6f), "H: yaw preserved");
        CHECK_MSG(near_f(c.pitch_deg, pitch_before, 1e-6f), "H: pitch preserved");
        c.eye_x = 0.0f;
        /* Inf target component. */
        CHECK_MSG(!zcsr_camera_3d_persp_look_at(&c, INFINITY, 0.0f, -10.0f),
                  "H: Inf target rejected");
        CHECK_MSG(near_f(c.yaw_deg, yaw_before, 1e-6f), "H: yaw preserved");
        CHECK_MSG(near_f(c.pitch_deg, pitch_before, 1e-6f), "H: pitch preserved");
    }
    CHECK_MSG(isfinite(c.yaw_deg) && isfinite(c.pitch_deg),
              "H: stored angles finite");
}

/* I: after a vertical pose, recovering to a horizontal direction recomputes yaw. */
static void case_I_recover_from_vertical(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, 0.0f, 0.0f, 0.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 0.0f, 10.0f, 0.0f),
              "I: vertical accepted");
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 1.0f, 0.0f, -1.0f),
              "I: recover accepted");
    CHECK_MSG(near_f(c.yaw_deg, -45.0f, 1e-2f), "I: yaw recomputed ≈ -45°");
    CHECK_MSG(near_f(c.pitch_deg, 0.0f, 1e-2f), "I: pitch ≈ 0");
    check_basis_invariants(&c, "I");
    check_project_matches_basis(&c, 1.0f, 0.0f, -1.0f, "I");
}

/* J: repeated identical input is stable (bitwise-equal pose and projection). */
static void case_J_repeat_stable(void) {
    zcsr_camera_3d_persp c;
    float px1, py1, dep1, px2, py2, dep2, px3, py3, dep3;
    init_cam(&c, 2.0f, -3.0f, 7.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 3.0f, 2.0f, -5.0f),
              "J: first look_at accepted");
    {
        float yaw1 = c.yaw_deg, pitch1 = c.pitch_deg;
        CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 3.0f, 2.0f, -5.0f),
                  "J: second look_at accepted");
        CHECK_MSG(c.yaw_deg == yaw1 && c.pitch_deg == pitch1,
                  "J: angles repeat bitwise");
        CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 3.0f, 2.0f, -5.0f),
                  "J: third look_at accepted");
        CHECK_MSG(c.yaw_deg == yaw1 && c.pitch_deg == pitch1,
                  "J: angles repeat bitwise");
    }
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 4.0f, 1.0f, -6.0f, &px1, &py1, &dep1),
              "J: project 1");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 4.0f, 1.0f, -6.0f, &px2, &py2, &dep2),
              "J: project 2");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 4.0f, 1.0f, -6.0f, &px3, &py3, &dep3),
              "J: project 3");
    CHECK_MSG(px1 == px2 && py1 == py2 && dep1 == dep2, "J: projection repeats");
    CHECK_MSG(px1 == px3 && py1 == py3 && dep1 == dep3, "J: projection repeats");
}

/* K: basis invariants are covered on every valid pose above; this case also
 * checks a slanted direction end to end (norm, orthogonality, finite). */
static void case_K_invariants_slanted(void) {
    zcsr_camera_3d_persp c;
    init_cam(&c, -5.0f, 2.0f, 3.0f);
    CHECK_MSG(zcsr_camera_3d_persp_look_at(&c, 2.0f, -1.0f, -4.0f),
              "K: look_at accepted");
    check_basis_invariants(&c, "K");
    check_project_matches_basis(&c, 2.0f, -1.0f, -4.0f, "K");
}

/* ----------------------- Pre-existing regression ------------------- */

static void regress_center_projection(void) {
    zcsr_camera_3d_persp c;
    float px = -1.0f, py = -1.0f, depth = -1.0f;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 0, 0, 0, 0, 60);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, -10.0f, &px, &py, &depth),
              "regress: centre project accepted");
    CHECK_MSG(near_f(px, 400.0f, 0.01f), "regress: centre x");
    CHECK_MSG(near_f(py, 300.0f, 0.01f), "regress: centre y");
    CHECK_MSG(near_f(depth, 10.0f, 0.01f), "regress: centre depth");
}

static void regress_depth_scaling(void) {
    zcsr_camera_3d_persp c;
    float px1 = 0.0f, px2 = 0.0f, d1 = 0.0f, d2 = 0.0f;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 0, 0, 0, 0, 60);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 1.0f, 0.0f, -5.0f, &px1, NULL, &d1),
              "regress: project near");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 1.0f, 0.0f, -20.0f, &px2, NULL, &d2),
              "regress: project far");
    CHECK_MSG(px1 > px2, "regress: near offset larger");
    {
        float w1 = 0.0f, w2 = 0.0f;
        CHECK_MSG(zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -5.0f, 1.0f, 1.0f,
                                                NULL, NULL, &w1, NULL),
                  "regress: billboard near");
        CHECK_MSG(zcsr_camera_3d_persp_billboard(&c, 0.0f, 0.0f, -20.0f, 1.0f, 1.0f,
                                                NULL, NULL, &w2, NULL),
                  "regress: billboard far");
        CHECK_MSG(w1 > w2 * 3.0f, "regress: near billboard > 3x far");
    }
}

static void regress_behind(void) {
    zcsr_camera_3d_persp c;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 0, 0, 0, 0, 60);
    CHECK_MSG(!zcsr_camera_3d_persp_project(&c, 0.0f, 0.0f, 10.0f, NULL, NULL, NULL),
              "regress: behind camera rejected");
}

static void regress_pitch_down(void) {
    zcsr_camera_3d_persp c;
    float px = 0.0f, py = 0.0f;
    float rad = 45.0f * (float)M_PI / 180.0f;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 0, 0, 0, 45, 60);
    {
        float ay = -sinf(rad) * 10.0f;
        float az = -cosf(rad) * 10.0f;
        CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, ay, az, &px, &py, NULL),
                  "regress: pitch forward project");
        CHECK_MSG(near_f(px, 400.0f, 0.5f), "regress: pitch forward centre x");
        CHECK_MSG(near_f(py, 300.0f, 0.5f), "regress: pitch forward centre y");
    }
    c.pitch_deg = 70.0f;
    rad = 70.0f * (float)M_PI / 180.0f;
    {
        float ay = -sinf(rad) * 10.0f;
        float az = -cosf(rad) * 10.0f;
        CHECK_MSG(zcsr_camera_3d_persp_project(&c, 0.0f, ay, az, &px, &py, NULL),
                  "regress: steeper pitch forward project");
        CHECK_MSG(near_f(px, 400.0f, 0.5f), "regress: steeper pitch centre x");
        CHECK_MSG(near_f(py, 300.0f, 0.5f), "regress: steeper pitch centre y");
    }
}

static void regress_ground_roundtrip(void) {
    zcsr_camera_3d_persp c;
    float px, py, depth, gx, gz;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 20, 0, 0, 60, 60);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, 5.0f, 0.0f, 3.0f, &px, &py, &depth),
              "regress: ground project 1");
    CHECK_MSG(zcsr_camera_3d_persp_screen_to_ground(&c, px, py, &gx, &gz),
              "regress: ground invert 1");
    CHECK_MSG(near_f(gx, 5.0f, 0.05f), "regress: ground roundtrip x 1");
    CHECK_MSG(near_f(gz, 3.0f, 0.05f), "regress: ground roundtrip z 1");

    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 20, 0, 35, 55, 55);
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, -4.0f, 0.0f, -2.0f, &px, &py, &depth),
              "regress: ground project 2");
    CHECK_MSG(zcsr_camera_3d_persp_screen_to_ground(&c, px, py, &gx, &gz),
              "regress: ground invert 2");
    CHECK_MSG(near_f(gx, -4.0f, 0.05f), "regress: ground roundtrip x 2");
    CHECK_MSG(near_f(gz, -2.0f, 0.05f), "regress: ground roundtrip z 2");
}

static void regress_ground_up_miss(void) {
    zcsr_camera_3d_persp c;
    float gx = 0.0f, gz = 0.0f;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 10, 0, 0, -5, 60);
    CHECK_MSG(!zcsr_camera_3d_persp_screen_to_ground(&c, 400.0f, 300.0f, &gx, &gz),
              "regress: upward ray misses");
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 10, 0, 0, 0, 60);
    CHECK_MSG(!zcsr_camera_3d_persp_screen_to_ground(&c, 400.0f, 300.0f, &gx, &gz),
              "regress: horizontal ray misses");
}

static void regress_ground_low_pitch_hit(void) {
    zcsr_camera_3d_persp c;
    float px = 0.0f, py = 0.0f, depth = 0.0f, gx = 0.0f, gz = 0.0f;
    zcsr_camera_3d_persp_init(&c, 800, 600, 0, 10, 0, 0, 1, 60);
    CHECK_MSG(zcsr_camera_3d_persp_screen_to_ground(&c, 400.0f, 300.0f, &gx, &gz),
              "regress: low-pitch hit accepted");
    CHECK_MSG(isfinite(gx) && isfinite(gz), "regress: hit finite");
    CHECK_MSG(gz < -500.0f, "regress: low-pitch hit lands far");
    CHECK_MSG(zcsr_camera_3d_persp_project(&c, gx, 0.0f, gz, &px, &py, &depth),
              "regress: hit project back");
    CHECK_MSG(near_f(px, 400.0f, 0.5f), "regress: hit roundtrip x");
    CHECK_MSG(near_f(py, 300.0f, 0.5f), "regress: hit roundtrip y");
}

int main(void) {
    case_A_ordinary_forward();
    case_B_up_keeps_yaw();
    case_C_down_keeps_yaw();
    case_D_nearly_vertical_keeps_yaw();
    case_E_horizontal_recompute_yaw();
    case_F_first_vertical_yaw_zero();
    case_G_eye_equals_target();
    case_H_nonfinite_input();
    case_I_recover_from_vertical();
    case_J_repeat_stable();
    case_K_invariants_slanted();

    regress_center_projection();
    regress_depth_scaling();
    regress_behind();
    regress_pitch_down();
    regress_ground_roundtrip();
    regress_ground_up_miss();
    regress_ground_low_pitch_hit();

    if (g_failures) {
        printf("camera3d audit: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("camera3d audit: all checks passed\n");
    return 0;
}
