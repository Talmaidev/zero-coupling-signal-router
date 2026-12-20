#include "zcsr/scene_submit.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(int condition, const char* what) {
    if (!condition) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

/* Double-precision analytic cot(theta) for the bridge's float k reference. */
static double ref_cot_deg(double deg) {
    const double pi = 3.14159265358979323846;
    double rad = deg * pi / 180.0;
    return cos(rad) / sin(rad);
}

/* Double-precision analytic sin(theta) for the bridge's float ppu reference. */
static double ref_sin_deg(double deg) {
    const double pi = 3.14159265358979323846;
    return sin(deg * pi / 180.0);
}

static void test_camera_adapter(void) {
    zcsr_camera_3d_ortho scene_cam;
    zcsr_camera_2_5d camera;

    memset(&scene_cam, 0, sizeof(scene_cam));
    scene_cam.target_x = 4.0f;
    scene_cam.target_y = 2.0f;
    scene_cam.target_z = 7.0f;
    scene_cam.pitch_deg = 45.0f;
    scene_cam.ortho_size = 5.0f;
    scene_cam.view_w = 1280;
    scene_cam.view_h = 720;
    check(zcsr_scene_submit_camera_2_5d(&scene_cam, &camera), "45deg camera adapts");
    /* Scheme B: p = s·sin(theta); s = view_h/(2*ortho_size) = 72. */
    check(fabsf(camera.px_per_unit - 72.0f * (float)ref_sin_deg(45.0)) < 1e-3f,
          "ppu = s * sin(pitch)");
    check(fabsf(camera.height_shear - 1.0f) < 1e-4f, "45deg shear = 1");
    check(camera.center_x == 4.0f, "center_x = target_x");
    check(fabsf(camera.center_y - 5.0f) < 1e-4f,
          "center_y = target_z - k*target_y");
    check(camera.view_w == 1280 && camera.view_h == 720, "viewport copied");

    scene_cam.yaw_deg = 30.0f;
    check(!zcsr_scene_submit_camera_2_5d(&scene_cam, &camera),
          "yaw rejected");
    scene_cam.yaw_deg = 0.0f;

    scene_cam.roll_deg = 10.0f;
    check(!zcsr_scene_submit_camera_2_5d(&scene_cam, &camera),
          "roll rejected");
    scene_cam.roll_deg = 0.0f;

    scene_cam.pitch_deg = 0.0f;
    check(!zcsr_scene_submit_camera_2_5d(&scene_cam, &camera),
          "zero pitch rejected");
}

static void make_base_ortho(zcsr_camera_3d_ortho* cam, float pitch_deg) {
    memset(cam, 0, sizeof(*cam));
    cam->target_x = 4.0f;
    cam->target_y = 2.0f;
    cam->target_z = 7.0f;
    cam->pitch_deg = pitch_deg;
    cam->distance = 20.0f;
    cam->ortho_size = 5.0f;
    cam->view_w = 1280;
    cam->view_h = 720;
}

static void check_untouched(const zcsr_camera_2_5d* camera,
                           const zcsr_camera_2_5d* sentinel,
                           const char* what) {
    check(memcmp(camera, sentinel, sizeof(*camera)) == 0, what);
}

/* Fill both the output slot and the reference sentinel with the same pattern
 * before a rejected call, so an untouched check proves the bridge wrote
 * nothing to *out on its failure path. */
static void arm_sentinel(zcsr_camera_2_5d* camera,
                         zcsr_camera_2_5d* sentinel) {
    memset(camera, 0xA5, sizeof(*camera));
    memset(sentinel, 0xA5, sizeof(*sentinel));
}

static void test_camera_adapter_pitch_bounds(void) {
    struct { float pitch; double rel_tol; } cases[] = {
        { 20.0f, 1e-4 }, { 45.0f, 1e-4 }, { 89.9f, 1e-3 },
        { 89.999f, 1e-2 }, { 89.9999f, 1e-1 }
    };
    zcsr_camera_3d_ortho cam;
    zcsr_camera_2_5d camera;
    zcsr_camera_2_5d cam25;
    size_t i;
    float k[5];

    for (i = 0; i < 5; ++i) {
        double ref;
        double err;
        make_base_ortho(&cam, cases[i].pitch);
        check(zcsr_scene_submit_camera_2_5d(&cam, &camera),
              "positive pitch adapts");
        ref = ref_cot_deg(cases[i].pitch);
        err = fabs((double)camera.height_shear - ref);
        check(err <= cases[i].rel_tol * fabs(ref),
              "shear matches analytic cot");
        /* Scheme B: p = s·sin(theta); s = view_h/(2*ortho_size) = 72. */
        check(fabsf(camera.px_per_unit - 72.0f * (float)ref_sin_deg(cases[i].pitch)) < 1e-3f,
              "ppu = s * sin(pitch)");
        check(camera.center_x == 4.0f, "center_x = target_x");
        check(camera.view_w == 1280 && camera.view_h == 720, "viewport copied");
        check(fabsf(camera.center_y -
                    (cam.target_z - camera.height_shear * cam.target_y)) < 1e-4f,
              "center_y = target_z - k*target_y");
        k[i] = camera.height_shear;
    }
    /* cot decreases as pitch grows: 20 > 45 > 89.9 > 89.999 > 89.9999 > 0. */
    check(k[0] > k[1] && k[1] > k[2] && k[2] > k[3] && k[3] > k[4] &&
          k[4] > 0.0f,
          "shear monotonically decreases toward 0");

    /* 90°: exact top-down, shear = 0, center_y = target_z. */
    make_base_ortho(&cam, 90.0f);
    check(zcsr_scene_submit_camera_2_5d(&cam, &camera), "90deg adapts");
    check(camera.height_shear == 0.0f, "90deg shear exactly 0");
    check(camera.center_y == 7.0f, "90deg center_y = target_z");

    /* Consistency with the camera-side setter at 90° and near 90°: the two
     * sides share the same near-90 cosine residue threshold, so their k values
     * agree within tolerance. */
    check(zcsr_camera_2_5d_init(&cam25, 1280, 720, 0.0f, 0.0f, 72.0f, 1.0f),
          "2.5d init");
    check(zcsr_camera_2_5d_set_pitch_deg(&cam25, 90.0f),
          "2.5d set pitch 90");
    check(cam25.height_shear == 0.0f, "camera-side 90 shear 0");
    for (i = 2; i < 5; ++i) {
        check(zcsr_camera_2_5d_set_pitch_deg(&cam25, cases[i].pitch),
              "setter accepts near-90 pitch");
        check(fabsf(cam25.height_shear - k[i]) <=
                  cases[i].rel_tol * fabsf((float)k[i]) + 1e-7f,
              "bridge and setter near-90 shear agree");
    }
}

static void test_camera_adapter_reject(void) {
    zcsr_camera_3d_ortho cam;
    zcsr_camera_2_5d camera;
    zcsr_camera_2_5d sentinel;
    size_t i;
    const float bad_pitch[] = { 0.0f, -1.0f, 90.0001f };
    const float bad_yaw[] = { 1e-3f, -30.0f };
    const float bad_roll[] = { 1e-3f, 10.0f };
    const int bad_view_w[] = { 0, -1 };
    const float bad_size[] = { 0.0f, -2.0f };

    for (i = 0; i < 3; ++i) {
        make_base_ortho(&cam, bad_pitch[i]);
        arm_sentinel(&camera, &sentinel);
        check(!zcsr_scene_submit_camera_2_5d(&cam, &camera),
              "out-of-domain pitch rejected");
        check_untouched(&camera, &sentinel, "bad pitch leaves out untouched");
    }

    make_base_ortho(&cam, 45.0f);
    cam.pitch_deg = NAN;
    arm_sentinel(&camera, &sentinel);
    check(!zcsr_scene_submit_camera_2_5d(&cam, &camera), "NaN pitch rejected");
    check_untouched(&camera, &sentinel, "NaN pitch leaves out untouched");

    make_base_ortho(&cam, 45.0f);
    cam.pitch_deg = INFINITY;
    arm_sentinel(&camera, &sentinel);
    check(!zcsr_scene_submit_camera_2_5d(&cam, &camera), "Inf pitch rejected");
    check_untouched(&camera, &sentinel, "Inf pitch leaves out untouched");

    for (i = 0; i < 2; ++i) {
        make_base_ortho(&cam, 45.0f);
        cam.yaw_deg = bad_yaw[i];
        arm_sentinel(&camera, &sentinel);
        check(!zcsr_scene_submit_camera_2_5d(&cam, &camera), "nonzero yaw rejected");
        check_untouched(&camera, &sentinel, "yaw leaves out untouched");
    }
    for (i = 0; i < 2; ++i) {
        make_base_ortho(&cam, 45.0f);
        cam.roll_deg = bad_roll[i];
        arm_sentinel(&camera, &sentinel);
        check(!zcsr_scene_submit_camera_2_5d(&cam, &camera),
              "nonzero roll rejected");
        check_untouched(&camera, &sentinel, "roll leaves out untouched");
    }

    make_base_ortho(&cam, 45.0f);
    cam.target_y = NAN;
    arm_sentinel(&camera, &sentinel);
    check(!zcsr_scene_submit_camera_2_5d(&cam, &camera), "NaN target rejected");
    check_untouched(&camera, &sentinel, "target leaves out untouched");

    make_base_ortho(&cam, 45.0f);
    arm_sentinel(&camera, &sentinel);
    check(!zcsr_scene_submit_camera_2_5d(NULL, &camera), "NULL ortho rejected");
    check_untouched(&camera, &sentinel, "NULL ortho leaves out untouched");
    check(!zcsr_scene_submit_camera_2_5d(&cam, NULL), "NULL out rejected");

    for (i = 0; i < 2; ++i) {
        make_base_ortho(&cam, 45.0f);
        cam.view_w = bad_view_w[i];
        arm_sentinel(&camera, &sentinel);
        check(!zcsr_scene_submit_camera_2_5d(&cam, &camera),
              "degenerate viewport rejected");
        check_untouched(&camera, &sentinel, "viewport leaves out untouched");
    }
    for (i = 0; i < 2; ++i) {
        make_base_ortho(&cam, 45.0f);
        cam.ortho_size = bad_size[i];
        arm_sentinel(&camera, &sentinel);
        check(!zcsr_scene_submit_camera_2_5d(&cam, &camera),
              "degenerate ortho_size rejected");
        check_untouched(&camera, &sentinel, "ortho_size leaves out untouched");
    }
}

/* M1 axis-mapping consistency: the bridged 2.5D camera and the source 3D
 * ortho camera must land the same world point on the same screen pixel under
 * (x3,y3,z3) = (x2,z2,y2). Anchor per CAMERA_MATH_MODEL.md §6.3: s = 108,
 * theta = 45°, target t2 = (0,2,3), P2 = (0,5,7); the 3D ortho vertical
 * offset is -s*y_v ≈ -76.37 px. */
static void test_bridge_m1_axis_consistency(void) {
    zcsr_camera_3d_ortho ortho;
    zcsr_camera_2_5d camera;
    float px_o = 0.0f, py_o = 0.0f, depth_o = 0.0f;
    float px_b = 0.0f, py_b = 0.0f;
    double y_v;
    double s = 108.0;
    /* P3 = (x2, z2, y2) = (0, 7, 5); target t3 = (t_x, t_z, t_y) = (0, 3, 2):
     * target_y is the height target (= t3 y3), target_z the depth target (= t3 z3). */
    memset(&ortho, 0, sizeof(ortho));
    ortho.target_x = 0.0f;
    ortho.target_y = 3.0f;
    ortho.target_z = 2.0f;
    ortho.pitch_deg = 45.0f;
    ortho.yaw_deg = 0.0f;
    ortho.roll_deg = 0.0f;
    ortho.distance = 20.0f;
    ortho.ortho_size = 5.0f;
    ortho.view_w = 1920;
    ortho.view_h = 1080;

    check(zcsr_scene_submit_camera_2_5d(&ortho, &camera), "M1: bridge adapts");
    check(zcsr_camera_3d_ortho_project(&ortho, 0.0f, 7.0f, 5.0f,
                                      &px_o, &py_o, &depth_o),
          "M1: ortho projects point");
    check(zcsr_camera_2_5d_world_to_px(&camera, 0.0f, 5.0f, 7.0f,
                                       &px_b, &py_b),
          "M1: bridged 2.5D projects point");

    /* Analytic 3D vertical coordinate: y_v = cosθ(y3-t_y) - sinθ(z3-t_z),
     * with t_y = ortho.target_y (height), t_z = ortho.target_z (depth). */
    y_v = cos(45.0 * 3.14159265358979323846 / 180.0) * (7.0 - ortho.target_y)
          - sin(45.0 * 3.14159265358979323846 / 180.0) * (5.0 - ortho.target_z);
    check(fabsf((py_b - 1080.0f / 2.0f) - (float)(-s * y_v)) < 1e-2f,
          "M1: bridged vertical offset matches §6.3 anchor");
    check(fabsf(px_o - px_b) < 1e-3f, "M1: screen x agrees");
    check(fabsf(py_o - py_b) < 1e-3f, "M1: screen y agrees");
}

static void test_world_quad(void) {
    zcsr_scene scene;
    zcsr_scene_entity entity;
    zcsr_scene_world_quad quad;
    zcsr_entity_id id;

    zcsr_scene_init(&scene);
    memset(&entity, 0, sizeof(entity));
    entity.x = 10.0f;
    entity.y = 2.0f;
    entity.z = 5.0f;
    entity.w = 4.0f;
    entity.h = 3.0f;
    entity.pivot_x = 0.5f;
    entity.pivot_y = 0.5f;
    entity.tint_r = 0.8f;
    entity.tint_g = 0.5f;
    entity.tint_b = 0.2f;
    entity.tint_a = 1.0f;
    entity.visible = true;
    id = zcsr_scene_add(&scene, &entity);
    check(id != 0, "entity added");
    check(zcsr_scene_entity_world_quad(&scene, id, &quad),
          "canonical world quad");

    check(fabsf(quad.corners_xyz[0] - 8.0f) < 1e-5f, "bl x");
    check(fabsf(quad.corners_xyz[1] - 5.0f) < 1e-5f, "bl depth = scene z");
    check(fabsf(quad.corners_xyz[2] - 0.5f) < 1e-5f, "bl height = pivot base");
    check(fabsf(quad.corners_xyz[3] - 12.0f) < 1e-5f, "br x");
    check(fabsf(quad.corners_xyz[11] - 3.5f) < 1e-5f, "tl height = top");
    check(fabsf(quad.normal_xyz[1] - 1.0f) < 1e-5f,
          "billboard normal faces +Light2D-Y");
    check(quad.tint_rgba[0] == 0.8f && quad.tint_rgba[1] == 0.5f &&
          quad.tint_rgba[2] == 0.2f && quad.tint_rgba[3] == 1.0f,
          "tint copied");

    /* Rotate 90 degrees around the scene height axis: the plane now spans
     * depth, so its normal must become +/-X in Light2D axes. */
    entity.rotation_deg = 90.0f;
    entity.id = id;
    check(zcsr_scene_remove(&scene, id), "old entity removed");
    id = zcsr_scene_add(&scene, &entity);
    check(zcsr_scene_entity_world_quad(&scene, id, &quad),
          "rotated world quad");
    check(fabsf(fabsf(quad.normal_xyz[0]) - 1.0f) < 1e-5f,
          "rotated normal is X");

    check(!zcsr_scene_entity_world_quad(&scene, 0, &quad),
          "zero id rejected");
    check(!zcsr_scene_entity_world_quad(NULL, id, &quad),
          "null scene rejected");
}

static zcsr_scene_entity make_entity(float x, float y, float z, float h,
                                     int layer, int order, uint32_t kind) {
    zcsr_scene_entity e;
    memset(&e, 0, sizeof(e));
    e.x = x;
    e.y = y;
    e.z = z;
    e.w = 2.0f;
    e.h = h;
    e.pivot_x = 0.5f;
    e.pivot_y = 0.0f; /* base at y, top at y+h */
    e.layer = layer;
    e.order = order;
    e.tint_r = e.tint_g = e.tint_b = 1.0f;
    e.tint_a = 1.0f;
    e.visible = true;
    e.kind = kind;
    return e;
}

static void test_lit_order(void) {
    zcsr_scene scene;
    zcsr_scene_entity far_e, raised_e, near_e, light_e;
    zcsr_entity_id far_id, raised_id, near_id, light_id;
    zcsr_camera_2_5d camera;
    size_t order[ZCSR_SCENE_MAX_ENTITIES];
    size_t count;

    zcsr_scene_init(&scene);
    zcsr_camera_3d_ortho_init(&scene.camera, 1280, 720, 0.0f, 45.0f, 0.0f,
                           20.0f, 5.0f);
    check(zcsr_scene_submit_camera_2_5d(&scene.camera, &camera),
          "lit-order camera adapts");

    /* Same layer/order: q = shear*(scene_z - center_y) + scene_y.
     * far:    z=-6, height 0..2 -> q avg -5
     * raised: z=-6, height 0..6 -> q avg -3
     * near:   z=+3, height 0..2 -> q avg +4
     * The light must be skipped. */
    far_e = make_entity(0.0f, 0.0f, -6.0f, 2.0f, 0, 0, ZCSR_SCENE_KIND_RECT);
    raised_e = make_entity(0.0f, 0.0f, -6.0f, 6.0f, 0, 0, ZCSR_SCENE_KIND_RECT);
    near_e = make_entity(0.0f, 0.0f, 3.0f, 2.0f, 0, 0, ZCSR_SCENE_KIND_RECT);
    light_e = make_entity(0.0f, 0.0f, 0.0f, 2.0f, 0, 0, ZCSR_SCENE_KIND_LIGHT);
    far_id = zcsr_scene_add(&scene, &far_e);
    raised_id = zcsr_scene_add(&scene, &raised_e);
    near_id = zcsr_scene_add(&scene, &near_e);
    light_id = zcsr_scene_add(&scene, &light_e);
    check(far_id != 0 && raised_id != 0 && near_id != 0 && light_id != 0,
          "lit-order entities added");

    count = zcsr_scene_build_lit_order(&scene, &camera, order,
                                       ZCSR_SCENE_MAX_ENTITIES);
    check(count == 3, "lit order skips the light");
    check(scene.entities[order[0]].id == far_id, "lit order far first");
    check(scene.entities[order[1]].id == raised_id,
          "lit order raised middle by height q");
    check(scene.entities[order[2]].id == near_id, "lit order near last");

    count = zcsr_scene_build_lit_order(&scene, &camera, order, 2);
    check(count == 2, "lit order respects capacity");
    check(scene.entities[order[0]].id == far_id &&
          scene.entities[order[1]].id == raised_id,
          "lit order capacity keeps the sorted prefix");

    check(zcsr_scene_build_lit_order(NULL, &camera, order,
                                     ZCSR_SCENE_MAX_ENTITIES) == 0,
          "lit order rejects null scene");
    check(zcsr_scene_build_lit_order(&scene, NULL, order,
                                     ZCSR_SCENE_MAX_ENTITIES) == 0,
          "lit order rejects null camera");
}

static void test_lit_order_cross_layer(void) {
    zcsr_scene scene;
    zcsr_scene_entity near_top, far_low;
    zcsr_entity_id near_id, far_id;
    zcsr_camera_2_5d camera;
    size_t order[ZCSR_SCENE_MAX_ENTITIES];
    size_t count;

    zcsr_scene_init(&scene);
    zcsr_camera_3d_ortho_init(&scene.camera, 1280, 720, 0.0f, 45.0f, 0.0f,
                           20.0f, 5.0f);
    check(zcsr_scene_submit_camera_2_5d(&scene.camera, &camera),
          "cross-layer camera adapts");

    /* q = shear*(scene_z - center_y) + scene_y; at 45 deg shear=1,
     * center_y=0. near_top: z=+3, y 0..2 -> q=+4, layer 0/order 0.
     * far_low: z=-6, y 0..2 -> q=-5, layer 1/order 0.
     * A layer/order-first comparator would draw near_top first; pure q must
     * draw far_low first. This is the regression guard for Path B depth. */
    near_top = make_entity(0.0f, 0.0f, 3.0f, 2.0f, 0, 0,
                           ZCSR_SCENE_KIND_RECT);
    far_low = make_entity(0.0f, 0.0f, -6.0f, 2.0f, 1, 0,
                          ZCSR_SCENE_KIND_RECT);
    near_id = zcsr_scene_add(&scene, &near_top);
    far_id = zcsr_scene_add(&scene, &far_low);
    check(near_id != 0 && far_id != 0, "cross-layer entities added");

    count = zcsr_scene_build_lit_order(&scene, &camera, order,
                                       ZCSR_SCENE_MAX_ENTITIES);
    check(count == 2, "cross-layer order count");
    check(scene.entities[order[0]].id == far_id,
          "q outranks layer/order: far first");
    check(scene.entities[order[1]].id == near_id,
          "q outranks layer/order: near last");
}

int main(void) {
    test_camera_adapter();
    test_camera_adapter_pitch_bounds();
    test_camera_adapter_reject();
    test_bridge_m1_axis_consistency();
    test_world_quad();
    test_lit_order();
    test_lit_order_cross_layer();
    if (failures != 0) {
        printf("%d scene_submit contract failure(s)\n", failures);
        return 1;
    }
    printf("PASS: scene_submit contract\n");
    return 0;
}
