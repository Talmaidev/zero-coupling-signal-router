/* tests/audit/test_camera_2d.c — acceptance audit for CAM_2D 2D similarity camera.
 *
 * Self-contained C17 translation unit: links only the real public target
 * zcsr_camera_2d (no 2.5D header, no shared formula). Covers the §5.1
 * documented numeric anchor, forward/inverse roundtrip, pixel size, View
 * fields, and the fail-closed rejection rules (p <= 0, viewport <= 0,
 * NaN/Inf inputs, invalid state).
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names the
 * case and the invariant that broke.
 */
#include "zcsr/camera_2d.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>

static int g_failures = 0;

#define CHECK_MSG(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); ++g_failures; } \
} while (0)

static bool near_f(float a, float b, float eps) { return fabsf(a - b) <= eps; }

/* §5.1 anchor: W=800, H=600, p=2, centre (100, 200), world (50, 300).
 *   sx = 400 + 2*(50-100) = 300
 *   sy = 300 + 2*(300-200) = 500
 */
static void anchor_numeric(void) {
    zcsr_camera_2d c;
    float px = -1.0f, py = -1.0f;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "anchor: init accepted");
    CHECK_MSG(zcsr_camera_2d_world_to_px(&c, 50.0f, 300.0f, &px, &py),
              "anchor: forward accepted");
    CHECK_MSG(near_f(px, 300.0f, 1e-3f), "anchor: sx = 300");
    CHECK_MSG(near_f(py, 500.0f, 1e-3f), "anchor: sy = 500");
}

/* Forward then unique ground inverse must return the original world point. */
static void roundtrip(void) {
    zcsr_camera_2d c;
    static const float wx[3] = {-20.0f, 130.0f, 0.0f};
    static const float wy[3] = {80.0f, -40.0f, 200.0f};
    int i;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "roundtrip: init accepted");
    for (i = 0; i < 3; ++i) {
        float px = 0.0f, py = 0.0f, gx = 0.0f, gy = 0.0f;
        CHECK_MSG(zcsr_camera_2d_world_to_px(&c, wx[i], wy[i], &px, &py),
                  "roundtrip: forward accepted");
        CHECK_MSG(zcsr_camera_2d_px_to_world(&c, px, py, &gx, &gy),
                  "roundtrip: inverse accepted");
        CHECK_MSG(near_f(gx, wx[i], 1e-3f), "roundtrip: x returns");
        CHECK_MSG(near_f(gy, wy[i], 1e-3f), "roundtrip: y returns");
    }
}

/* World length -> pixel length scales by p; invalid, negative, non-finite or
 * overflowing inputs fail closed to 0. */
static void pixel_size(void) {
    zcsr_camera_2d c;
    zcsr_camera_2d bad;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "size: init accepted");
    CHECK_MSG(near_f(zcsr_camera_2d_world_to_px_size(&c, 3.5f), 7.0f, 1e-3f),
              "size: 3.5 world units = 7 px");
    CHECK_MSG(near_f(zcsr_camera_2d_world_to_px_size(&c, 0.0f), 0.0f, 1e-3f),
              "size: zero world size = zero px");
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(&c, -1.0f) == 0.0f,
              "size: negative world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(&c, NAN) == 0.0f,
              "size: NaN world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(&c, INFINITY) == 0.0f,
              "size: +Inf world size fails closed to 0");
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(&c, 3.0e38f) == 0.0f,
              "size: overflowing scaled result fails closed to 0");
    bad = c;
    bad.px_per_unit = 0.0f;
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(&bad, 1.0f) == 0.0f,
              "size: invalid camera returns 0");
    CHECK_MSG(zcsr_camera_2d_world_to_px_size(NULL, 1.0f) == 0.0f,
              "size: NULL camera returns 0");
}

/* Own View fields: centre, p, pixel half extents W/2, H/2. */
static void view_fields(void) {
    zcsr_camera_2d c;
    zcsr_camera_2d_view v;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "view: init accepted");
    CHECK_MSG(zcsr_camera_2d_view_make(&c, &v), "view: view_make accepted");
    CHECK_MSG(near_f(v.center_x, 100.0f, 1e-6f), "view: center_x");
    CHECK_MSG(near_f(v.center_y, 200.0f, 1e-6f), "view: center_y");
    CHECK_MSG(near_f(v.px_per_unit, 2.0f, 1e-6f), "view: px_per_unit");
    CHECK_MSG(near_f(v.half_width_px, 400.0f, 1e-6f), "view: half_width_px = W/2");
    CHECK_MSG(near_f(v.half_height_px, 300.0f, 1e-6f), "view: half_height_px = H/2");
}

/* Invalid init / setters are rejected and keep the previous valid state. */
static void rejection_init(void) {
    zcsr_camera_2d c, snap;

    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "reject: valid seed init");
    snap = c;

    /* p <= 0 / non-finite. */
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 0.0f),
              "reject: p = 0 rejected");
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, -3.0f),
              "reject: p < 0 rejected");
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, NAN),
              "reject: p = NaN rejected");
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, INFINITY),
              "reject: p = Inf rejected");

    /* Viewport <= 0. */
    CHECK_MSG(!zcsr_camera_2d_init(&c, 0, 600, 100.0f, 200.0f, 2.0f),
              "reject: W = 0 rejected");
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, -1, 100.0f, 200.0f, 2.0f),
              "reject: H < 0 rejected");

    /* Non-finite centre. */
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, NAN, 200.0f, 2.0f),
              "reject: center_x NaN rejected");
    CHECK_MSG(!zcsr_camera_2d_init(&c, 800, 600, 100.0f, INFINITY, 2.0f),
              "reject: center_y Inf rejected");

    CHECK_MSG(c.center_x == snap.center_x && c.center_y == snap.center_y &&
              c.px_per_unit == snap.px_per_unit && c.view_w == snap.view_w &&
              c.view_h == snap.view_h,
              "reject: previous valid state preserved");
}

/* Mutating setters reject invalid input without writing state. */
static void rejection_setters(void) {
    zcsr_camera_2d c, snap;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "reject: valid seed init");
    snap = c;

    CHECK_MSG(!zcsr_camera_2d_set_zoom(&c, 0.0f), "reject: set_zoom p = 0");
    CHECK_MSG(!zcsr_camera_2d_set_zoom(&c, -2.0f), "reject: set_zoom p < 0");
    CHECK_MSG(!zcsr_camera_2d_set_zoom(&c, NAN), "reject: set_zoom NaN");
    CHECK_MSG(c.px_per_unit == snap.px_per_unit, "reject: zoom preserved");

    CHECK_MSG(!zcsr_camera_2d_set_viewport(&c, 0, 600), "reject: viewport W = 0");
    CHECK_MSG(!zcsr_camera_2d_set_viewport(&c, 800, 0), "reject: viewport H = 0");
    CHECK_MSG(c.view_w == snap.view_w && c.view_h == snap.view_h,
              "reject: viewport preserved");

    CHECK_MSG(!zcsr_camera_2d_move_to(&c, NAN, 1.0f), "reject: move_to NaN x");
    CHECK_MSG(!zcsr_camera_2d_move_to(&c, 1.0f, INFINITY), "reject: move_to Inf y");
    CHECK_MSG(c.center_x == snap.center_x && c.center_y == snap.center_y,
              "reject: centre preserved");
}

/* Forward/inverse reject non-finite input and leave sentinel outputs alone. */
static void rejection_queries(void) {
    zcsr_camera_2d c;
    float px = 123.0f, py = 456.0f, gx = 789.0f, gy = 321.0f;

    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "reject: valid seed init");

    CHECK_MSG(!zcsr_camera_2d_world_to_px(&c, NAN, 300.0f, &px, &py),
              "reject: forward NaN x");
    CHECK_MSG(px == 123.0f && py == 456.0f, "reject: forward outputs untouched");
    CHECK_MSG(!zcsr_camera_2d_world_to_px(&c, 50.0f, INFINITY, &px, &py),
              "reject: forward Inf y");
    CHECK_MSG(px == 123.0f && py == 456.0f, "reject: forward outputs untouched");

    CHECK_MSG(!zcsr_camera_2d_px_to_world(&c, INFINITY, 300.0f, &gx, &gy),
              "reject: inverse NaN/Inf px");
    CHECK_MSG(gx == 789.0f && gy == 321.0f, "reject: inverse outputs untouched");
    CHECK_MSG(!zcsr_camera_2d_px_to_world(&c, 300.0f, NAN, &gx, &gy),
              "reject: inverse NaN py");
    CHECK_MSG(gx == 789.0f && gy == 321.0f, "reject: inverse outputs untouched");
}

/* NULL out pointers are allowed on success; view_make rejects invalid state. */
static void null_out_and_invalid_view(void) {
    zcsr_camera_2d c;
    zcsr_camera_2d_view v;
    CHECK_MSG(zcsr_camera_2d_init(&c, 800, 600, 100.0f, 200.0f, 2.0f),
              "null: valid seed init");
    CHECK_MSG(zcsr_camera_2d_world_to_px(&c, 50.0f, 300.0f, NULL, NULL),
              "null: forward with NULL outs");
    CHECK_MSG(zcsr_camera_2d_px_to_world(&c, 300.0f, 500.0f, NULL, NULL),
              "null: inverse with NULL outs");

    /* Corrupt the stored state; view_make must fail closed. */
    c.px_per_unit = 0.0f;
    CHECK_MSG(!zcsr_camera_2d_view_make(&c, &v), "invalid: view_make rejects p = 0");
    c.view_w = 0;
    CHECK_MSG(!zcsr_camera_2d_view_make(&c, &v), "invalid: view_make rejects W = 0");
}

int main(void) {
    anchor_numeric();
    roundtrip();
    pixel_size();
    view_fields();
    rejection_init();
    rejection_setters();
    rejection_queries();
    null_out_and_invalid_view();

    if (g_failures) {
        printf("camera_2d audit: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("camera_2d audit: all checks passed\n");
    return 0;
}
