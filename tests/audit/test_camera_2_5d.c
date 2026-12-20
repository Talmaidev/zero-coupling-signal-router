/* tests/audit/test_camera_2_5d.c — acceptance audit for CAM_2_5D height-shear camera.
 *
 * Self-contained C17 translation unit: links only the real public target
 * zcsr_camera_2_5d (no 2D header, no shared formula). Covers the §5.2
 * documented numeric anchor, known-height inverse, ground inverse, fixed-height
 * forward/inverse roundtrip, pitch out-of-domain rejection / k stability, the
 * k = 0 type boundary, View fields, and the fail-closed rejection rules (p <= 0,
 * viewport <= 0, NaN/Inf inputs, k < 0 or non-finite).
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names the
 * case and the invariant that broke.
 */
#include "zcsr/camera_2_5d.h"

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

/* §5.2 anchor: W=800, H=600, p=2, centre (100, 200), k=0.5, point (50,300,10).
 *   u = 50-100 = -50, v = 300-200 - 0.5*10 = 95
 *   sx = 400 + 2*(-50) = 300
 *   sy = 300 + 2*95 = 490
 */
static void anchor_numeric(void) {
    zcsr_camera_2_5d c;
    float px = -1.0f, py = -1.0f;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "anchor: init accepted");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px(&c, 50.0f, 300.0f, 10.0f, &px, &py),
              "anchor: forward accepted");
    CHECK_MSG(near_f(px, 300.0f, 1e-3f), "anchor: sx = 300");
    CHECK_MSG(near_f(py, 490.0f, 1e-3f), "anchor: sy = 490");
}

/* Known-height inverse at z = 10 reverses the subtracted k*z. */
static void inverse_at_height(void) {
    zcsr_camera_2_5d c;
    float gx = 0.0f, gy = 0.0f;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "height: init accepted");
    CHECK_MSG(zcsr_camera_2_5d_px_to_world_at_z(&c, 300.0f, 490.0f, 10.0f,
                                                 &gx, &gy),
              "height: inverse at z = 10 accepted");
    CHECK_MSG(near_f(gx, 50.0f, 1e-3f), "height: x = 50");
    CHECK_MSG(near_f(gy, 300.0f, 1e-3f), "height: y = 300 (k*z restored)");
}

/* Ground inverse z = 0 does not recover the height: the point projected at
 * z = 10 reads back to ground y = 295, not 300. */
static void inverse_ground(void) {
    zcsr_camera_2_5d c;
    float gx = 0.0f, gy = 0.0f;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "ground: init accepted");
    CHECK_MSG(zcsr_camera_2_5d_px_to_world_ground(&c, 300.0f, 490.0f,
                                                   &gx, &gy),
              "ground: ground inverse accepted");
    CHECK_MSG(near_f(gx, 50.0f, 1e-3f), "ground: x = 50");
    CHECK_MSG(near_f(gy, 295.0f, 1e-3f), "ground: y = 295 (height not recovered)");
}

/* Forward then known-height inverse at the same z returns the original point. */
static void roundtrip_at_z(void) {
    zcsr_camera_2_5d c;
    static const float wx[2] = {80.0f, -40.0f};
    static const float wy[2] = {120.0f, 60.0f};
    static const float wz[2] = {5.0f, 12.0f};
    int i;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "roundtrip: init accepted");
    for (i = 0; i < 2; ++i) {
        float px = 0.0f, py = 0.0f, gx = 0.0f, gy = 0.0f;
        CHECK_MSG(zcsr_camera_2_5d_world_to_px(&c, wx[i], wy[i], wz[i],
                                               &px, &py),
                  "roundtrip: forward accepted");
        CHECK_MSG(zcsr_camera_2_5d_px_to_world_at_z(&c, px, py, wz[i],
                                                     &gx, &gy),
                  "roundtrip: inverse at z accepted");
        CHECK_MSG(near_f(gx, wx[i], 1e-3f), "roundtrip: x returns");
        CHECK_MSG(near_f(gy, wy[i], 1e-3f), "roundtrip: y returns");
    }
}

/* Pitch <-> k = cot(theta): 90 -> k 0, 45 -> k 1, 63.4 -> k 0.5, 20 -> k cot20. */
static void pitch_conversion(void) {
    zcsr_camera_2_5d c;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "pitch: init accepted");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 45.0f), "pitch: 45 accepted");
    CHECK_MSG(near_f(c.height_shear, 1.0f, 1e-3f), "pitch: 45 -> k = 1");
    CHECK_MSG(near_f(zcsr_camera_2_5d_get_pitch_deg(&c), 45.0f, 1e-2f),
              "pitch: read back 45");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 63.4f), "pitch: 63.4 accepted");
    CHECK_MSG(near_f(c.height_shear, 0.5f, 1e-2f), "pitch: 63.4 -> k ≈ 0.5");
    CHECK_MSG(near_f(zcsr_camera_2_5d_get_pitch_deg(&c), 63.4f, 0.1f),
              "pitch: read back ≈ 63.4");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 90.0f), "pitch: 90 accepted");
    CHECK_MSG(near_f(c.height_shear, 0.0f, 1e-6f), "pitch: 90 -> k = 0");
    CHECK_MSG(near_f(zcsr_camera_2_5d_get_pitch_deg(&c), 90.0f, 1e-2f),
              "pitch: read back 90");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 20.0f), "pitch: 20 accepted");
    CHECK_MSG(near_f(c.height_shear, 2.74748f, 1e-3f), "pitch: 20 -> k ≈ 2.747");
    CHECK_MSG(near_f(zcsr_camera_2_5d_get_pitch_deg(&c), 20.0f, 1e-2f),
              "pitch: read back 20");
}

/* Pitch domain (0°, 90°]: out-of-domain finite pitch and non-finite input are
 * rejected without touching the stored state; there is no convenience clamp. */
static void pitch_reject_out_of_domain(void) {
    zcsr_camera_2_5d c, snap;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "pitch: init accepted");
    snap = c;

    /* Above 90 rejected: previous k (0.5) preserved, not clamped to 90. */
    CHECK_MSG(!zcsr_camera_2_5d_set_pitch_deg(&c, 100.0f), "pitch: 100 rejected");
    CHECK_MSG(near_f(c.height_shear, 0.5f, 1e-6f), "pitch: 100 keeps k = 0.5");

    /* Below/equal 0 rejected: previous k preserved, not clamped to 20. */
    CHECK_MSG(!zcsr_camera_2_5d_set_pitch_deg(&c, -5.0f), "pitch: -5 rejected");
    CHECK_MSG(near_f(c.height_shear, 0.5f, 1e-6f), "pitch: -5 keeps k = 0.5");
    CHECK_MSG(!zcsr_camera_2_5d_set_pitch_deg(&c, 0.0f), "pitch: 0 rejected");

    /* Non-finite rejected: keep the previous state, untouched. */
    CHECK_MSG(!zcsr_camera_2_5d_set_pitch_deg(&c, NAN), "pitch: NaN rejected");
    CHECK_MSG(c.height_shear == snap.height_shear &&
              c.center_x == snap.center_x && c.center_y == snap.center_y &&
              c.px_per_unit == snap.px_per_unit && c.view_w == snap.view_w &&
              c.view_h == snap.view_h,
              "pitch: NaN keeps previous state");
    CHECK_MSG(!zcsr_camera_2_5d_set_pitch_deg(&c, INFINITY), "pitch: Inf rejected");
    CHECK_MSG(c.height_shear == snap.height_shear, "pitch: Inf keeps previous k");
}

/* k stability across the accepted domain: cot decreases monotonically toward 0
 * as pitch grows to 90°; 20° (lower end of the old convenience range) is still
 * accepted, and the near-90 residue flattens to k = 0 without a negative k. */
static void pitch_k_stability(void) {
    zcsr_camera_2_5d c;
    float k20, k45, k63, k89, k90;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "pitch: init accepted");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 20.0f), "pitch: 20 accepted");
    k20 = c.height_shear;
    CHECK_MSG(near_f(k20, 2.74748f, 1e-3f), "pitch: 20 -> k ≈ 2.747");
    CHECK_MSG(k20 >= 0.0f, "pitch: 20 k non-negative");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 45.0f), "pitch: 45 accepted");
    k45 = c.height_shear;
    CHECK_MSG(near_f(k45, 1.0f, 1e-3f), "pitch: 45 -> k = 1");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 63.4f), "pitch: 63.4 accepted");
    k63 = c.height_shear;
    CHECK_MSG(near_f(k63, 0.5f, 1e-2f), "pitch: 63.4 -> k ≈ 0.5");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 89.9f), "pitch: 89.9 accepted");
    k89 = c.height_shear;
    CHECK_MSG(k89 >= 0.0f, "pitch: 89.9 k non-negative");

    CHECK_MSG(zcsr_camera_2_5d_set_pitch_deg(&c, 90.0f), "pitch: 90 accepted");
    k90 = c.height_shear;
    CHECK_MSG(near_f(k90, 0.0f, 1e-6f), "pitch: 90 -> k = 0");

    /* cot decreases: 20 > 45 > 63.4 > 89.9 > 90 = 0. */
    CHECK_MSG(k20 > k45 && k45 > k63 && k63 > k89 && k89 >= k90,
              "pitch: k monotonically decreases toward 0");
}

/* k = 0 still belongs to the 2.5D type boundary: a ground point maps and
 * reads back consistently; the camera is not converted to the 2D type. */
static void k_zero_boundary(void) {
    zcsr_camera_2_5d c;
    float px = 0.0f, py = 0.0f, gx = 0.0f, gy = 0.0f, hx = 0.0f, hy = 0.0f;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.0f),
              "k0: init with k = 0 accepted");

    /* Ground point (50, 300) projects like the 2D similarity at k = 0. */
    CHECK_MSG(zcsr_camera_2_5d_world_to_px(&c, 50.0f, 300.0f, 0.0f, &px, &py),
              "k0: forward ground accepted");
    CHECK_MSG(near_f(px, 300.0f, 1e-3f), "k0: sx = 300");
    CHECK_MSG(near_f(py, 500.0f, 1e-3f), "k0: sy = 500");

    CHECK_MSG(zcsr_camera_2_5d_px_to_world_ground(&c, px, py, &gx, &gy),
              "k0: ground inverse accepted");
    CHECK_MSG(near_f(gx, 50.0f, 1e-3f), "k0: ground x returns");
    CHECK_MSG(near_f(gy, 300.0f, 1e-3f), "k0: ground y returns");

    /* At k = 0 the known-height inverse adds nothing; it agrees with ground. */
    CHECK_MSG(zcsr_camera_2_5d_px_to_world_at_z(&c, px, py, 5.0f, &hx, &hy),
              "k0: known-height inverse accepted");
    CHECK_MSG(near_f(hx, 50.0f, 1e-3f), "k0: height x returns");
    CHECK_MSG(near_f(hy, 300.0f, 1e-3f), "k0: height y returns");
}

/* Own shear View fields: centre, p, k, pixel half extents W/2, H/2. */
static void view_fields(void) {
    zcsr_camera_2_5d c;
    zcsr_camera_2_5d_view v;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "view: init accepted");
    CHECK_MSG(zcsr_camera_2_5d_view_make(&c, &v), "view: view_make accepted");
    CHECK_MSG(near_f(v.center_x, 100.0f, 1e-6f), "view: center_x");
    CHECK_MSG(near_f(v.center_y, 200.0f, 1e-6f), "view: center_y");
    CHECK_MSG(near_f(v.px_per_unit, 2.0f, 1e-6f), "view: px_per_unit");
    CHECK_MSG(near_f(v.height_shear, 0.5f, 1e-6f), "view: height_shear");
    CHECK_MSG(near_f(v.half_width_px, 400.0f, 1e-6f), "view: half_width_px = W/2");
    CHECK_MSG(near_f(v.half_height_px, 300.0f, 1e-6f), "view: half_height_px = H/2");
}

/* Invalid init / state rejected and keep the previous valid state. */
static void rejection_init(void) {
    zcsr_camera_2_5d c, snap;

    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "reject: valid seed init");
    snap = c;

    /* k < 0 / non-finite. */
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, -1.0f),
              "reject: k < 0 rejected");
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, NAN),
              "reject: k = NaN rejected");
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, INFINITY),
              "reject: k = Inf rejected");

    /* p <= 0 / non-finite. */
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 0.0f, 0.5f),
              "reject: p = 0 rejected");
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, -2.0f, 0.5f),
              "reject: p < 0 rejected");

    /* Viewport <= 0 / non-finite centre. */
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 0, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "reject: W = 0 rejected");
    CHECK_MSG(!zcsr_camera_2_5d_init(&c, 800, 600, NAN, 200.0f, 2.0f, 0.5f),
              "reject: center_x NaN rejected");

    CHECK_MSG(c.center_x == snap.center_x && c.center_y == snap.center_y &&
              c.px_per_unit == snap.px_per_unit &&
              c.height_shear == snap.height_shear &&
              c.view_w == snap.view_w && c.view_h == snap.view_h,
              "reject: previous valid state preserved");
}

/* Mutating setters reject invalid input without writing state. */
static void rejection_setters(void) {
    zcsr_camera_2_5d c, snap;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "reject: valid seed init");
    snap = c;

    CHECK_MSG(!zcsr_camera_2_5d_set_viewport(&c, 0, 600), "reject: viewport W = 0");
    CHECK_MSG(!zcsr_camera_2_5d_set_viewport(&c, 800, -1), "reject: viewport H < 0");
    CHECK_MSG(c.view_w == snap.view_w && c.view_h == snap.view_h,
              "reject: viewport preserved");

    CHECK_MSG(!zcsr_camera_2_5d_move_to(&c, NAN, 1.0f), "reject: move_to NaN x");
    CHECK_MSG(!zcsr_camera_2_5d_move_to(&c, 1.0f, INFINITY), "reject: move_to Inf y");
    CHECK_MSG(c.center_x == snap.center_x && c.center_y == snap.center_y,
              "reject: centre preserved");
}

/* Forward/inverse reject non-finite input and leave sentinel outputs alone. */
static void rejection_queries(void) {
    zcsr_camera_2_5d c;
    float px = 123.0f, py = 456.0f, gx = 789.0f, gy = 321.0f;

    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "reject: valid seed init");

    CHECK_MSG(!zcsr_camera_2_5d_world_to_px(&c, 50.0f, 300.0f, NAN, &px, &py),
              "reject: forward NaN z");
    CHECK_MSG(px == 123.0f && py == 456.0f, "reject: forward outputs untouched");
    CHECK_MSG(!zcsr_camera_2_5d_world_to_px(&c, INFINITY, 300.0f, 10.0f, &px, &py),
              "reject: forward Inf x");
    CHECK_MSG(px == 123.0f && py == 456.0f, "reject: forward outputs untouched");

    CHECK_MSG(!zcsr_camera_2_5d_px_to_world_at_z(&c, 300.0f, 490.0f, INFINITY,
                                                 &gx, &gy),
              "reject: inverse-at-z Inf height");
    CHECK_MSG(gx == 789.0f && gy == 321.0f, "reject: inverse outputs untouched");
    CHECK_MSG(!zcsr_camera_2_5d_px_to_world_ground(&c, 300.0f, NAN, &gx, &gy),
              "reject: ground inverse NaN py");
    CHECK_MSG(gx == 789.0f && gy == 321.0f, "reject: inverse outputs untouched");
}

/* NULL out pointers are allowed on success; view_make rejects invalid state. */
static void null_out_and_invalid_view(void) {
    zcsr_camera_2_5d c;
    zcsr_camera_2_5d_view v;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "null: valid seed init");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px(&c, 50.0f, 300.0f, 10.0f, NULL, NULL),
              "null: forward with NULL outs");
    CHECK_MSG(zcsr_camera_2_5d_px_to_world_at_z(&c, 300.0f, 490.0f, 10.0f,
                                                NULL, NULL),
              "null: inverse-at-z with NULL outs");
    CHECK_MSG(zcsr_camera_2_5d_px_to_world_ground(&c, 300.0f, 490.0f,
                                                  NULL, NULL),
              "null: ground inverse with NULL outs");

    /* Corrupt the stored state; view_make must fail closed. */
    c.height_shear = -0.25f;
    CHECK_MSG(!zcsr_camera_2_5d_view_make(&c, &v), "invalid: view_make rejects k < 0");
    c.height_shear = 0.5f;
    c.view_w = 0;
    CHECK_MSG(!zcsr_camera_2_5d_view_make(&c, &v), "invalid: view_make rejects W = 0");
}

/* World length -> pixel length is the isotropic p scale (no shear factor);
 * invalid, negative, non-finite or overflowing inputs fail closed to 0. */
static void pixel_size(void) {
    zcsr_camera_2_5d c;
    zcsr_camera_2_5d bad;
    CHECK_MSG(zcsr_camera_2_5d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f, 0.5f),
              "size: init accepted");
    CHECK_MSG(near_f(zcsr_camera_2_5d_world_to_px_size(&c, 3.5f), 7.0f, 1e-3f),
              "size: 3.5 world units = 7 px");
    CHECK_MSG(near_f(zcsr_camera_2_5d_world_to_px_size(&c, 0.0f), 0.0f, 1e-3f),
              "size: zero world size = zero px");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(&c, -1.0f) == 0.0f,
              "size: negative world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(&c, NAN) == 0.0f,
              "size: NaN world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(&c, INFINITY) == 0.0f,
              "size: +Inf world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(&c, 3.0e38f) == 0.0f,
              "size: overflowing scaled result fails closed to 0");
    bad = c;
    bad.px_per_unit = 0.0f;
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(&bad, 1.0f) == 0.0f,
              "size: invalid camera returns 0");
    CHECK_MSG(zcsr_camera_2_5d_world_to_px_size(NULL, 1.0f) == 0.0f,
              "size: NULL camera returns 0");
}

int main(void) {
    anchor_numeric();
    inverse_at_height();
    inverse_ground();
    roundtrip_at_z();
    pitch_conversion();
    pitch_reject_out_of_domain();
    pitch_k_stability();
    k_zero_boundary();
    pixel_size();
    view_fields();
    rejection_init();
    rejection_setters();
    rejection_queries();
    null_out_and_invalid_view();

    if (g_failures) {
        printf("camera_2_5d audit: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("camera_2_5d audit: all checks passed\n");
    return 0;
}
