/* test_linear_space_production.c — production-path integration audit.
 *
 * Proves the production modules actually wire together: Coordinator
 * (env × backend) -> strong-typed cameras -> closed-environment config
 * validation -> neutral 3D runtime binding -> GL 3D carrier consumption.
 *
 * The GL-backed section drives the real production Light2D deferred pipeline
 * end to end for both ENV_2D and ENV_2_5D: Coordinator select -> env kind map
 * -> env_input -> set camera -> begin_geometry -> G-buffer face submission ->
 * begin_lighting -> add_light -> end_lighting. It then builds a real 3D
 * scene under the neutral 3D binding for both closed 3D environments and
 * submits it through zcsr_gl_3d_draw_scene.
 *
 * CPU-side Coordinator / camera / binding checks always run. The GL-backed
 * section runs only when a window surface and GL renderer are available;
 * otherwise it records SKIP and exits 77, without faking a context.
 *
 * Exit codes: 0 = all checks passed; 1 = assertion failure; 77 = no usable
 * GL context (recorded as SKIPPED by CTest).
 */
#include "zcsr/texture.h"
#include "zcsr/linear_space.h"
#include "zcsr/light2d.h"
#include "zcsr/linear_space/light2d_bridge.h"
#include "zcsr/gl_render.h"
#include "zcsr/gl_render_l2d_geo.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render3d_scene.h"
#include "zcsr/scene_submit.h"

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

/* ---- CPU Coordinator / camera / binding checks ---------------------------- */

static int test_coordinator_cpu(void) {
    static const zcsr_linear_env_id envs[4] = {
        ZCSR_LINEAR_ENV_2D, ZCSR_LINEAR_ENV_2_5D,
        ZCSR_LINEAR_ENV_3D_ORTHO, ZCSR_LINEAR_ENV_3D_PERSPECTIVE
    };
    static const zcsr_linear_backend reserved[3] = {
        ZCSR_LINEAR_BACKEND_VULKAN,
        ZCSR_LINEAR_BACKEND_D3D12,
        ZCSR_LINEAR_BACKEND_METAL
    };
    zcsr_light2d_env_kind kind;
    int e;
    int b;

    /* GL: every closed environment selects and the cell is IMPLEMENTED. */
    for (e = 0; e < 4; ++e) {
        zcsr_linear_space_selection selection;
        zcsr_linear_backend_status cell;
        bool ok;

        cell = zcsr_linear_space_env_backend_status(envs[e],
                                                    ZCSR_LINEAR_BACKEND_GL);
        expect_true(cell == ZCSR_LINEAR_BACKEND_IMPLEMENTED,
                    "GL env cell implemented");
        memset(&selection, 0, sizeof selection);
        ok = zcsr_linear_space_select(envs[e], ZCSR_LINEAR_BACKEND_GL,
                                      &selection);
        expect_true(ok, "GL select succeeds");
        expect_true(selection.env_id == envs[e], "selection env id");
        expect_true(selection.env != NULL, "selection env descriptor");
    }

    /* Reserved backends: every cell TARGET_UNIMPLEMENTED, select refuses and
     * leaves *out untouched. */
    for (b = 0; b < 3; ++b) {
        for (e = 0; e < 4; ++e) {
            zcsr_linear_space_selection selection;
            zcsr_linear_backend_status cell;
            selection.env_id = (zcsr_linear_env_id)-1;
            cell = zcsr_linear_space_env_backend_status(envs[e], reserved[b]);
            expect_true(cell == ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
                        "reserved env cell unimplemented");
            expect_true(!zcsr_linear_space_select(envs[e], reserved[b],
                                                  &selection),
                        "reserved backend select refuses");
            expect_true(selection.env_id == (zcsr_linear_env_id)-1,
                        "reserved select leaves out untouched");
        }
    }

    /* Linear env -> Light2D env kind mapping: only 2D / 2.5D map. */
    expect_true(zcsr_light2d_env_kind_from_linear_env(
                    ZCSR_LINEAR_ENV_2D, &kind) &&
                kind == ZCSR_LIGHT2D_ENV_2D, "2D maps to Light2D ENV_2D");
    expect_true(zcsr_light2d_env_kind_from_linear_env(
                    ZCSR_LINEAR_ENV_2_5D, &kind) &&
                kind == ZCSR_LIGHT2D_ENV_2_5D, "2.5D maps to Light2D ENV_2_5D");
    expect_true(!zcsr_light2d_env_kind_from_linear_env(
                    ZCSR_LINEAR_ENV_3D_ORTHO, &kind),
                "ortho env does not map to Light2D");
    expect_true(!zcsr_light2d_env_kind_from_linear_env(
                    ZCSR_LINEAR_ENV_3D_PERSPECTIVE, &kind),
                "persp env does not map to Light2D");
    return failures ? 1 : 0;
}

static int test_bindings_cpu(void) {
    zcsr_camera_3d_persp persp_cam;
    zcsr_camera_3d_ortho ortho_cam;
    zcsr_linear_space_3d_binding persp_binding;
    zcsr_linear_space_3d_binding ortho_binding;
    zcsr_mat4 identity;
    int i;

    zcsr_gl_3d_mat4_identity(identity.m);

    zcsr_camera_3d_persp_init(&persp_cam, W, H, 3.0f, 2.0f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&persp_cam, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&persp_cam, 0.1f, 50.0f);
    expect_true(zcsr_linear_space_bind_3d_persp(&persp_cam, &persp_binding),
                "persp binding builds");
    expect_true(persp_binding.env_id == ZCSR_LINEAR_ENV_3D_PERSPECTIVE,
                "persp binding env pairing");
    expect_true(persp_binding.env != NULL, "persp binding env descriptor");
    expect_true(zcsr_linear_binding_3d_is_valid(&persp_binding),
                "persp binding valid");

    zcsr_camera_3d_ortho_init(&ortho_cam, W, H, 0.0f, 90.0f, 0.0f,
                              3.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&ortho_cam, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_linear_space_bind_3d_ortho(&ortho_cam, 0.1f, 20.0f,
                                               &ortho_binding),
                "ortho binding builds");
    expect_true(ortho_binding.env_id == ZCSR_LINEAR_ENV_3D_ORTHO,
                "ortho binding env pairing");
    expect_true(ortho_binding.env != NULL, "ortho binding env descriptor");
    expect_true(zcsr_linear_binding_3d_is_valid(&ortho_binding),
                "ortho binding valid");

    /* View / projection must not be identity (a real camera frame). */
    for (i = 0; i < 16; ++i) {
        if (persp_binding.view.m[i] != identity.m[i] ||
            persp_binding.projection.m[i] != identity.m[i]) {
            break;
        }
    }
    expect_true(i < 16, "persp view/projection non-identity");
    for (i = 0; i < 16; ++i) {
        if (ortho_binding.view.m[i] != identity.m[i] ||
            ortho_binding.projection.m[i] != identity.m[i]) {
            break;
        }
    }
    expect_true(i < 16, "ortho view/projection non-identity");

    /* Policy: ortho rejects a point light; persp rejects a parallel light. */
    ortho_binding.light_count = 1;
    ortho_binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
    ortho_binding.lights[0].position.x = 0.0f;
    ortho_binding.lights[0].position.y = 0.0f;
    ortho_binding.lights[0].position.z = 3.0f;
    ortho_binding.lights[0].color.r = 1.0f;
    ortho_binding.lights[0].color.g = 1.0f;
    ortho_binding.lights[0].color.b = 1.0f;
    ortho_binding.lights[0].intensity = 1.0f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&ortho_binding),
                "ortho env rejects point light");

    persp_binding.light_count = 1;
    persp_binding.lights[0].kind = ZCSR_ENV_LIGHT_PARALLEL;
    persp_binding.lights[0].direction.x = 0.0f;
    persp_binding.lights[0].direction.y = -1.0f;
    persp_binding.lights[0].direction.z = 0.0f;
    persp_binding.lights[0].color.r = 1.0f;
    persp_binding.lights[0].color.g = 1.0f;
    persp_binding.lights[0].color.b = 1.0f;
    persp_binding.lights[0].intensity = 1.0f;
    expect_true(!zcsr_linear_binding_3d_is_valid(&persp_binding),
                "persp env rejects parallel light");
    return failures ? 1 : 0;
}

/* ---- GL-backed production section ---------------------------------------- */

static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
static unsigned char light2d_buf[1024u * 1024u];

/* Resolve the closed env through the Coordinator, map it onto the minimal
 * Light2D input, and fill *out. Returns 0 on any Coordinator / mapping step. */
static int coordinator_light2d_input(zcsr_linear_env_id env_id,
                                     zcsr_light2d_env_input* out) {
    zcsr_linear_space_selection sel;
    zcsr_light2d_env_kind kind;

    if (out == NULL) return 0;
    if (!zcsr_linear_space_select(env_id, ZCSR_LINEAR_BACKEND_GL, &sel)) return 0;
    if (sel.env_id != env_id) return 0;
    if (!zcsr_light2d_env_kind_from_linear_env(sel.env_id, &kind)) return 0;
    return zcsr_light2d_env_input_make(kind, out) ? 1 : 0;
}

static void make_point_light(zcsr_light* light) {
    memset(light, 0, sizeof(*light));
    light->type = ZCSR_LIGHT_POINT;
    light->x = 0.0f;
    light->y = 0.0f;
    light->height = 1.0f;
    light->radius = 2.0f;
    light->decay = 0.5f;
    light->dir_x = 0.0f;
    light->dir_y = 0.0f;
    light->dir_z = -1.0f;
    light->inner_angle = 0.2f;
    light->outer_angle = 0.4f;
    light->r = 1.0f;
    light->g = 0.9f;
    light->b = 0.8f;
    light->a = 1.0f;
}

static void make_parallel_light(zcsr_light* light) {
    memset(light, 0, sizeof(*light));
    light->type = ZCSR_LIGHT_PARALLEL;
    light->dir_x = 0.0f;
    light->dir_y = -1.0f;
    light->dir_z = -1.0f;
    light->r = 1.0f;
    light->g = 1.0f;
    light->b = 1.0f;
    light->a = 1.0f;
}

/* One G-buffer face: a centered up-facing quad in world units. */
static void face_quad(float corners[12], float normal[3],
                      float albedo[4], float emissive[4]) {
    static const float p[4][3] = {
        { -1.0f, -1.0f, 0.0f }, { 1.0f, -1.0f, 0.0f },
        { 1.0f, 1.0f, 0.0f }, { -1.0f, 1.0f, 0.0f }
    };
    int i;
    for (i = 0; i < 4; ++i) {
        corners[i * 3 + 0] = p[i][0];
        corners[i * 3 + 1] = p[i][1];
        corners[i * 3 + 2] = p[i][2];
    }
    normal[0] = 0.0f;
    normal[1] = 0.0f;
    normal[2] = 1.0f;
    albedo[0] = 0.8f;
    albedo[1] = 0.85f;
    albedo[2] = 0.9f;
    albedo[3] = 1.0f;
    emissive[0] = 0.0f;
    emissive[1] = 0.0f;
    emissive[2] = 0.0f;
    emissive[3] = 1.0f;
}

/* Run a real Light2D deferred frame on the shared context. `is_2d` picks the
 * typed camera and the allowed light kinds (2D: point + parallel; 2.5D: point
 * only). Geometry is submitted through the G-buffer geometry phase. */
static int run_light2d_frame(zcsr_gl_renderer* renderer, zcsr_light2d_ctx* ctx,
                             zcsr_linear_env_id env_id, int is_2d) {
    zcsr_light2d_env_input input;
    zcsr_camera_2d cam_2d;
    zcsr_camera_2_5d cam_2_5d;
    float corners[12];
    float normal[3];
    float albedo[4];
    float emissive[4];
    zcsr_light point;
    zcsr_light parallel;

    if (!coordinator_light2d_input(env_id, &input)) {
        expect_true(false, "coordinator resolves Light2D env input");
        return 0;
    }
    expect_true(zcsr_light2d_set_env_input(ctx, &input),
                "Light2D accepts env input");

    if (is_2d) {
        expect_true(zcsr_camera_2d_init(&cam_2d, W, H, 0.0f, 0.0f, 96.0f),
                    "2d camera init");
        expect_true(zcsr_light2d_set_camera_2d(ctx, &cam_2d),
                    "Light2D accepts 2d camera");
        expect_true(zcsr_light2d_get_camera_2d(ctx) == &cam_2d,
                    "2d camera pointer stored");
    } else {
        expect_true(zcsr_camera_2_5d_init(&cam_2_5d, W, H, 0.0f, 0.0f,
                                          96.0f, 1.0f),
                    "2.5d camera init");
        expect_true(zcsr_light2d_set_camera_2_5d(ctx, &cam_2_5d),
                    "Light2D accepts 2.5d camera");
        expect_true(zcsr_light2d_get_camera_2_5d(ctx) == &cam_2_5d,
                    "2.5d camera pointer stored");
    }

    if (!zcsr_light2d_begin_geometry(ctx)) {
        expect_true(false, "begin_geometry");
        return 0;
    }

    face_quad(corners, normal, albedo, emissive);
    if (is_2d) {
        expect_true(zcsr_gl_l2d_geo_begin_2d(renderer, &cam_2d),
                    "geo begin 2d");
    } else {
        expect_true(zcsr_gl_l2d_geo_begin_2_5d(renderer, &cam_2_5d),
                    "geo begin 2.5d");
    }
    expect_true(zcsr_gl_l2d_geo_face(renderer, corners, albedo, normal,
                                     emissive),
                "geo face submitted");
    expect_true(zcsr_gl_l2d_geo_end(renderer), "geo end");

    if (!zcsr_light2d_begin_lighting(ctx)) {
        expect_true(false, "begin_lighting");
        return 0;
    }

    make_point_light(&point);
    expect_true(zcsr_light2d_add_light(ctx, &point), "point light added");

    if (is_2d) {
        /* ENV_2D also accepts a parallel light; 2.5D rejects it. */
        make_parallel_light(&parallel);
        expect_true(zcsr_light2d_add_light(ctx, &parallel),
                    "parallel light added on 2d");
    }

    if (!zcsr_light2d_end_lighting(ctx)) {
        expect_true(false, "end_lighting");
        return 0;
    }
    expect_true(!zcsr_gl_renderer_failed(renderer),
                "renderer latch clean after Light2D frame");
    return 1;
}

/* Minimal cube mesh for the 3D production submission. */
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

/* Build the cube mesh, run one main-pass draw under `binding`, assert the
 * submission was accepted and the renderer latch is clean. */
static int submit_3d_scene(zcsr_gl_renderer* renderer,
                            zcsr_linear_space_3d_binding* binding,
                            zcsr_gl_3d_mesh mesh) {
    zcsr_gl_3d_scene scene;
    float model[16];
    float tint[3] = { 1.0f, 0.9f, 0.8f };
    size_t drawn;

    zcsr_gl_3d_scene_init(&scene);
    zcsr_gl_3d_mat4_identity(model);
    if (zcsr_gl_3d_scene_add(&scene, mesh, model, tint, true) != 0) {
        expect_true(false, "3d scene add");
        return 0;
    }

    if (!zcsr_gl_3d_begin(renderer, binding)) {
        expect_true(false, "GL 3D begin accepts binding");
        return 0;
    }
    drawn = zcsr_gl_3d_draw_scene(renderer, &scene, binding);
    zcsr_gl_3d_end(renderer);
    expect_true(drawn > 0u, "3d scene submitted to draw");
    expect_true(!zcsr_gl_renderer_failed(renderer),
                "renderer latch clean after 3d frame");
    return 1;
}

/* Draw the already-loaded cube under a binding produced by a scene_submit 3D
 * begin wrapper. The wrapper has already resolved the binding and begun the
 * GL 3D pass, so this helper must not call gl_3d_begin again. */
static int draw_via_scene_submit(zcsr_gl_renderer* renderer,
                                 zcsr_linear_space_3d_binding* binding,
                                 zcsr_gl_3d_mesh mesh) {
    zcsr_gl_3d_scene scene;
    float model[16];
    float tint[3] = { 0.8f, 0.7f, 0.6f };
    size_t drawn;

    expect_true(zcsr_linear_binding_3d_is_valid(binding),
                "scene_submit wrapper binding valid");
    zcsr_gl_3d_scene_init(&scene);
    zcsr_gl_3d_mat4_identity(model);
    if (zcsr_gl_3d_scene_add(&scene, mesh, model, tint, true) != 0) {
        expect_true(false, "scene_submit path scene add");
        return 0;
    }
    drawn = zcsr_gl_3d_draw_scene(renderer, &scene, binding);
    zcsr_gl_3d_end(renderer);
    expect_true(drawn > 0u, "scene_submit path submitted to draw");
    expect_true(!zcsr_gl_renderer_failed(renderer),
                "renderer latch clean after scene_submit frame");
    return 1;
}

static int test_gl_production(void) {
    zcsr_surface* surface;
    zcsr_gl_renderer* renderer;
    zcsr_light2d_ctx* l2d;
    zcsr_light2d_limits limits;
    size_t required;
    zcsr_gl_3d_vertex verts[8];
    uint32_t indices[36];
    zcsr_gl_3d_mesh_desc mesh_desc;
    zcsr_gl_3d_mesh mesh;
    zcsr_camera_3d_persp persp_cam;
    zcsr_camera_3d_ortho ortho_cam;
    zcsr_linear_space_3d_binding persp_binding;
    zcsr_linear_space_3d_binding ortho_binding;

    surface = zcsr_surface_create("zcsr production audit",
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
    renderer = zcsr_gl_create_with_backend(surface, renderer_buf,
                                           sizeof renderer_buf,
                                           ZCSR_RENDER_BACKEND_GPU);
#if defined(_WIN32)
    ShowWindow((HWND)zcsr_surface_native_handle(surface), SW_HIDE);
#endif
    if (!renderer) {
        printf("SKIP: zcsr_gl_create returned NULL (no GL 3.3 core context)\n");
        zcsr_surface_destroy(surface);
        return 77;
    }
    zcsr_gl_set_vsync(renderer, false);

    /* Real Light2D deferred pipeline: ENV_2D then ENV_2_5D. */
    zcsr_light2d_limits_default(ZCSR_LIGHT_QUALITY_HIGH, &limits);
    required = zcsr_light2d_buffer_bytes_required_ex(&limits);
    if (required == 0u || required > sizeof(light2d_buf)) {
        printf("SKIP: light2d caller buffer sized out of range\n");
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 77;
    }
    l2d = zcsr_light2d_create_ex(renderer,
                                 ZCSR_LIGHT_QUALITY_HIGH,
                                 ZCSR_LIGHT_QUALITY_HIGH,
                                 &limits, W, H,
                                 light2d_buf, sizeof light2d_buf);
    if (!l2d) {
        printf("SKIP: light2d deferred context unavailable (no G-buffer / "
               "MRT4 / RGBA16F)\n");
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return 77;
    }

    if (!run_light2d_frame(renderer, l2d, ZCSR_LINEAR_ENV_2D, 1)) {
        expect_true(false, "2D production Light2D frame");
    }
    if (!run_light2d_frame(renderer, l2d, ZCSR_LINEAR_ENV_2_5D, 0)) {
        expect_true(false, "2.5D production Light2D frame");
    }
    zcsr_light2d_destroy(l2d);

    /* Real 3D scene submission under the neutral bindings for both closed 3D
     * environments. */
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
    if (mesh == 0u) {
        expect_true(false, "3d mesh create");
        zcsr_gl_destroy(renderer);
        zcsr_surface_destroy(surface);
        return failures ? 1 : 0;
    }

    /* Perspective closed environment: POINT light only. */
    zcsr_camera_3d_persp_init(&persp_cam, W, H, 3.0f, 2.0f, 4.0f,
                              0.0f, 0.0f, 51.6f);
    zcsr_camera_3d_persp_look_at(&persp_cam, 0.0f, 0.0f, 0.0f);
    zcsr_camera_3d_persp_set_clip(&persp_cam, 0.1f, 50.0f);
    if (zcsr_linear_space_bind_3d_persp(&persp_cam, &persp_binding)) {
        persp_binding.light_count = 1;
        persp_binding.lights[0].kind = ZCSR_ENV_LIGHT_POINT;
        persp_binding.lights[0].position.x = 0.0f;
        persp_binding.lights[0].position.y = 0.0f;
        persp_binding.lights[0].position.z = 3.0f;
        persp_binding.lights[0].color.r = 1.0f;
        persp_binding.lights[0].color.g = 1.0f;
        persp_binding.lights[0].color.b = 1.0f;
        persp_binding.lights[0].intensity = 1.0f;
        persp_binding.palette.ambient.r = 0.18f;
        persp_binding.palette.ambient.g = 0.18f;
        persp_binding.palette.ambient.b = 0.20f;
        persp_binding.palette.clear_color.r = 0.02f;
        persp_binding.palette.clear_color.g = 0.03f;
        persp_binding.palette.clear_color.b = 0.06f;
        persp_binding.palette.clear_alpha = 1.0f;
        submit_3d_scene(renderer, &persp_binding, mesh);
    } else {
        expect_true(false, "persp binding builds for GL section");
    }

    /* Orthographic closed environment: PARALLEL light only. */
    zcsr_camera_3d_ortho_init(&ortho_cam, W, H, 0.0f, 90.0f, 0.0f,
                               3.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&ortho_cam, 0.0f, 0.0f, 0.0f);
    if (zcsr_linear_space_bind_3d_ortho(&ortho_cam, 0.1f, 20.0f,
                                        &ortho_binding)) {
        ortho_binding.light_count = 1;
        zcsr_linear_binding_light_default_parallel(
            &ortho_binding.lights[0],
            (zcsr_vec3){ 0.0f, -1.0f, 0.0f },
            (zcsr_linear_rgb){ 1.0f, 1.0f, 1.0f }, 1.0f);
        ortho_binding.palette.ambient.r = 0.18f;
        ortho_binding.palette.ambient.g = 0.18f;
        ortho_binding.palette.ambient.b = 0.20f;
        ortho_binding.palette.clear_color.r = 0.02f;
        ortho_binding.palette.clear_color.g = 0.03f;
        ortho_binding.palette.clear_color.b = 0.06f;
        ortho_binding.palette.clear_alpha = 1.0f;
        submit_3d_scene(renderer, &ortho_binding, mesh);
    } else {
        expect_true(false, "ortho binding builds for GL section");
    }

    /* scene_submit 3D begin wrappers: coordinator-resolved binding + GL 3D
     * carrier begin through the production entry, instead of a direct bind. */
    {
        zcsr_linear_space_3d_binding persp_binding2;
        zcsr_linear_space_3d_binding ortho_binding2;

        /* NULL renderer / NULL camera are rejected before any bind or GL call. */
        expect_true(!zcsr_scene_submit_3d_begin_persp(NULL, &persp_cam, NULL),
                    "scene_submit persp rejects NULL renderer");
        expect_true(!zcsr_scene_submit_3d_begin_persp(renderer, NULL, NULL),
                    "scene_submit persp rejects NULL camera");
        expect_true(!zcsr_scene_submit_3d_begin_ortho(NULL, &ortho_cam,
                                                       0.1f, 20.0f, NULL),
                    "scene_submit ortho rejects NULL renderer");
        expect_true(!zcsr_scene_submit_3d_begin_ortho(renderer, NULL,
                                                      0.1f, 20.0f, NULL),
                    "scene_submit ortho rejects NULL camera");

        if (zcsr_scene_submit_3d_begin_persp(renderer, &persp_cam,
                                             &persp_binding2)) {
            draw_via_scene_submit(renderer, &persp_binding2, mesh);
        } else {
            expect_true(false, "scene_submit persp begin wrapper");
        }
        if (zcsr_scene_submit_3d_begin_ortho(renderer, &ortho_cam,
                                              0.1f, 20.0f, &ortho_binding2)) {
            draw_via_scene_submit(renderer, &ortho_binding2, mesh);
        } else {
            expect_true(false, "scene_submit ortho begin wrapper");
        }
    }

    zcsr_gl_3d_mesh_destroy(renderer, mesh);
    zcsr_gl_destroy(renderer);
    zcsr_surface_destroy(surface);
    return failures ? 1 : 0;
}

int main(void) {
    int cpu_rc;
    int gl_rc;

    cpu_rc = test_coordinator_cpu();
    if (cpu_rc != 0) {
        printf("FAIL: Coordinator CPU checks failed\n");
        return 1;
    }
    cpu_rc = test_bindings_cpu();
    if (cpu_rc != 0) {
        printf("FAIL: binding CPU checks failed\n");
        return 1;
    }

    gl_rc = test_gl_production();
    if (gl_rc == 77) {
        printf("SKIP: GL production context unavailable; CPU checks already ran\n");
        return 77;
    }
    if (gl_rc != 0) return 1;
    printf("PASS: production Coordinator -> camera -> binding -> GL 3D carrier\n");
    return 0;
}
