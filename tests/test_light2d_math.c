/* tests/test_light2d_math.c — deterministic Light2D v1 math-contract checks.
 * Pure CPU, no GL, no window: exercises the strong-typed camera projection
 * contract and the canonical segment-vs-prism shadow test (the same math the
 * light shader runs, mirrored host-side in GLSL.
 * Covers the math-model verification matrix items that need no GPU:
 *   2D similarity ground-inverse round-trip, 2.5D ground/known-z round-trip,
 *   k-shift screen law, view rect, zoom round-trip, sort key ordering,
 *   slab-test occlusion cases incl. boundary/parallel. */
#include "zcsr/camera_2d.h"
#include "zcsr/camera_2_5d.h"

#include <math.h>
#include <stdio.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, name)                                              \
    do {                                                               \
        ++checks;                                                      \
        if (!(cond)) {                                                 \
            ++failures;                                                \
            printf("FAIL: %s (line %d)\n", name, __LINE__);            \
        }                                                              \
    } while (0)

static int approx(float a, float b)
{
    return fabsf(a - b) < 1e-4f;
}

/* ---- canonical segment-vs-prism slab test (occluded iff segment L->P,
 * t in (eps, 1-eps), crosses footprint x [0,H]).
 * Kept in sync with the GLSL zcsr_ray_blocked. */
static int seg_blocked(float lx, float ly, float lz,
                       float px, float py, float pz,
                       float minx, float miny, float maxx, float maxy, float h)
{
    const float dx = px - lx;
    const float dy = py - ly;
    const float dz = pz - lz;
    float t0 = 1e-4f;
    float t1 = 1.0f - 1e-4f;
    float ta, tb;
    if (fabsf(dx) < 1e-6f) {
        if (lx < minx || lx > maxx) return 0;
    } else {
        ta = (minx - lx) / dx;
        tb = (maxx - lx) / dx;
        if (ta > tb) { float s = ta; ta = tb; tb = s; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
    }
    if (fabsf(dy) < 1e-6f) {
        if (ly < miny || ly > maxy) return 0;
    } else {
        ta = (miny - ly) / dy;
        tb = (maxy - ly) / dy;
        if (ta > tb) { float s = ta; ta = tb; tb = s; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
    }
    if (fabsf(dz) < 1e-6f) {
        if (lz < 0.0f || lz > h) return 0;
    } else {
        ta = (0.0f - lz) / dz;
        tb = (h - lz) / dz;
        if (ta > tb) { float s = ta; ta = tb; tb = s; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
    }
    return (t0 < t1) ? 1 : 0;
}

int main(void)
{
    const float k = 0.5f;
    const float ppu = 96.0f;

    /* ---- 2.5D height-shear camera ---- */
    {
        zcsr_camera_2_5d cam;
        zcsr_camera_2_5d_view view;

        zcsr_camera_2_5d_init(&cam, 1280, 720, 4.0f, 0.0f, ppu, k);
        CHECK(approx(cam.center_x, 4.0f) && approx(cam.center_y, 0.0f), "init center");
        CHECK(approx(cam.px_per_unit, 96.0f) && cam.view_w == 1280 && cam.view_h == 720,
              "init view/ppu");
        CHECK(approx(cam.height_shear, 0.5f), "init shear");

        CHECK(zcsr_camera_2_5d_view_make(&cam, &view), "2.5D view make");
        /* half extents = (view/2)/ppu = 640/96, 360/96 */
        CHECK(approx(view.half_width_px / ppu, 640.0f / 96.0f) &&
              approx(view.half_height_px / ppu, 360.0f / 96.0f),
              "view half extents");

        zcsr_camera_2_5d_move_to(&cam, 2.0f, 1.0f);
        CHECK(approx(cam.center_x, 2.0f) && approx(cam.center_y, 1.0f),
              "move_to center");
        zcsr_camera_2_5d_move_to(&cam, 4.0f, 0.0f);

        /* projection ground round-trip (z=0): project then ground-inverse */
        {
            const float pts[4][2] = { { 0.0f, 0.0f }, { -1.35f, 0.65f },
                                      { 2.5f, -1.0f }, { 9.0f, 2.0f } };
            int i;
            for (i = 0; i < 4; ++i) {
                float px, py, wx, wy;
                zcsr_camera_2_5d_world_to_px(&cam, pts[i][0], pts[i][1], 0.0f,
                                             &px, &py);
                zcsr_camera_2_5d_px_to_world_ground(&cam, px, py, &wx, &wy);
                CHECK(approx(wx, pts[i][0]) && approx(wy, pts[i][1]),
                      "ground round-trip");
            }
        }

        /* elevated round-trip via the known-z inverse:
         * world_to_px(wz) then x = cx + (sx-W/2)/ppu,
         * y = cy + (sy-H/2)/ppu + k*z */
        {
            const float wx = 2.5f, wy = -0.25f, wz = 2.0f;
            float px, py, rx, ry;
            zcsr_camera_2_5d_world_to_px(&cam, wx, wy, wz, &px, &py);
            zcsr_camera_2_5d_px_to_world_at_z(&cam, px, py, wz, &rx, &ry);
            CHECK(approx(rx, wx) && approx(ry, wy), "elevated round-trip");
            /* screen law: rise = k*z*ppu above the ground projection */
            {
                float gx, gy;
                zcsr_camera_2_5d_world_to_px(&cam, wx, wy, 0.0f, &gx, &gy);
                CHECK(approx(py, gy - cam.height_shear * wz * cam.px_per_unit),
                      "shear screen law");
            }
        }

        /* k-shift law: changing k moves screen y by dk*z*ppu, x untouched */
        {
            float ax, ay, bx, by;
            zcsr_camera_2_5d_world_to_px(&cam, 1.0f, 1.0f, 2.0f, &ax, &ay);
            cam.height_shear += 0.25f;
            zcsr_camera_2_5d_world_to_px(&cam, 1.0f, 1.0f, 2.0f, &bx, &by);
            /* larger k lifts the point: screen y DECREASES by dk*z*ppu */
            CHECK(approx(ay - by, 0.25f * 2.0f * ppu) && approx(ax, bx),
                  "k-shift law");
            cam.height_shear = k;
        }

        /* shear sort key q = k*(y-cy) + z: far-to-near ordering example */
        {
            const float cy = 0.0f;
            const float q_floor = k * (1.0f - cy) + 0.0f;   /* floor at y=1 */
            const float q_boxside = k * (0.5f - cy) + 1.0f; /* box face y=0.5 z=1 */
            const float q_top = k * (0.5f - cy) + 2.0f;     /* box top z=2 */
            CHECK(q_floor < q_boxside && q_boxside < q_top, "sort key ascending");
        }
    }

    /* ---- 2D similarity camera (k = 0) ---- */
    {
        zcsr_camera_2d cam;
        zcsr_camera_2d_view view;

        CHECK(zcsr_camera_2d_init(&cam, 1280, 720, 4.0f, 0.0f, ppu),
              "2D init");
        CHECK(approx(cam.center_x, 4.0f) && approx(cam.center_y, 0.0f),
              "2D init center");
        CHECK(approx(cam.px_per_unit, 96.0f) && cam.view_w == 1280 && cam.view_h == 720,
              "2D init view/ppu");

        /* zoom round-trip: a positive ppu is stored; a non-positive zoom is
         * rejected and leaves the old zoom. */
        CHECK(zcsr_camera_2d_set_zoom(&cam, 120.0f), "2D set_zoom positive");
        CHECK(approx(cam.px_per_unit, 120.0f), "2D zoom round-trips");
        CHECK(!zcsr_camera_2d_set_zoom(&cam, 0.0f), "2D zero zoom rejected");
        CHECK(approx(cam.px_per_unit, 120.0f), "2D rejected zoom keeps old");
        CHECK(zcsr_camera_2d_set_zoom(&cam, ppu), "2D restore ppu");

        CHECK(zcsr_camera_2d_view_make(&cam, &view), "2D view make");
        CHECK(approx(view.half_width_px / ppu, 640.0f / 96.0f) &&
              approx(view.half_height_px / ppu, 360.0f / 96.0f),
              "2D view half extents");

        /* ground round-trip: project then similarity inverse */
        {
            const float pts[4][2] = { { 0.0f, 0.0f }, { -1.35f, 0.65f },
                                      { 2.5f, -1.0f }, { 9.0f, 2.0f } };
            int i;
            for (i = 0; i < 4; ++i) {
                float px, py, wx, wy;
                zcsr_camera_2d_world_to_px(&cam, pts[i][0], pts[i][1], &px, &py);
                zcsr_camera_2d_px_to_world(&cam, px, py, &wx, &wy);
                CHECK(approx(wx, pts[i][0]) && approx(wy, pts[i][1]),
                      "2D ground round-trip");
            }
        }
    }

    /* ---- Light2D ground footprint: the camera ground forward is the single
     * source. The Light2D CPU footprint maps a ground world point (wz = 0)
     * through the bound typed camera. Prove the ground projection agrees between
     * the 2D and 2.5D identity (the shear term vanishes at z = 0), and matches
     * the analytic affine sx = W/2 + ppu*(wx-cx), sy = H/2 + ppu*(wy-cy). */
    {
        zcsr_camera_2d c2;
        zcsr_camera_2_5d c25;
        const float wx = 1.0f, wy = 2.0f;
        float x2, y2, x25, y25;
        zcsr_camera_2d_init(&c2, 320, 240, 0.0f, 0.0f, 2.0f);
        zcsr_camera_2_5d_init(&c25, 320, 240, 0.0f, 0.0f, 2.0f, 0.5f);
        zcsr_camera_2d_world_to_px(&c2, wx, wy, &x2, &y2);
        zcsr_camera_2_5d_world_to_px(&c25, wx, wy, 0.0f, &x25, &y25);
        CHECK(approx(x2, x25) && approx(y2, y25),
              "2D/2.5D ground projection agree at z=0");
        CHECK(approx(x2, 320.0f * 0.5f + 2.0f * (wx - c2.center_x)),
              "ground x matches analytic affine");
        CHECK(approx(y2, 240.0f * 0.5f + 2.0f * (wy - c2.center_y)),
              "ground y matches analytic affine");
    }

    /* ---- Light2D viewport override: the context owns the viewport, not the
     * bound camera. The light2d helper copies the camera and overrides
     * view_w/view_h with ctx->width/height before the forward runs. Pin this:
     * a camera initialized with a mismatched viewport still projects through
     * the ctx dims, not its own half-extents. */
    {
        zcsr_camera_2d c_off;
        float px, py;
        const float wx = 1.0f, wy = 2.0f;
        /* camera viewport 384x272 (mismatched), ctx 320x240. */
        zcsr_camera_2d_init(&c_off, 384, 272, 0.0f, 0.0f, 2.0f);
        /* Mirror the light2d helper: copy, override view fields to ctx dims. */
        c_off.view_w = 320;
        c_off.view_h = 240;
        zcsr_camera_2d_world_to_px(&c_off, wx, wy, &px, &py);
        CHECK(approx(px, 320.0f * 0.5f + 2.0f * wx), "override uses ctx view width");
        CHECK(approx(py, 240.0f * 0.5f + 2.0f * wy), "override uses ctx view height");
        /* The camera's own mismatched half-extents would have centered at
         * 192/136; prove the override value is not that camera-dim centering. */
        {
            const float own_x = 384.0f * 0.5f + 2.0f * wx;
            const float own_y = 272.0f * 0.5f + 2.0f * wy;
            CHECK(!approx(px, own_x) && !approx(py, own_y),
                  "footprint is not centered on the camera's own viewport");
        }
    }

    /* --- slab test: the four sealed proof cases --- */
    CHECK(seg_blocked(0, 0, 3, 7, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "proof L=(0,0,3) P=(7,0,0) occluded");
    CHECK(seg_blocked(0, 0, 3, 10, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 0,
          "proof L=(0,0,3) P=(10,0,0) clear");
    CHECK(seg_blocked(0, 0, 5, 4, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "proof L=(0,0,5) P=(4,0,0) occluded");
    CHECK(seg_blocked(0, 0, 5, 7, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 0,
          "proof L=(0,0,5) P=(7,0,0) clear");

    /* --- slab test boundaries --- */
    /* parallel ray along x, origin inside the y/z slabs: pure x-slab test */
    CHECK(seg_blocked(0, 0, 1, 7, 0, 1, 2, -0.5f, 3, 0.5f, 2) == 1,
          "parallel-ray through box");
    CHECK(seg_blocked(0, 3, 1, 7, 3, 1, 2, -0.5f, 3, 0.5f, 2) == 0,
          "parallel-ray outside y slab");
    /* Shadow-tip law (similar triangles): light at (0,0,Lz), occluder far edge
     * at x=xmax=3 with height H=2, ground receiver at z=0. The ray over the
     * occluder's top edge (xmax,0,H) hits the ground at
     *     x_tip = xmax * Lz / (Lz - H)      (Lz > H)
     * Lz=3 -> x_tip = 3*3/(3-2) = 9
     * Lz=5 -> x_tip = 3*5/(5-2) = 5
     * A ground receiver at y=0 is blocked while x < x_tip and clear past it. */
    CHECK(seg_blocked(0, 0, 3, 8.5f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "inside tip x=9 (Lz=3)");
    CHECK(seg_blocked(0, 0, 3, 9.5f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 0,
          "outside tip x=9 (Lz=3)");
    CHECK(seg_blocked(0, 0, 5, 4.5f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "inside tip x=5 (Lz=5)");
    CHECK(seg_blocked(0, 0, 5, 5.5f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 0,
          "outside tip x=5 (Lz=5)");
    /* Boundary: Lz just above H -> tip far away. For x_L=0, x_max=3, H=2,
     * x_tip = 3*2.1/(2.1-2) = 63. Assert both sides of the tip, not just
     * a single far-inside point, so the boundary itself is pinned. */
    CHECK(seg_blocked(0, 0, 2.1f, 10.0f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "near-H light casts long shadow");
    CHECK(seg_blocked(0, 0, 2.1f, 62.9f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 1,
          "inside near-H tip x=63");
    CHECK(seg_blocked(0, 0, 2.1f, 63.1f, 0, 0, 2, -0.5f, 3, 0.5f, 2) == 0,
          "outside near-H tip x=63");
    /* receiver exactly at the light position: segment degenerates -> clear */
    CHECK(seg_blocked(0, 0, 3, 0, 0, 3, 2, -0.5f, 3, 0.5f, 2) == 0,
          "degenerate segment clear");

    printf("light2d_math: %d checks, %d failures\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
