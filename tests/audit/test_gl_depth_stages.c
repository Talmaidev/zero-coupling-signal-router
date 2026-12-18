/* test_gl_depth_stages.c — independent diagnostic audit for the GL depth
 * baseline across five lifecycle stages.
 *
 * Unlike the scale/shadow audit executables (which link only zcsr_glrender and
 * cannot observe an engine-wide initialization phase), this target links the
 * repository's existing Engine aggregate library list through the same
 * tests/engine registration macro used by the engine contract tests. It does
 * NOT alter the Light2D boundary test (zcsr_light2d_test_a), which still links
 * only zcsr_light2d.
 *
 * Stage definitions:
 *   Context Created    — immediately after zcsr_gl_create succeeds.
 *   Engine Initialized — after the engine aggregate initialization path:
 *                        renderer (core/instanced/light2d/frame) + 3D scene +
 *                        strong-typed camera + neutral 3D binding + mesh
 *                        upload, before any render pass is entered.
 *   Render Pass Entry  — inside the real 3D main pass right after begin.
 *   Render Pass Exit   — immediately after zcsr_gl_3d_end.
 *   Next Frame Entry   — after readback, before any next pass begin.
 *
 * Records GL_DEPTH_RANGE, GL_DEPTH_CLEAR_VALUE, GL_DEPTH_FUNC,
 * GL_DEPTH_WRITEMASK, GL_DEPTH_TEST, clip-control support/value, GL version,
 * GLSL, vendor, renderer, ARB_clip_control probe, and context method.
 *
 * Exit codes: 0 = all checks passed; 1 = assertion failure; 77 = no usable GL
 * surface/context (CTest reports Skipped; never reported as PASS).
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render3d_scene.h"
#include "zcsr/linear_space/runtime_binding.h"
#include "zcsr_gl_audit_diag.h"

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
    } else {
        printf("[PASS] %s\n", what);
    }
}

static void cube_verts(zcsr_gl_3d_vertex v[8], uint32_t idx[36]) {
    static const float p[8][3] = {
        { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
        { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 }
    };
    static const uint32_t faces[36] = {
        0, 2, 1, 0, 3, 2,
        4, 5, 6, 4, 6, 7,
        0, 1, 5, 0, 5, 4,
        3, 7, 6, 3, 6, 2,
        0, 4, 7, 0, 7, 3,
        1, 2, 6, 1, 6, 5
    };
    int i;
    for (i = 0; i < 8; ++i) {
        v[i].px = p[i][0]; v[i].py = p[i][1]; v[i].pz = p[i][2];
        v[i].nx = p[i][0]; v[i].ny = p[i][1]; v[i].nz = p[i][2];
        v[i].u = (float)(i & 1);
        v[i].v = (float)((i >> 1) & 1);
    }
    memcpy(idx, faces, sizeof faces);
}

/* Record one stage and assert the fixed baseline + clean error latch. */
static void observe_stage(const char* stage, const zcsr_gl_renderer* r,
                          int* out_depth_test) {
    audit_diag_stage(stage, r);
    expect_true(audit_diag_depth_baseline_ok(r), "depth baseline matches fixed rule");
    expect_true(audit_diag_clip_state_ok(r), "clip control state matches rule (or unsupported)");
    expect_true(audit_diag_gl_error_clean(stage), "no GL error after stage readback");
    if (out_depth_test != NULL) {
        *out_depth_test = glIsEnabled(GL_DEPTH_TEST) ? 1 : 0;
    }
}

static int run_gl(void) {
    static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
    static unsigned char pixels[W * H * 4];
    zcsr_gl_3d_vertex cube_v[8];
    uint32_t cube_idx[36];
    zcsr_gl_3d_mesh_desc cube_desc;
    zcsr_gl_3d_mesh_desc floor_desc;
    zcsr_gl_3d_mesh cube_mesh;
    zcsr_gl_3d_mesh floor_mesh;
    zcsr_gl_3d_scene shadow_scene;
    zcsr_gl_3d_scene main_scene;
    zcsr_linear_space_3d_binding binding;
    zcsr_camera_3d_persp cam;
    zcsr_camera_3d_ortho light_cam;
    float caster_model[16];
    float floor_model[16];
    float tint[3] = { 1.0f, 1.0f, 1.0f };
    zcsr_surface* surface;
    zcsr_gl_renderer* r;
    int out_w = 0;
    int out_h = 0;
    int depth_test_at_entry = 0;

    surface = zcsr_surface_create("zcsr GL depth stage audit",
                                 (zcsr_rect){ 0, 0, W, H });
    if (!surface) {
        printf("SKIP: no window surface available (headless session)\n");
        return 77;
    }
#if defined(_WIN32)
    {
        HWND hwnd = (HWND)zcsr_surface_native_handle(surface);
        SetWindowPos(hwnd, 0, -10000, -10000, W, H,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
#endif
    r = zcsr_gl_create(surface, renderer_buf, sizeof renderer_buf);
#if defined(_WIN32)
    ShowWindow((HWND)zcsr_surface_native_handle(surface), SW_HIDE);
#endif
    if (!r) {
        printf("SKIP: zcsr_gl_create returned NULL (no GL 3.3 core context)\n");
        zcsr_surface_destroy(surface);
        return 77;
    }
    zcsr_gl_set_vsync(r, false);

    /* Stage 1: Context Created (creation must latch no GL error, including the
     * instanced pre-drain path that used to report GL_INVALID_ENUM 0x0500). */
    {
        int depth_test = 0;
        observe_stage("Context Created", r, &depth_test);
        expect_true(depth_test != 0, "depth test enabled at Context Created");
    }

    /* Engine aggregate initialization path: real camera/3D state and
     * renderer-owned mesh upload, all before the first render pass. */
    zcsr_gl_3d_scene_init(&shadow_scene);
    zcsr_gl_3d_scene_init(&main_scene);

    cube_verts(cube_v, cube_idx);
    memset(&cube_desc, 0, sizeof cube_desc);
    cube_desc.vertices = cube_v;
    cube_desc.vertex_count = 8;
    cube_desc.indices = cube_idx;
    cube_desc.index_count = 36;
    cube_desc.texture = 0;
    cube_desc.base_color[0] = 0.6f;
    cube_desc.base_color[1] = 0.5f;
    cube_desc.base_color[2] = 0.45f;
    cube_mesh = zcsr_gl_3d_mesh_create(r, &cube_desc);

    memset(&floor_desc, 0, sizeof floor_desc);
    floor_desc.vertices = cube_v;
    floor_desc.vertex_count = 8;
    floor_desc.indices = cube_idx;
    floor_desc.index_count = 36;
    floor_desc.texture = 0;
    floor_desc.base_color[0] = 0.75f;
    floor_desc.base_color[1] = 0.75f;
    floor_desc.base_color[2] = 0.75f;
    floor_mesh = zcsr_gl_3d_mesh_create(r, &floor_desc);
    if (cube_mesh == 0 || floor_mesh == 0) {
        printf("FAIL: 3D mesh create failed during engine init\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_gl_3d_mat4_identity(caster_model);
    caster_model[0] = 0.5f;
    caster_model[5] = 0.5f;
    caster_model[10] = 0.5f;
    caster_model[13] = 1.0f;
    zcsr_gl_3d_mat4_identity(floor_model);
    floor_model[13] = -1.0f; /* top face at world y=0 */

    if (zcsr_gl_3d_scene_add(&shadow_scene, cube_mesh, caster_model, tint, true) != 0 ||
        zcsr_gl_3d_scene_add(&main_scene, floor_mesh, floor_model, tint, false) != 0 ||
        zcsr_gl_3d_scene_add(&main_scene, cube_mesh, caster_model, tint, true) != 1) {
        printf("FAIL: engine init 3D scene population failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_camera_3d_persp_init(&cam, W, H, 0.0f, 2.2f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&cam, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&cam, 0.1f, 50.0f);
    if (!zcsr_linear_space_bind_3d_persp(&cam, &binding)) {
        printf("FAIL: perspective binding rejected\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_camera_3d_ortho_init(&light_cam, W, H, 0.0f, 90.0f, 0.0f,
                              3.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&light_cam, 0.0f, 0.0f, 0.0f);
    if (!zcsr_linear_space_bind_light_ortho(&light_cam, 0.1f, 20.0f,
                                            &binding)) {
        printf("FAIL: light ortho binding rejected\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    binding.shadow.enabled = true;
    binding.shadow.bias = 0.05f;
    binding.shadow.map_size = 512;
    binding.palette.ambient.r = 0.15f;
    binding.palette.ambient.g = 0.15f;
    binding.palette.ambient.b = 0.15f;
    binding.palette.clear_color.r = 0.02f;
    binding.palette.clear_color.g = 0.03f;
    binding.palette.clear_color.b = 0.06f;
    binding.palette.clear_alpha = 1.0f;
    binding.palette.exposure = 1.0f;
    binding.light_count = 1;
    binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
    binding.lights[0].position.x = 0.0f;
    binding.lights[0].position.y = 3.0f;
    binding.lights[0].position.z = 0.0f;
    binding.lights[0].color.r = 1.0f;
    binding.lights[0].color.g = 1.0f;
    binding.lights[0].color.b = 1.0f;
    binding.lights[0].intensity = 1.0f;

    /* Stage 2: Engine Initialized. */
    {
        int depth_test = 0;
        observe_stage("Engine Initialized", r, &depth_test);
        expect_true(depth_test != 0, "depth test enabled at Engine Initialized");
    }

    /* Shadow pass prepares the depth texture; then enter the real 3D main pass. */
    if (!zcsr_gl_3d_begin_shadow(r, &binding)) {
        printf("FAIL: shadow pass begin failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_scene_shadow(r, &shadow_scene, &binding);
    zcsr_gl_3d_end_shadow(r);

    if (!zcsr_gl_3d_begin(r, &binding)) {
        printf("FAIL: main pass begin failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    /* Stage 3: Render Pass Entry (main pass has explicitly reset the baseline). */
    observe_stage("Render Pass Entry", r, &depth_test_at_entry);
    expect_true(depth_test_at_entry != 0, "depth test enabled at Render Pass Entry");
    zcsr_gl_3d_draw_scene(r, &main_scene, &binding);
    zcsr_gl_3d_end(r);

    /* Stage 4: Render Pass Exit. */
    observe_stage("Render Pass Exit", r, NULL);

    if (!zcsr_gl_read_rgba(r, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: readback failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    expect_true(out_w == W && out_h == H, "readback returned surface dimensions");

    /* Stage 5: Next Frame Entry. */
    observe_stage("Next Frame Entry", r, NULL);

    zcsr_gl_destroy(r);
    zcsr_surface_destroy(surface);
    if (failures == 0) {
        printf("[PASS] GL depth stage audit: all five stages observed; depth baseline verified\n");
        return 0;
    }
    printf("FAIL: GL depth stage audit had %d failure(s)\n", failures);
    return 1;
}

int main(void) {
    return run_gl();
}