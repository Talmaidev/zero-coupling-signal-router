/* test_glrender3d.c — Tier 0 3D linear pipeline contract.
 *
 * CPU matrix checks always run. The windowed part is skipped when the host has
 * no surface or no GL 3.3 renderer, matching the other GL tests' SKIP policy.
 * The render check covers: depth attachment on the unified frame, shadow
 * pass, explicit point/spot lights, linear exposure/grade, 3D sRGB/linear
 * texture roundtrip, main pass, and linear-frame readback. The carrier consumes
 * the neutral zcsr_linear_space_3d_binding built from the strong-typed cameras.
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render3d_scene.h"
#include "zcsr/linear_space/runtime_binding.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

#define W 320
#define H 240

static int failures;

static void expect_true(int condition, const char* what) {
    if (!condition) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

static void test_matrices(void) {
    float id[16];
    float a[16];
    float out[16];
    zcsr_camera_3d_persp pc;
    zcsr_camera_3d_ortho oc;
    zcsr_linear_space_3d_binding persp_binding;
    zcsr_linear_space_3d_binding ortho_binding;

    zcsr_gl_3d_mat4_identity(id);
    expect_true(id[0] == 1.0f && id[5] == 1.0f && id[10] == 1.0f &&
                id[15] == 1.0f && id[1] == 0.0f, "identity");
    zcsr_gl_3d_mat4_multiply(out, id, id);
    expect_true(memcmp(out, id, sizeof id) == 0, "identity multiply");

    zcsr_gl_3d_mat4_identity(a);
    a[12] = 3.0f;
    a[13] = 4.0f;
    a[14] = 5.0f;
    zcsr_gl_3d_mat4_multiply(out, a, id);
    expect_true(out[12] == 3.0f && out[13] == 4.0f && out[14] == 5.0f,
                "translation multiply");

    zcsr_camera_3d_persp_init(&pc, W, H, 0.0f, 0.0f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&pc, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&pc, 0.1f, 100.0f);
    expect_true(zcsr_linear_space_bind_3d_persp(&pc, &persp_binding),
                "perspective binding");
    expect_true(persp_binding.projection.m[11] == -1.0f,
                "perspective w = -z");
    expect_true(isfinite(persp_binding.projection.m[0]) &&
                isfinite(persp_binding.projection.m[5]) &&
                isfinite(persp_binding.projection.m[14]),
                "perspective finite");

    zcsr_camera_3d_ortho_init(&oc, W, H, 0.0f, 90.0f, 0.0f,
                              4.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&oc, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_linear_space_bind_3d_ortho(&oc, 0.1f, 20.0f,
                                                &ortho_binding),
                "ortho binding");
    expect_true(ortho_binding.projection.m[0] > 0.0f &&
                ortho_binding.projection.m[5] > 0.0f &&
                isfinite(ortho_binding.projection.m[0]) &&
                isfinite(ortho_binding.projection.m[5]),
                "ortho scale");
}

static void test_scene_cull(void) {
    zcsr_camera_3d_persp camera;
    zcsr_linear_space_3d_binding binding;
    float view_projection[16];
    float visible_min[3] = { -1.0f, -1.0f, -1.0f };
    float visible_max[3] = { 1.0f, 1.0f, 1.0f };
    float far_min[3] = { 100.0f, 100.0f, -1.0f };
    float far_max[3] = { 102.0f, 102.0f, 1.0f };
    float behind_min[3] = { -1.0f, -1.0f, 18.0f };
    float behind_max[3] = { 1.0f, 1.0f, 20.0f };
    float side_min[3] = { 2.0f, -1.0f, -1.0f };
    float side_max[3] = { 4.0f, 1.0f, 1.0f };
    float near_min[3] = { -1.0f, -1.0f, 3.5f };
    float near_max[3] = { 1.0f, 1.0f, 5.0f };
    float floor_min[3] = { -100.0f, -0.1f, -100.0f };
    float floor_max[3] = { 100.0f, 0.0f, 100.0f };

    zcsr_camera_3d_persp_init(&camera, W, H, 0.0f, 0.0f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&camera, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&camera, 0.1f, 50.0f);
    expect_true(zcsr_linear_space_bind_3d_persp(&camera, &binding),
                "cull binding");
    zcsr_gl_3d_mat4_multiply(view_projection, binding.projection.m,
                             binding.view.m);
    expect_true(zcsr_gl_3d_clip_aabb_visible(view_projection,
                                             visible_min, visible_max),
                "origin box visible");
    expect_true(!zcsr_gl_3d_clip_aabb_visible(view_projection,
                                              far_min, far_max),
                "far box culled");
    expect_true(!zcsr_gl_3d_clip_aabb_visible(view_projection,
                                              behind_min, behind_max),
                "behind-camera box culled");
    expect_true(zcsr_gl_3d_clip_aabb_visible(view_projection,
                                             side_min, side_max),
                "box crossing side plane stays visible");
    expect_true(zcsr_gl_3d_clip_aabb_visible(view_projection,
                                             near_min, near_max),
                "box crossing near plane stays visible");
    expect_true(zcsr_gl_3d_clip_aabb_visible(view_projection,
                                             floor_min, floor_max),
                "wide floor box intersecting frustum stays visible");
}

static void test_scene_add(void) {
    zcsr_gl_3d_scene scene;
    float model[16];
    float tint[3] = { 1.0f, 1.0f, 1.0f };
    uint32_t i;

    zcsr_gl_3d_scene_init(&scene);
    zcsr_gl_3d_mat4_identity(model);
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, model, tint, true) == 0,
                "scene add first");
    expect_true(scene.count == 1u, "scene count after first add");
    expect_true(zcsr_gl_3d_scene_add(&scene, 0u, model, tint, true) == -1,
                "scene rejects zero mesh");
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, NULL, tint, true) == -1,
                "scene rejects null model");
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, model, NULL, true) == -1,
                "scene rejects null tint");
    model[0] = NAN;
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, model, tint, true) == -1,
                "scene rejects non-finite model");
    zcsr_gl_3d_mat4_identity(model);
    tint[0] = NAN;
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, model, tint, true) == -1,
                "scene rejects non-finite tint");
    tint[0] = 1.0f;
    for (i = 1u; i < ZCSR_GL_3D_MAX_SCENE_INSTANCES; ++i) {
        if (zcsr_gl_3d_scene_add(&scene, 1u, model, tint, false) != (int)i) {
            expect_true(false, "scene fills to capacity");
            return;
        }
    }
    expect_true(scene.count == ZCSR_GL_3D_MAX_SCENE_INSTANCES,
                "scene capacity count");
    expect_true(zcsr_gl_3d_scene_add(&scene, 1u, model, tint, false) == -1,
                "scene rejects overflow");
}

static void test_binding_contract(void) {
    zcsr_camera_3d_persp pc;
    zcsr_camera_3d_ortho oc;
    zcsr_linear_space_3d_binding persp_binding;
    zcsr_linear_space_3d_binding ortho_binding;

    zcsr_camera_3d_persp_init(&pc, W, H, 0.0f, 0.0f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&pc, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&pc, 0.1f, 100.0f);
    expect_true(zcsr_linear_space_bind_3d_persp(&pc, &persp_binding),
                "validator: persp base binding valid");
    expect_true(zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: persp binding passes");

    /* Light count cap: > 8 is rejected, not truncated. */
    persp_binding.light_count = ZCSR_LINEAR_BINDING_MAX_LIGHTS + 1;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: light_count > 8 rejected");
    persp_binding.light_count = 0;

    /* Shadow map size: 0 means carrier default; > 4096 rejected. */
    expect_true(zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: map_size 0 allowed");
    persp_binding.shadow.map_size = 4096;
    expect_true(zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: map_size 4096 allowed");
    persp_binding.shadow.map_size = 4097;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: map_size > 4096 rejected");
    persp_binding.shadow.map_size = -1;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: negative map_size rejected");
    persp_binding.shadow.map_size = 0;

    /* Palette ranges: exposure must be > 0; grade_amount and clear_alpha in
     * [0,1]; the carrier consumes these directly, no neutralization fallback. */
    persp_binding.palette.exposure = 0.0f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: zero exposure rejected");
    persp_binding.palette.exposure = 1.0f;
    persp_binding.palette.grade_amount = 1.5f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: grade_amount > 1 rejected");
    persp_binding.palette.grade_amount = 0.0f;
    persp_binding.palette.clear_alpha = 2.0f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: clear_alpha > 1 rejected");
    persp_binding.palette.clear_alpha = 1.0f;

    /* 3D carrier fixed 1/d² attenuation: radius/decay are accepted as zero
     * only; non-zero is rejected instead of silently ignored. */
    persp_binding.light_count = 1;
    zcsr_linear_binding_light_default_parallel(
        &persp_binding.lights[0], (zcsr_vec3){0.0f, 1.0f, 0.0f},
        (zcsr_linear_rgb){1.0f, 1.0f, 1.0f}, 1.0f);
    persp_binding.lights[0].radius = 1.0f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: non-zero radius rejected in 3D");
    persp_binding.lights[0].radius = 0.0f;
    persp_binding.lights[0].decay = 0.5f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: non-zero decay rejected in 3D");
    persp_binding.lights[0].decay = 0.0f;

    /* Env light-kind policy: ortho accepts parallel only; perspective accepts
     * point/spot only. The policy comes from the env descriptor, not an env_id
     * switch in the binding layer. */
    zcsr_camera_3d_ortho_init(&oc, W, H, 0.0f, 90.0f, 0.0f, 4.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&oc, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_linear_space_bind_3d_ortho(&oc, 0.1f, 20.0f,
                                                &ortho_binding),
                "validator: ortho base binding valid");
    ortho_binding.light_count = 1;
    ortho_binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
    expect_true(!zcsr_linear_binding_3d_is_valid(&ortho_binding),
                "validator: ortho rejects point");
    persp_binding.lights[0].kind = ZCSR_ENV_LIGHT_PARALLEL;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "validator: perspective rejects parallel");
}

static void cube_mesh(zcsr_gl_3d_vertex v[8], uint32_t idx[36]) {
    static const float p[8][3] = {
        { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
        { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 }
    };
    static const uint32_t faces[36] = {
        0, 2, 1, 0, 3, 2, /* -z */
        4, 5, 6, 4, 6, 7, /* +z */
        0, 1, 5, 0, 5, 4, /* -y */
        3, 7, 6, 3, 6, 2, /* +y */
        0, 4, 7, 0, 7, 3, /* -x */
        1, 2, 6, 1, 6, 5  /* +x */
    };
    int i;
    for (i = 0; i < 8; ++i) {
        v[i].px = p[i][0];
        v[i].py = p[i][1];
        v[i].pz = p[i][2];
        v[i].nx = p[i][0];
        v[i].ny = p[i][1];
        v[i].nz = p[i][2];
        v[i].u = (float)(i & 1);
        v[i].v = (float)((i >> 1) & 1);
    }
    memcpy(idx, faces, sizeof faces);
}

static void binding_ambient_only(zcsr_linear_space_3d_binding* b,
                                  float ambient) {
    b->light_count = 0;
    b->palette.ambient.r = ambient;
    b->palette.ambient.g = ambient;
    b->palette.ambient.b = ambient;
    b->palette.clear_color.r = 0.0f;
    b->palette.clear_color.g = 0.0f;
    b->palette.clear_color.b = 0.0f;
    b->palette.clear_alpha = 1.0f;
    b->palette.exposure = 1.0f;
    b->palette.grade_amount = 0.0f;
    b->palette.grade_color.r = 0.0f;
    b->palette.grade_color.g = 0.0f;
    b->palette.grade_color.b = 0.0f;
    b->shadow.enabled = false;
}

static bool render_mesh_center(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                               zcsr_linear_space_3d_binding* binding,
                               float model[16],
                               unsigned char* pixels, size_t pixel_bytes,
                               int* out_w, int* out_h) {
    zcsr_gl_3d_mat4_identity(model);
    if (!zcsr_gl_3d_begin(renderer, binding)) return false;
    zcsr_gl_3d_draw_mesh(renderer, mesh, model);
    zcsr_gl_3d_end(renderer);
    return zcsr_gl_read_rgba(renderer, pixels, pixel_bytes, out_w, out_h);
}

static bool render_scene_center(zcsr_gl_renderer* renderer,
                                zcsr_gl_3d_scene* scene,
                                zcsr_linear_space_3d_binding* binding,
                                unsigned char* pixels, size_t pixel_bytes,
                                int* out_w, int* out_h) {
    if (!zcsr_gl_3d_begin(renderer, binding)) return false;
    zcsr_gl_3d_draw_scene(renderer, scene, binding);
    zcsr_gl_3d_end(renderer);
    return zcsr_gl_read_rgba(renderer, pixels, pixel_bytes, out_w, out_h);
}

static int test_render(void) {
    static unsigned char renderer_buf[16 * 1024 * 1024];
    static unsigned char pixels[W * H * 4];
    zcsr_gl_3d_vertex verts[8];
    uint32_t indices[36];
    zcsr_gl_3d_mesh_desc mesh_desc;
    zcsr_gl_3d_mesh mesh;
    zcsr_linear_space_3d_binding binding;
    zcsr_gl_3d_scene scene;
    zcsr_camera_3d_persp camera;
    zcsr_camera_3d_ortho light_cam;
    float identity[16];
    float far_model[16];
    float tint[3] = { 1.0f, 0.85f, 0.7f };
    zcsr_surface* surface;
    zcsr_gl_renderer* renderer;
    int out_w = 0, out_h = 0;
    size_t center;
    size_t scene_drawn;

    surface = zcsr_surface_create("zcsr 3d baseline",
                                  (zcsr_rect){ 0, 0, W, H });
    if (!surface) {
        printf("SKIP: no window surface (headless / no DISPLAY)\n");
        return 77;
    }
#if defined(_WIN32)
    /* This test is a GL smoke test, not a presentation test. The platform's
     * default surface is a topmost overlay; move it off-screen before WGL
     * context creation and hide it again afterwards, so a local `ctest` run
     * does not cover the user's desktop. */
    {
        HWND hwnd = (HWND)zcsr_surface_native_handle(surface);
        SetWindowPos(hwnd, 0, -10000, -10000, W, H,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
#endif
    renderer = zcsr_gl_create_with_backend(surface, renderer_buf,
                                           sizeof renderer_buf,
                                           ZCSR_RENDER_BACKEND_GPU);
#if defined(_WIN32)
    ShowWindow((HWND)zcsr_surface_native_handle(surface), SW_HIDE);
#endif
    if (!renderer) {
        printf("SKIP: GL renderer unavailable on this surface/backend\n");
        zcsr_surface_destroy(surface);
        return 77;
    }
    zcsr_gl_set_vsync(renderer, false);

    cube_mesh(verts, indices);
    memset(&mesh_desc, 0, sizeof mesh_desc);
    mesh_desc.vertices = verts;
    mesh_desc.vertex_count = 8;
    mesh_desc.indices = indices;
    mesh_desc.index_count = 36;
    mesh_desc.texture = 0;
    mesh_desc.base_color[0] = 0.55f;
    mesh_desc.base_color[1] = 0.75f;
    mesh_desc.base_color[2] = 1.0f;
    mesh = zcsr_gl_3d_mesh_create(renderer, &mesh_desc);
    if (mesh == 0) {
        printf("FAIL: 3D mesh create failed\n");
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_gl_3d_scene_init(&scene);
    zcsr_gl_3d_mat4_identity(identity);
    zcsr_gl_3d_mat4_identity(far_model);
    far_model[12] = 20.0f;
    if (zcsr_gl_3d_scene_add(&scene, mesh, identity, tint, true) != 0 ||
        zcsr_gl_3d_scene_add(&scene, mesh, far_model, tint, true) != 1) {
        printf("FAIL: 3D scene add failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_camera_3d_persp_init(&camera, W, H, 3.2f, 2.4f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&camera, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&camera, 0.1f, 50.0f);
    if (!zcsr_linear_space_bind_3d_persp(&camera, &binding)) {
        printf("FAIL: perspective binding rejected\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_camera_3d_ortho_init(&light_cam, W, H, 0.0f, 90.0f, 0.0f,
                              3.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&light_cam, 0.0f, 0.0f, 0.0f);
    if (!zcsr_linear_space_bind_light_ortho(&light_cam, 0.1f, 20.0f,
                                            &binding)) {
        printf("FAIL: light ortho binding rejected\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    binding.shadow.enabled = true;
    binding.shadow.bias = 0.0f;
    binding.shadow.map_size = 1024; /* non-512 shadow map; validator caps at 4096 */
    binding.palette.ambient.r = 0.18f;
    binding.palette.ambient.g = 0.18f;
    binding.palette.ambient.b = 0.20f;
    binding.palette.clear_color.r = 0.02f;
    binding.palette.clear_color.g = 0.03f;
    binding.palette.clear_color.b = 0.06f;
    binding.palette.clear_alpha = 1.0f;
    binding.palette.exposure = 1.0f;
    binding.light_count = 1;
    zcsr_linear_binding_light_default_parallel(
        &binding.lights[0],
        (zcsr_vec3){0.3f, 1.0f, 0.4f},
        (zcsr_linear_rgb){1.0f, 1.0f, 1.0f}, 1.0f);
    /* Perspective closed environment accepts POINT/SPOT only; the main scene
     * light is a point light placed above the cube. */
    binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
    binding.lights[0].position.x = 0.3f;
    binding.lights[0].position.y = 3.0f;
    binding.lights[0].position.z = 0.4f;

    if (!zcsr_gl_3d_begin_shadow(renderer, &binding)) {
        printf("FAIL: shadow pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene_shadow(renderer, &scene, &binding);
    zcsr_gl_3d_end_shadow(renderer);
    if (scene_drawn != 1u) {
        printf("FAIL: shadow scene drew %zu instances, expected 1\n", scene_drawn);
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    if (!zcsr_gl_3d_begin(renderer, &binding)) {
        printf("FAIL: main 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene(renderer, &scene, &binding);
    zcsr_gl_3d_end(renderer);
    if (scene_drawn != 1u) {
        printf("FAIL: main scene drew %zu instances, expected 1\n", scene_drawn);
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    if (!zcsr_gl_read_rgba(renderer, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: 3D readback failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    expect_true(out_w == W && out_h == H, "readback dimensions");
    center = (size_t)((H / 2) * W + (W / 2)) * 4u;
    if (pixels[center] == 0 && pixels[center + 1] == 0 && pixels[center + 2] == 0) {
        printf("FAIL: center pixel stayed at the clear color (depth/cube missing)\n");
        ++failures;
    }

    /* Black tint must make the same cube black; this exercises the per-instance
     * u_tint path rather than only the default white-tint draw. */
    scene.instances[0].tint[0] = 0.0f;
    scene.instances[0].tint[1] = 0.0f;
    scene.instances[0].tint[2] = 0.0f;
    if (!zcsr_gl_3d_begin(renderer, &binding)) {
        printf("FAIL: tinted 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene(renderer, &scene, &binding);
    zcsr_gl_3d_end(renderer);
    if (scene_drawn != 1u ||
        !zcsr_gl_read_rgba(renderer, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: tinted scene draw/readback failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    if (pixels[center] != 0 || pixels[center + 1] != 0 || pixels[center + 2] != 0) {
        printf("FAIL: black tint did not clear the instance color\n");
        ++failures;
    }

    /* 3D texture color space: the same 0.5 texel must arrive through the
     * sampler-decoded DISPLAY path darker than the LINEAR passthrough path.
     * This is the 3D equivalent of the 2D roundtrip gate. */
    {
        unsigned char gray[4] = { 128u, 128u, 128u, 255u };
        zcsr_gl_texture display_tex;
        zcsr_gl_texture linear_tex;
        zcsr_gl_3d_mesh display_mesh;
        zcsr_gl_3d_mesh linear_mesh;
        zcsr_gl_3d_mesh_desc tex_desc = mesh_desc;
        float model[16];
        unsigned char display_value;
        unsigned char linear_value;
        display_tex = zcsr_gl_texture_create_ex(renderer, gray, 1, 1,
                                                ZCSR_COLOR_SPACE_DISPLAY, true);
        linear_tex = zcsr_gl_texture_create_ex(renderer, gray, 1, 1,
                                               ZCSR_COLOR_SPACE_LINEAR, true);
        tex_desc.texture = display_tex;
        tex_desc.base_color[0] = 1.0f;
        tex_desc.base_color[1] = 1.0f;
        tex_desc.base_color[2] = 1.0f;
        display_mesh = zcsr_gl_3d_mesh_create(renderer, &tex_desc);
        tex_desc.texture = linear_tex;
        linear_mesh = zcsr_gl_3d_mesh_create(renderer, &tex_desc);
        if (display_tex == 0u || linear_tex == 0u ||
            display_mesh == 0u || linear_mesh == 0u) {
            printf("FAIL: 3D texture roundtrip setup failed\n");
            ++failures;
        } else {
            binding_ambient_only(&binding, 1.0f);
            if (!render_mesh_center(renderer, display_mesh, &binding, model,
                                    pixels, sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: DISPLAY texture draw/readback failed\n");
                ++failures;
            } else {
                display_value = pixels[center];
                if (!render_mesh_center(renderer, linear_mesh, &binding, model,
                                        pixels, sizeof pixels, &out_w, &out_h)) {
                    printf("FAIL: LINEAR texture draw/readback failed\n");
                    ++failures;
                } else {
                    linear_value = pixels[center];
                    if (!(linear_value > display_value + 20u)) {
                        printf("FAIL: 3D sRGB/linear decode mismatch (%u vs %u)\n",
                               (unsigned)display_value, (unsigned)linear_value);
                        ++failures;
                    }
                }
            }
        }
        if (display_mesh != 0u) zcsr_gl_3d_mesh_destroy(renderer, display_mesh);
        if (linear_mesh != 0u) zcsr_gl_3d_mesh_destroy(renderer, linear_mesh);
        if (display_tex != 0u) zcsr_gl_texture_destroy(renderer, display_tex);
        if (linear_tex != 0u) zcsr_gl_texture_destroy(renderer, linear_tex);
    }

    /* Linear exposure must change the frame before the single display encode. */
    {
        float model[16];
        unsigned char low_exposure;
        unsigned char high_exposure;
        binding_ambient_only(&binding, 1.0f);
        binding.palette.exposure = 0.5f;
        if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: low-exposure draw/readback failed\n");
            ++failures;
        } else {
            low_exposure = pixels[center];
            binding.palette.exposure = 2.0f;
            if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                    sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: high-exposure draw/readback failed\n");
                ++failures;
            } else {
                high_exposure = pixels[center];
                if (!(high_exposure > low_exposure + 20u)) {
                    printf("FAIL: 3D exposure did not affect the linear frame (%u vs %u)\n",
                           (unsigned)low_exposure, (unsigned)high_exposure);
                    ++failures;
                }
            }
        }
        binding.palette.exposure = 1.0f;
    }

    /* Linear palette grade must replace the albedo before lighting. */
    {
        float model[16];
        binding_ambient_only(&binding, 1.0f);
        binding.palette.grade_amount = 1.0f;
        binding.palette.grade_color.r = 1.0f;
        binding.palette.grade_color.g = 0.0f;
        binding.palette.grade_color.b = 0.0f;
        if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: graded draw/readback failed\n");
            ++failures;
        } else if (!(pixels[center] > pixels[center + 1] + 20u &&
                     pixels[center] > pixels[center + 2] + 20u)) {
            printf("FAIL: 3D grade did not produce a red palette\n");
            ++failures;
        }
        binding.palette.grade_amount = 0.0f;
    }

    /* Metallic-roughness PBR must change direct-light shading; the legacy
     * Lambert path must remain the default. */
    {
        zcsr_gl_3d_mesh_desc pbr_desc = mesh_desc;
        zcsr_gl_3d_mesh pbr_mesh;
        unsigned char legacy_value;
        unsigned char pbr_value;
        float model[16];
        pbr_desc.pbr = true;
        pbr_desc.metallic = 0.0f;
        pbr_desc.roughness = 1.0f;
        pbr_mesh = zcsr_gl_3d_mesh_create(renderer, &pbr_desc);
        binding_ambient_only(&binding, 0.02f);
        binding.light_count = 1u;
        binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
        binding.lights[0].position.x = 0.0f;
        binding.lights[0].position.y = 0.0f;
        binding.lights[0].position.z = 3.0f;
        binding.lights[0].color.r = 1.0f;
        binding.lights[0].color.g = 1.0f;
        binding.lights[0].color.b = 1.0f;
        binding.lights[0].intensity = 3.0f;
        if (pbr_mesh == 0u ||
            !render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: PBR baseline draw/readback failed\n");
            ++failures;
        } else {
            legacy_value = pixels[center];
            if (!render_mesh_center(renderer, pbr_mesh, &binding, model,
                                    pixels, sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: PBR draw/readback failed\n");
                ++failures;
            } else {
                pbr_value = pixels[center];
                if (!(pbr_value < legacy_value)) {
                    printf("FAIL: PBR diffuse path did not change shading (%u vs %u)\n",
                           (unsigned)legacy_value, (unsigned)pbr_value);
                    ++failures;
                }
            }
        }
        if (pbr_mesh != 0u) zcsr_gl_3d_mesh_destroy(renderer, pbr_mesh);
        binding.light_count = 0u;
    }

    /* Sorted transparent instances must blend after opaque geometry, with
     * depth writes disabled for the transparent pass. */
    {
        zcsr_gl_3d_scene transparent_scene;
        unsigned char opaque_value;
        unsigned char transparent_value;
        float model[16];
        zcsr_gl_3d_scene_init(&transparent_scene);
        binding_ambient_only(&binding, 1.0f);
        /* Two transparent instances at distinct depths exercise the back-to-front
         * sort and the deterministic tie-breaker; the bucket must report zero
         * dropped instances. */
        {
            float far_transparent_model[16];
            zcsr_gl_3d_mat4_identity(far_transparent_model);
            far_transparent_model[12] = -2.56f;
            far_transparent_model[13] = -1.92f;
            far_transparent_model[14] = -3.20f;
            if (zcsr_gl_3d_scene_add_ex(&transparent_scene, mesh, identity, tint,
                                        false, 0.5f, true) != 0 ||
                zcsr_gl_3d_scene_add_ex(&transparent_scene, mesh, far_transparent_model, tint,
                                        false, 0.5f, true) != 1) {
                printf("FAIL: transparent scene setup failed\n");
                ++failures;
            }
        }
        if (failures == 0 &&
            !render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: transparent opaque reference draw/readback failed\n");
            ++failures;
        } else if (failures == 0) {
            opaque_value = pixels[center];
            if (!render_scene_center(renderer, &transparent_scene, &binding,
                                     pixels, sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: transparent scene draw/readback failed\n");
                ++failures;
            } else {
                transparent_value = pixels[center];
                if (!(transparent_value > 0u &&
                      transparent_value < opaque_value)) {
                    printf("FAIL: transparent pass did not blend (%u vs %u)\n",
                           (unsigned)opaque_value, (unsigned)transparent_value);
                    ++failures;
                }
                if (zcsr_gl_3d_scene_transparent_dropped(&transparent_scene) != 0u) {
                    printf("FAIL: transparent bucket dropped instances\n");
                    ++failures;
                }
            }
        }
    }

    /* Distance LOD must select a different mesh at a far instance position. */
    {
        zcsr_gl_3d_mesh_desc red_desc = mesh_desc;
        zcsr_gl_3d_mesh red_mesh;
        zcsr_gl_3d_mesh lod_meshes[2];
        float lod_distances[2] = { 6.0f, 20.0f };
        zcsr_gl_3d_scene lod_scene;
        float model[16];
        unsigned char near_value;
        unsigned char far_value;
        red_desc.base_color[0] = 1.0f;
        red_desc.base_color[1] = 0.05f;
        red_desc.base_color[2] = 0.05f;
        red_mesh = zcsr_gl_3d_mesh_create(renderer, &red_desc);
        lod_meshes[0] = mesh;
        lod_meshes[1] = red_mesh;
        zcsr_gl_3d_scene_init(&lod_scene);
        binding_ambient_only(&binding, 1.0f);
        if (red_mesh == 0u ||
            zcsr_gl_3d_scene_add_lod(&lod_scene, mesh, identity, tint, false,
                                     lod_meshes, lod_distances, 2u) != 0 ||
            !render_scene_center(renderer, &lod_scene, &binding, pixels,
                                 sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: LOD near draw/readback failed\n");
            ++failures;
        } else {
            near_value = pixels[center];
            lod_scene.instances[0].model[12] = -2.56f;
            lod_scene.instances[0].model[13] = -1.92f;
            lod_scene.instances[0].model[14] = -3.20f;
            if (!render_scene_center(renderer, &lod_scene, &binding, pixels,
                                     sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: LOD far draw/readback failed\n");
                ++failures;
            } else {
                far_value = pixels[center];
                if (!(far_value > near_value + 10u &&
                      pixels[center] > pixels[center + 2] + 10u)) {
                    printf("FAIL: LOD did not select the far red mesh (%u vs %u)\n",
                           (unsigned)near_value, (unsigned)far_value);
                    ++failures;
                }
            }
        }
        if (red_mesh != 0u) zcsr_gl_3d_mesh_destroy(renderer, red_mesh);
        (void)model;
    }

    /* A point light must add a linear contribution. */
    {
        float model[16];
        unsigned char ambient_value;
        unsigned char point_value;
        binding_ambient_only(&binding, 0.02f);
        if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: ambient-only draw/readback failed\n");
            ++failures;
        } else {
            ambient_value = pixels[center];
            binding.light_count = 1u;
            binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
            binding.lights[0].position.x = 0.0f;
            binding.lights[0].position.y = 0.0f;
            binding.lights[0].position.z = 3.0f;
            binding.lights[0].color.r = 1.0f;
            binding.lights[0].color.g = 1.0f;
            binding.lights[0].color.b = 1.0f;
            binding.lights[0].intensity = 1.0f;
            if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                    sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: point-light draw/readback failed\n");
                ++failures;
            } else {
                point_value = pixels[center];
                if (!(point_value > ambient_value + 10u)) {
                    printf("FAIL: point light did not add a linear contribution (%u vs %u)\n",
                           (unsigned)ambient_value, (unsigned)point_value);
                    ++failures;
                }
            }
            binding.light_count = 0u;
        }
    }

    /* Spot lights use the travel direction as the cone axis; pointing the cone
     * away must remove its contribution. */
    {
        float model[16];
        unsigned char ambient_value;
        unsigned char outside_value;
        unsigned char inside_value;
        binding_ambient_only(&binding, 0.02f);
        if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: spot ambient draw/readback failed\n");
            ++failures;
        } else {
            ambient_value = pixels[center];
            binding.light_count = 1u;
            binding.lights[0].kind = ZCSR_ENV_LIGHT_SPOT;
            binding.lights[0].position.x = 0.0f;
            binding.lights[0].position.y = 0.0f;
            binding.lights[0].position.z = 3.0f;
            binding.lights[0].direction.x = 0.0f;
            binding.lights[0].direction.y = 0.0f;
            binding.lights[0].direction.z = 1.0f;
            binding.lights[0].color.r = 1.0f;
            binding.lights[0].color.g = 1.0f;
            binding.lights[0].color.b = 1.0f;
            binding.lights[0].intensity = 1.0f;
            binding.lights[0].inner_cos = 0.9f;
            binding.lights[0].outer_cos = 0.8f;
            if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                    sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: spot-outside draw/readback failed\n");
                ++failures;
            } else {
                outside_value = pixels[center];
                binding.lights[0].direction.z = -1.0f;
                if (!render_mesh_center(renderer, mesh, &binding, model, pixels,
                                        sizeof pixels, &out_w, &out_h)) {
                    printf("FAIL: spot-inside draw/readback failed\n");
                    ++failures;
                } else {
                    inside_value = pixels[center];
                    if (!(outside_value <= ambient_value + 4u) ||
                        !(inside_value > outside_value + 10u)) {
                        printf("FAIL: spot cone did not gate the light (%u/%u/%u)\n",
                               (unsigned)ambient_value, (unsigned)outside_value,
                               (unsigned)inside_value);
                        ++failures;
                    }
                }
            }
            binding.light_count = 0u;
        }
    }

    zcsr_gl_3d_mesh_destroy(renderer, mesh);
    zcsr_gl_destroy(renderer);
    zcsr_surface_destroy(surface);
    return failures ? 1 : 0;
}

int main(void) {
    int render_result;
    test_matrices();
    test_scene_add();
    test_scene_cull();
    test_binding_contract();
    if (failures) {
        printf("FAIL: %d matrix contract(s)\n", failures);
        return 1;
    }
    render_result = test_render();
    if (render_result == 77) {
        printf("SKIP: 3D raster check (no GL 3.3 context on this host)\n");
        return 77;
    }
    if (render_result != 0) return 1;
    printf("PASS: 3D linear pipeline matrices + cube/shadow/light frame\n");
    return 0;
}
