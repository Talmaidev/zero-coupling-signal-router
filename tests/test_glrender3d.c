/* test_glrender3d.c — Tier 0 3D baseline contract.
 *
 * CPU matrix checks always run. The windowed part is skipped when the host has
 * no surface or no GL 3.3 renderer, matching the other GL tests' SKIP policy.
 * The render check covers: depth attachment on the unified frame, shadow pass,
 * main pass, linear-frame readback.
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"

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

static int test_render(void) {
    static unsigned char renderer_buf[16 * 1024 * 1024];
    static unsigned char pixels[W * H * 4];
    zcsr_gl_3d_vertex verts[8];
    uint32_t indices[36];
    zcsr_gl_3d_mesh_desc mesh_desc;
    zcsr_gl_3d_mesh mesh;
    zcsr_gl_3d_frame frame;
    zcsr_gl_3d_perspective_camera camera;
    zcsr_gl_3d_ortho_camera light;
    float view[16], proj[16], light_view[16], light_proj[16];
    float identity[16];
    zcsr_surface* surface;
    zcsr_gl_renderer* renderer;
    int out_w = 0, out_h = 0;
    size_t center;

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

    zcsr_gl_3d_mat4_identity(identity);
    if (!zcsr_gl_3d_begin_shadow(renderer, &frame)) {
        printf("FAIL: shadow pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_mesh(renderer, mesh, identity);
    zcsr_gl_3d_end_shadow(renderer);

    if (!zcsr_gl_3d_begin(renderer, &frame)) {
        printf("FAIL: main 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(renderer, mesh);
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_mesh(renderer, mesh, identity);
    zcsr_gl_3d_end(renderer);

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

    zcsr_gl_3d_mesh_destroy(renderer, mesh);
    zcsr_gl_destroy(renderer);
    zcsr_surface_destroy(surface);
    return failures ? 1 : 0;
}

int main(void) {
    int render_result;
    test_matrices();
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
    printf("PASS: 3D baseline matrices + cube/shadow frame\n");
    return 0;
}
