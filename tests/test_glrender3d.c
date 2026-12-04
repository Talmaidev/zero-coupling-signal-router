/* test_glrender3d.c — Tier 0 3D linear pipeline contract.
 *
 * CPU matrix checks always run. The windowed part is skipped when the host has
 * no surface or no GL 3.3 renderer, matching the other GL tests' SKIP policy.
 * The render check covers: depth attachment on the unified frame, directional
 * shadow pass, explicit directional/point/spot lights, linear exposure/grade,
 * 3D sRGB/linear texture roundtrip, main pass, and linear-frame readback.
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render3d_scene.h"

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
    float view[16];
    float proj[16];
    zcsr_gl_3d_perspective_camera pc;
    zcsr_gl_3d_ortho_camera oc;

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

    memset(&pc, 0, sizeof pc);
    pc.eye[0] = 0.0f; pc.eye[1] = 0.0f; pc.eye[2] = 4.0f;
    pc.target[0] = 0.0f; pc.target[1] = 0.0f; pc.target[2] = 0.0f;
    pc.up[1] = 1.0f;
    pc.fov_y_radians = 0.9f;
    pc.near_z = 0.1f;
    pc.far_z = 100.0f;
    pc.aspect = (float)W / (float)H;
    expect_true(zcsr_gl_3d_make_perspective(&pc, view, proj), "perspective helper");
    expect_true(proj[11] == -1.0f, "perspective w = -z");
    expect_true(isfinite(proj[0]) && isfinite(proj[5]) && isfinite(proj[14]),
                "perspective finite");

    memset(&oc, 0, sizeof oc);
    oc.eye[1] = 4.0f;
    oc.target[0] = 0.0f; oc.target[1] = 0.0f; oc.target[2] = 0.0f;
    oc.up[2] = -1.0f;
    oc.ortho_size = 4.0f;
    oc.near_z = 0.1f;
    oc.far_z = 20.0f;
    oc.aspect = 1.0f;
    expect_true(zcsr_gl_3d_make_ortho(&oc, view, proj), "ortho helper");
    expect_true(proj[0] == 0.5f && proj[5] == 0.5f, "ortho scale");
}

static void test_scene_cull(void) {
    zcsr_gl_3d_perspective_camera camera;
    float view[16];
    float projection[16];
    float view_projection[16];
    float visible_min[3] = { -1.0f, -1.0f, -1.0f };
    float visible_max[3] = { 1.0f, 1.0f, 1.0f };
    float far_min[3] = { 100.0f, 100.0f, -1.0f };
    float far_max[3] = { 102.0f, 102.0f, 1.0f };
    float behind_min[3] = { -1.0f, -1.0f, 18.0f };
    float behind_max[3] = { 1.0f, 1.0f, 20.0f };

    memset(&camera, 0, sizeof camera);
    camera.eye[0] = 0.0f; camera.eye[1] = 0.0f; camera.eye[2] = 4.0f;
    camera.target[0] = 0.0f; camera.target[1] = 0.0f; camera.target[2] = 0.0f;
    camera.up[1] = 1.0f;
    camera.fov_y_radians = 0.9f;
    camera.near_z = 0.1f;
    camera.far_z = 50.0f;
    camera.aspect = 1.0f;
    expect_true(zcsr_gl_3d_make_perspective(&camera, view, projection),
                "cull camera");
    zcsr_gl_3d_mat4_multiply(view_projection, projection, view);
    expect_true(zcsr_gl_3d_clip_aabb_visible(view_projection,
                                             visible_min, visible_max),
                "origin box visible");
    expect_true(!zcsr_gl_3d_clip_aabb_visible(view_projection,
                                              far_min, far_max),
                "far box culled");
    expect_true(!zcsr_gl_3d_clip_aabb_visible(view_projection,
                                              behind_min, behind_max),
                "behind-camera box culled");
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

static void frame_ambient_only(zcsr_gl_3d_frame* frame, float ambient) {
    frame->light_count = 0;
    frame->light_direction[0] = 0.0f;
    frame->light_direction[1] = 0.0f;
    frame->light_direction[2] = 0.0f;
    frame->light_color[0] = 0.0f;
    frame->light_color[1] = 0.0f;
    frame->light_color[2] = 0.0f;
    frame->ambient[0] = ambient;
    frame->ambient[1] = ambient;
    frame->ambient[2] = ambient;
    frame->clear_color[0] = 0.0f;
    frame->clear_color[1] = 0.0f;
    frame->clear_color[2] = 0.0f;
    frame->clear_color[3] = 1.0f;
    frame->enable_shadows = false;
    frame->exposure = 1.0f;
    frame->grade_amount = 0.0f;
    frame->grade_color[0] = 0.0f;
    frame->grade_color[1] = 0.0f;
    frame->grade_color[2] = 0.0f;
}

static bool render_mesh_center(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                               zcsr_gl_3d_frame* frame, float model[16],
                               unsigned char* pixels, size_t pixel_bytes,
                               int* out_w, int* out_h) {
    zcsr_gl_3d_mat4_identity(model);
    if (!zcsr_gl_3d_begin(renderer, frame)) return false;
    zcsr_gl_3d_draw_mesh(renderer, mesh, model);
    zcsr_gl_3d_end(renderer);
    return zcsr_gl_read_rgba(renderer, pixels, pixel_bytes, out_w, out_h);
}

static bool render_scene_center(zcsr_gl_renderer* renderer,
                                const zcsr_gl_3d_scene* scene,
                                zcsr_gl_3d_frame* frame,
                                unsigned char* pixels, size_t pixel_bytes,
                                int* out_w, int* out_h) {
    if (!zcsr_gl_3d_begin(renderer, frame)) return false;
    zcsr_gl_3d_draw_scene(renderer, scene, frame);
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
    zcsr_gl_3d_frame frame;
    zcsr_gl_3d_scene scene;
    zcsr_gl_3d_perspective_camera camera;
    zcsr_gl_3d_ortho_camera light;
    float view[16], proj[16], light_view[16], light_proj[16];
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
        return 2;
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
        return 2;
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

    memset(&camera, 0, sizeof camera);
    camera.eye[0] = 3.2f; camera.eye[1] = 2.4f; camera.eye[2] = 4.0f;
    camera.target[0] = 0.0f; camera.target[1] = 0.0f; camera.target[2] = 0.0f;
    camera.up[1] = 1.0f;
    camera.fov_y_radians = 0.9f;
    camera.near_z = 0.1f;
    camera.far_z = 50.0f;
    camera.aspect = (float)W / (float)H;
    if (!zcsr_gl_3d_make_perspective(&camera, view, proj)) {
        printf("FAIL: perspective camera rejected\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    memset(&light, 0, sizeof light);
    light.eye[0] = 0.0f; light.eye[1] = 3.0f; light.eye[2] = 0.0f;
    light.target[0] = 0.0f; light.target[1] = 0.0f; light.target[2] = 0.0f;
    light.up[2] = -1.0f;
    light.ortho_size = 4.0f;
    light.near_z = 0.1f;
    light.far_z = 20.0f;
    light.aspect = 1.0f;
    if (!zcsr_gl_3d_make_ortho(&light, light_view, light_proj)) {
        printf("FAIL: light camera rejected\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    memset(&frame, 0, sizeof frame);
    memcpy(frame.view, view, sizeof view);
    memcpy(frame.projection, proj, sizeof proj);
    frame.light_view_projection[0] = 1.0f;
    frame.light_view_projection[5] = 1.0f;
    frame.light_view_projection[10] = 1.0f;
    frame.light_view_projection[15] = 1.0f;
    {
        float light_vp[16];
        zcsr_gl_3d_mat4_multiply(light_vp, light_proj, light_view);
        memcpy(frame.light_view_projection, light_vp, sizeof light_vp);
    }
    frame.light_direction[0] = 0.3f;
    frame.light_direction[1] = 1.0f;
    frame.light_direction[2] = 0.4f;
    frame.light_color[0] = 1.0f;
    frame.light_color[1] = 1.0f;
    frame.light_color[2] = 1.0f;
    frame.ambient[0] = 0.18f;
    frame.ambient[1] = 0.18f;
    frame.ambient[2] = 0.20f;
    frame.clear_color[0] = 0.02f;
    frame.clear_color[1] = 0.03f;
    frame.clear_color[2] = 0.06f;
    frame.clear_color[3] = 1.0f;
    frame.shadow_map_size = 512;
    frame.enable_shadows = true;

    if (!zcsr_gl_3d_begin_shadow(renderer, &frame)) {
        printf("FAIL: shadow pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene_shadow(renderer, &scene, &frame);
    zcsr_gl_3d_end_shadow(renderer);
    if (scene_drawn != 1u) {
        printf("FAIL: shadow scene drew %zu instances, expected 1\n", scene_drawn);
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }

    if (!zcsr_gl_3d_begin(renderer, &frame)) {
        printf("FAIL: main 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene(renderer, &scene, &frame);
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
    if (!zcsr_gl_3d_begin(renderer, &frame)) {
        printf("FAIL: tinted 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    scene_drawn = zcsr_gl_3d_draw_scene(renderer, &scene, &frame);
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
            frame_ambient_only(&frame, 1.0f);
            if (!render_mesh_center(renderer, display_mesh, &frame, model,
                                    pixels, sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: DISPLAY texture draw/readback failed\n");
                ++failures;
            } else {
                display_value = pixels[center];
                if (!render_mesh_center(renderer, linear_mesh, &frame, model,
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
        frame_ambient_only(&frame, 1.0f);
        frame.exposure = 0.5f;
        if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: low-exposure draw/readback failed\n");
            ++failures;
        } else {
            low_exposure = pixels[center];
            frame.exposure = 2.0f;
            if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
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
        frame.exposure = 1.0f;
    }

    /* Linear palette grade must replace the albedo before lighting. */
    {
        float model[16];
        frame_ambient_only(&frame, 1.0f);
        frame.grade_amount = 1.0f;
        frame.grade_color[0] = 1.0f;
        frame.grade_color[1] = 0.0f;
        frame.grade_color[2] = 0.0f;
        if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: graded draw/readback failed\n");
            ++failures;
        } else if (!(pixels[center] > pixels[center + 1] + 20u &&
                     pixels[center] > pixels[center + 2] + 20u)) {
            printf("FAIL: 3D grade did not produce a red palette\n");
            ++failures;
        }
        frame.grade_amount = 0.0f;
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
        frame_ambient_only(&frame, 0.02f);
        frame.light_count = 1u;
        frame.lights[0].kind = ZCSR_GL_3D_LIGHT_DIRECTIONAL;
        frame.lights[0].direction[0] = 0.0f;
        frame.lights[0].direction[1] = 0.0f;
        frame.lights[0].direction[2] = -1.0f;
        frame.lights[0].color[0] = 1.0f;
        frame.lights[0].color[1] = 1.0f;
        frame.lights[0].color[2] = 1.0f;
        frame.lights[0].intensity = 3.0f;
        if (pbr_mesh == 0u ||
            !render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: PBR baseline draw/readback failed\n");
            ++failures;
        } else {
            legacy_value = pixels[center];
            if (!render_mesh_center(renderer, pbr_mesh, &frame, model, pixels,
                                    sizeof pixels, &out_w, &out_h)) {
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
        frame.light_count = 0u;
    }

    /* Sorted transparent instances must blend after opaque geometry, with
     * depth writes disabled for the transparent pass. */
    {
        zcsr_gl_3d_scene transparent_scene;
        unsigned char opaque_value;
        unsigned char transparent_value;
        float model[16];
        zcsr_gl_3d_scene_init(&transparent_scene);
        frame_ambient_only(&frame, 1.0f);
        if (zcsr_gl_3d_scene_add_ex(&transparent_scene, mesh, identity, tint,
                                    false, 0.5f, true) != 0 ||
            !render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: transparent scene setup failed\n");
            ++failures;
        } else {
            opaque_value = pixels[center];
            if (!render_scene_center(renderer, &transparent_scene, &frame,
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
        frame_ambient_only(&frame, 1.0f);
        if (red_mesh == 0u ||
            zcsr_gl_3d_scene_add_lod(&lod_scene, mesh, identity, tint, false,
                                     lod_meshes, lod_distances, 2u) != 0 ||
            !render_scene_center(renderer, &lod_scene, &frame, pixels,
                                 sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: LOD near draw/readback failed\n");
            ++failures;
        } else {
            near_value = pixels[center];
            lod_scene.instances[0].model[12] = -2.56f;
            lod_scene.instances[0].model[13] = -1.92f;
            lod_scene.instances[0].model[14] = -3.20f;
            if (!render_scene_center(renderer, &lod_scene, &frame, pixels,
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

    /* A point light must add a linear contribution, not just take the legacy
     * directional path. */
    {
        float model[16];
        unsigned char ambient_value;
        unsigned char point_value;
        frame_ambient_only(&frame, 0.02f);
        if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: ambient-only draw/readback failed\n");
            ++failures;
        } else {
            ambient_value = pixels[center];
            frame.light_count = 1u;
            frame.lights[0].kind = ZCSR_GL_3D_LIGHT_POINT;
            frame.lights[0].position[0] = 0.0f;
            frame.lights[0].position[1] = 0.0f;
            frame.lights[0].position[2] = 3.0f;
            frame.lights[0].color[0] = 1.0f;
            frame.lights[0].color[1] = 1.0f;
            frame.lights[0].color[2] = 1.0f;
            frame.lights[0].intensity = 1.0f;
            if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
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
            frame.light_count = 0u;
        }
    }

    /* Spot lights use the travel direction as the cone axis; pointing the cone
     * away must remove its contribution. */
    {
        float model[16];
        unsigned char ambient_value;
        unsigned char outside_value;
        unsigned char inside_value;
        frame_ambient_only(&frame, 0.02f);
        if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
                                sizeof pixels, &out_w, &out_h)) {
            printf("FAIL: spot ambient draw/readback failed\n");
            ++failures;
        } else {
            ambient_value = pixels[center];
            frame.light_count = 1u;
            frame.lights[0].kind = ZCSR_GL_3D_LIGHT_SPOT;
            frame.lights[0].position[0] = 0.0f;
            frame.lights[0].position[1] = 0.0f;
            frame.lights[0].position[2] = 3.0f;
            frame.lights[0].direction[0] = 0.0f;
            frame.lights[0].direction[1] = 0.0f;
            frame.lights[0].direction[2] = 1.0f;
            frame.lights[0].color[0] = 1.0f;
            frame.lights[0].color[1] = 1.0f;
            frame.lights[0].color[2] = 1.0f;
            frame.lights[0].intensity = 1.0f;
            frame.lights[0].inner_cos = 0.9f;
            frame.lights[0].outer_cos = 0.8f;
            if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
                                    sizeof pixels, &out_w, &out_h)) {
                printf("FAIL: spot-outside draw/readback failed\n");
                ++failures;
            } else {
                outside_value = pixels[center];
                frame.lights[0].direction[2] = -1.0f;
                if (!render_mesh_center(renderer, mesh, &frame, model, pixels,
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
            frame.light_count = 0u;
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
    if (failures) {
        printf("FAIL: %d matrix contract(s)\n", failures);
        return 1;
    }
    render_result = test_render();
    if (render_result == 2) {
        printf("SKIP: 3D raster check (no GL 3.3 context on this host)\n");
        return 0;
    }
    if (render_result != 0) return 1;
    printf("PASS: 3D linear pipeline matrices + cube/shadow/light frame\n");
    return 0;
}
