/* tests/audit/test_light2d_b.c — Light2D coordinator + GL acceptance audit.
 *
 * Linked targets: zcsr_light2d plus the coordinator
 * (zcsr_linear_space), which resolves the closed env on the GL carrier. The
 * GL renderer arrives transitively through zcsr_light2d's own public closure.
 *
 * B-CPU: the external coordinator selects an environment through the existing
 * factory, reads its public `id` field, and maps that choice onto the Light2D
 * minimal env-input contract. The whole environment descriptor is never handed
 * to Light2D; the input carries no projection identity and no S/P/L
 * coefficients. The CPU checks pin the 2D / 2.5D light-type and shadow/normal
 * rules and the no-cross-environment-mixing rejection.
 *
 * B-GL: create a real desktop OpenGL 3.3 Core surface + renderer, build one
 * Light2D context, and complete a real lighting draw under both ENV_2D and
 * ENV_2_5D minimal inputs. Each rejected light type is refused by add_light in
 * the lighting phase; each accepted light is drawn through end_lighting. A
 * renderer failure latch is checked after every frame.
 *
 * Exit codes:
 *   0  = all CPU and GL checks passed
 *   1  = an assertion failed (message printed)
 *   77 = GL surface / renderer / Light2D deferred context unavailable on this
 *        host (headless, no GL 3.3 core, or missing RGBA16F/MRT4); reported as
 *        an environment obstacle, never a silent success.
 */
#include "zcsr/light2d.h"
#include "zcsr/linear_space/light2d_bridge.h"
#include "zcsr/gl_render.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

#define B_W 320
#define B_H 240

static int failures = 0;
static int checks = 0;

#define CHECK(cond, name)                                              \
    do {                                                               \
        ++checks;                                                      \
        if (!(cond)) {                                                 \
            ++failures;                                                \
            printf("FAIL: %s (line %d)\n", name, __LINE__);           \
        }                                                              \
    } while (0)

/* ------------------------------------------------------------------ CPU -- */

/* Coordinator: select the closed environment on the GL carrier, then map the
 * selected env id onto the minimal Light2D input through the pure mapping
 * helper. The whole descriptor stops here; Light2D receives only the input. */
static int coordinator_map(zcsr_linear_env_id env_id,
                          zcsr_light2d_env_input* out)
{
    zcsr_linear_space_selection sel;
    zcsr_light2d_env_kind kind;
    if (out == NULL) return 0;
    if (!zcsr_linear_space_select(env_id, ZCSR_LINEAR_BACKEND_GL, &sel)) return 0;
    if (sel.env_id != env_id) return 0;
    if (!zcsr_light2d_env_kind_from_linear_env(sel.env_id, &kind)) return 0;
    return zcsr_light2d_env_input_make(kind, out) ? 1 : 0;
}

static void make_light(zcsr_light* light, zcsr_light_type type)
{
    memset(light, 0, sizeof(*light));
    light->type = type;
    light->x = 0.0f;
    light->y = 0.0f;
    light->height = 1.0f;
    light->radius = 2.0f;
    light->decay = 0.5f;
    light->dir_x = 0.0f;
    light->dir_y = 0.0f;
    light->dir_z = -1.0f;
    light->r = 1.0f;
    light->g = 0.9f;
    light->b = 0.8f;
    light->a = 1.0f;
}

static int test_cpu_coordinator(void)
{
    zcsr_light2d_env_input in2d;
    zcsr_light2d_env_input in25;
    zcsr_light2d_env_input canonical2d;
    zcsr_light2d_env_input canonical25;
    zcsr_light point;
    zcsr_light parallel;

    CHECK(coordinator_map(ZCSR_LINEAR_ENV_2D, &in2d),
          "coordinator selects 2d env");
    CHECK(coordinator_map(ZCSR_LINEAR_ENV_2_5D, &in25),
          "coordinator selects 2.5d env");

    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2D, &canonical2d),
          "canonical 2d make");
    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2_5D, &canonical25),
          "canonical 2.5d make");
    CHECK(memcmp(&in2d, &canonical2d, sizeof(in2d)) == 0,
          "coordinator 2d input matches canonical contract");
    CHECK(memcmp(&in25, &canonical25, sizeof(in25)) == 0,
          "coordinator 2.5d input matches canonical contract");

    CHECK(zcsr_light2d_env_input_is_valid(&in2d), "2d input valid");
    CHECK(zcsr_light2d_env_input_is_valid(&in25), "2.5d input valid");

    make_light(&point, ZCSR_LIGHT_POINT);
    make_light(&parallel, ZCSR_LIGHT_PARALLEL);

    /* ENV_2D: point + parallel accepted. */
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &point),
          "2d accepts point");
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &parallel),
          "2d accepts parallel");

    /* ENV_2_5D: point only; parallel rejected. */
    CHECK(zcsr_light2d_env_input_accepts_light(&in25, &point),
          "2.5d accepts point");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in25, &parallel),
          "2.5d rejects parallel");

    /* Quality gate: deferred carrier only on HIGH/ULTRA. */
    CHECK(zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_HIGH),
          "2d supported HIGH");
    CHECK(zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_ULTRA),
          "2.5d supported ULTRA");
    CHECK(!zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_LOW),
          "2d rejects LOW");
    CHECK(!zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_MEDIUM),
          "2.5d rejects MEDIUM");

    /* Cross-environment mixing: a 2.5D input cannot keep parallel enabled, and
     * a 2D input cannot require ray_shadows or enable the closed SPOT flag. */
    {
        zcsr_light2d_env_input bad;
        bad = in25;
        bad.allow_parallel = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "2.5d parallel mixing rejected");

        bad = in2d;
        bad.require_ray_shadows = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "2d ray_shadows mixing rejected");

        bad = in2d;
        bad.allow_spot = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "2d spot mixing rejected");

        bad = in25;
        bad.require_normals = false;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "2.5d normals mixing rejected");
    }

    return failures == 0 ? 0 : 1;
}

/* ------------------------------------------------------------------ GL --- */

static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
static unsigned char light2d_buf[1024u * 1024u];
static unsigned char pixels[B_W * B_H * 4u];

/* One lighting frame on the shared context. When reject != accept, the reject
 * light must be refused by add_light and the accept light drawn; when
 * reject == accept there is no rejected type in this policy, so only the
 * accepted light is submitted. */
static int run_frame(zcsr_gl_renderer* renderer, zcsr_light2d_ctx* ctx,
                     const zcsr_light2d_env_input* in,
                     const zcsr_camera_2d* cam2d,
                     const zcsr_camera_2_5d* cam25,
                     zcsr_light_type reject,
                     zcsr_light_type accept)
{
    zcsr_light bad_light;
    zcsr_light good_light;
    zcsr_light2d_env_input stored;

    CHECK(zcsr_light2d_set_env_input(ctx, in), "bind env input");
    if (in->kind == ZCSR_LIGHT2D_ENV_2D) {
        CHECK(zcsr_light2d_set_camera_2d(ctx, cam2d), "bind 2d camera");
    } else {
        CHECK(zcsr_light2d_set_camera_2_5d(ctx, cam25), "bind 2.5d camera");
    }
    zcsr_light2d_get_env_input(ctx, &stored);
    CHECK(stored.kind == in->kind, "stored env kind round-trips");

    if (!zcsr_light2d_begin_geometry(ctx)) {
        CHECK(0, "begin_geometry");
        return 0;
    }
    if (!zcsr_light2d_begin_lighting(ctx)) {
        CHECK(0, "begin_lighting");
        return 0;
    }

    /* When reject != accept, the reject light must be refused by add_light;
     * when reject == accept there is no rejected Light2D type in this policy
     * (SPOT is closed at the validator level, covered by the CPU checks above),
     * so only the accepted light is submitted. */
    if (reject != accept) {
        make_light(&bad_light, reject);
        CHECK(!zcsr_light2d_add_light(ctx, &bad_light),
              "rejected light type refused");
    }

    make_light(&good_light, accept);
    CHECK(zcsr_light2d_add_light(ctx, &good_light),
          "accepted light type added");

    if (!zcsr_light2d_end_lighting(ctx)) {
        CHECK(0, "end_lighting");
        return 0;
    }
    CHECK(!zcsr_gl_renderer_failed(renderer), "renderer latch clean after frame");
    return 1;
}

static int test_gl_draw(zcsr_gl_renderer* renderer)
{
    zcsr_light2d_limits limits;
    size_t required;
    zcsr_light2d_ctx* ctx;
    zcsr_light2d_env_input in2d;
    zcsr_light2d_env_input in25;
    int out_w = 0;
    int out_h = 0;

    zcsr_light2d_limits_default(ZCSR_LIGHT_QUALITY_HIGH, &limits);
    required = zcsr_light2d_buffer_bytes_required_ex(&limits);
    CHECK(required > 0u && required <= sizeof(light2d_buf),
          "light2d caller buffer sized");

    ctx = zcsr_light2d_create_ex(renderer,
                                 ZCSR_LIGHT_QUALITY_HIGH,
                                 ZCSR_LIGHT_QUALITY_HIGH,
                                 &limits, B_W, B_H,
                                 light2d_buf, sizeof(light2d_buf));
    if (ctx == NULL) {
        printf("SKIP: light2d deferred context unavailable (no G-buffer / "
               "MRT4 / RGBA16F); GL audit cannot run\n");
        return 77;
    }

    {
        zcsr_camera_2d cam2;
        zcsr_camera_2_5d cam25;

        CHECK(zcsr_camera_2d_init(&cam2, B_W, B_H, 0.0f, 0.0f, 96.0f),
              "2d camera init");
        CHECK(zcsr_camera_2_5d_init(&cam25, B_W, B_H, 0.0f, 0.0f, 96.0f, 1.0f),
              "2.5d camera init");

        /* Fail closed: without a bound env input and matching camera the
         * lighting phase must refuse rather than fall back to any built-in
         * formula. */
        CHECK(zcsr_light2d_begin_geometry(ctx), "fail-closed begin_geometry");
        CHECK(!zcsr_light2d_begin_lighting(ctx),
              "fail-closed begin_lighting rejected");

        CHECK(coordinator_map(ZCSR_LINEAR_ENV_2D, &in2d), "coordinator 2d input");
        CHECK(coordinator_map(ZCSR_LINEAR_ENV_2_5D, &in25),
              "coordinator 2.5d input");

        /* ENV_2D frame: point and parallel are both accepted; SPOT is closed
         * at the validator level (checked in the CPU coordinator section). */
        if (!run_frame(renderer, ctx, &in2d, &cam2, &cam25,
                       ZCSR_LIGHT_PARALLEL, ZCSR_LIGHT_PARALLEL)) {
            zcsr_light2d_destroy(ctx);
            return 1;
        }

        /* ENV_2_5D frame: parallel rejected; point accepted and drawn. */
        if (!run_frame(renderer, ctx, &in25, &cam2, &cam25,
                       ZCSR_LIGHT_PARALLEL, ZCSR_LIGHT_POINT)) {
            zcsr_light2d_destroy(ctx);
            return 1;
        }

        /* Cross-env frame on the same context: rebinding 2D must not keep the
         * 2.5D point-only constraint. */
        if (!run_frame(renderer, ctx, &in2d, &cam2, &cam25,
                       ZCSR_LIGHT_PARALLEL, ZCSR_LIGHT_PARALLEL)) {
            zcsr_light2d_destroy(ctx);
            return 1;
        }

        /* Regression: a camera whose viewport does not match the context size
         * must not shift the footprint. Per the light2d.h contract the helper
         * copies the bound camera and overrides view_w/view_h with the context
         * width/height. Bind a mismatched camera and confirm the frame still
         * draws with no renderer latch. */
        {
            zcsr_camera_2d cam2_off;
            zcsr_camera_2_5d cam25_off;
            CHECK(zcsr_camera_2d_init(&cam2_off, B_W + 64, B_H + 32,
                                     0.0f, 0.0f, 96.0f),
                  "2d mismatched-viewport camera init");
            CHECK(zcsr_camera_2_5d_init(&cam25_off, B_W + 64, B_H + 32,
                                        0.0f, 0.0f, 96.0f, 1.0f),
                  "2.5d mismatched-viewport camera init");
            if (!run_frame(renderer, ctx, &in2d, &cam2_off, &cam25_off,
                           ZCSR_LIGHT_PARALLEL, ZCSR_LIGHT_PARALLEL)) {
                zcsr_light2d_destroy(ctx);
                return 1;
            }
        }
    }

    /* Read back the unified linear frame to prove a real framebuffer was
     * written, not just object creation. */
    CHECK(zcsr_gl_read_rgba(renderer, pixels, sizeof(pixels), &out_w, &out_h),
          "frame readback");
    CHECK(out_w == B_W && out_h == B_H, "readback dimensions match");

    zcsr_light2d_destroy(ctx);
    return failures == 0 ? 0 : 1;
}

int main(void)
{
    /* CPU coordinator checks run without any GL context. */
    if (test_cpu_coordinator() != 0) {
        printf("FAIL: light2d_b CPU coordinator checks: %d/%d failed\n",
               failures, checks);
        return 1;
    }

    zcsr_rect bounds = {0, 0, B_W, B_H};
    zcsr_display_info display;
    zcsr_surface* surface;
    zcsr_gl_renderer* renderer;

    if (zcsr_display_get(0, &display) && display.width > 0 &&
        display.height > 0) {
        bounds.x = (display.width - bounds.w) / 2;
        bounds.y = (display.height - bounds.h) / 2;
    }

    surface = zcsr_surface_create("zcsr light2d audit B", bounds);
    if (!surface) {
        printf("SKIP: no window surface (headless / no DISPLAY); GL audit "
               "cannot run\n");
        return 77;
    }
    zcsr_surface_set_client_size(surface, B_W, B_H);

#if defined(_WIN32)
    /* Off-screen during WGL context creation; hidden again afterwards, so a
     * local ctest run does not cover the user's desktop. */
    SetWindowPos((HWND)zcsr_surface_native_handle(surface), 0, -10000, -10000,
                 B_W, B_H, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
#endif

    renderer = zcsr_gl_create(surface, renderer_buf, sizeof(renderer_buf));

#if defined(_WIN32)
    ShowWindow((HWND)zcsr_surface_native_handle(surface), SW_HIDE);
#endif

    if (!renderer) {
        printf("SKIP: zcsr_gl_create returned NULL (no GL 3.3 core context); "
               "GL audit cannot run\n");
        zcsr_surface_destroy(surface);
        return 77;
    }
    zcsr_gl_set_vsync(renderer, false);

    int rc = test_gl_draw(renderer);

    zcsr_gl_destroy(renderer);
    zcsr_surface_destroy(surface);

    if (rc == 77) {
        return 77;
    }
    if (rc != 0) {
        printf("FAIL: light2d_b GL checks: %d/%d failed\n", failures, checks);
        return 1;
    }
    printf("PASS: light2d_b audit: %d CPU+GL checks passed\n", checks);
    return 0;
}
