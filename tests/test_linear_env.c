/* tests/test_linear_env.c — closed linear render environments.
 * Pure CPU: each factory owns its projection and its shadow/palette/light
 * formulas. The test verifies the four identities are not interchangeable
 * and that the shared composition does not know the internal formula. */
#include "zcsr/linear_space.h"
#include "zcsr/linear_space/detail_2d_common.h"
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

static int approx(float a, float b) {
    return fabsf(a - b) < 1e-4f;
}

static zcsr_mat4 identity(void) {
    zcsr_mat4 m = {{0.0f}};
    m.m[0] = 1.0f;
    m.m[5] = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

static zcsr_linear_rgb rgb(float r, float g, float b) {
    zcsr_linear_rgb c;
    c.r = r;
    c.g = g;
    c.b = b;
    return c;
}

int main(void) {
    const zcsr_linear_env* env2d = zcsr_linear_env_2d();
    const zcsr_linear_env* env25 = zcsr_linear_env_2_5d();
    const zcsr_linear_env* env3o = zcsr_linear_env_3d_ortho();
    const zcsr_linear_env* env3p = zcsr_linear_env_3d_perspective();
    zcsr_env_config cfg2d;
    zcsr_env_config cfg25;
    zcsr_env_config cfg3d;
    zcsr_screen_point screen;
    zcsr_vec3 world;
    zcsr_vec3 surface;
    zcsr_vec3 normal;
    zcsr_shadow_box box;
    zcsr_shadow_query shadow;
    zcsr_palette_query palette;
    zcsr_light_query light;
    zcsr_linear_rgb out;
    zcsr_linear_rgb lights[1];
    float visibility[1];
    zcsr_mat4 view;
    zcsr_mat4 projection;
    float depth_lit[9];
    float depth_dark[9];
    zcsr_shadow_map map;
    int i;

    CHECK(env2d != NULL && env2d->id != NULL, "2d factory");
    CHECK(env25 != NULL && env25->id != NULL, "2.5d factory");
    CHECK(env3o != NULL && env3o->id != NULL, "3d ortho factory");
    CHECK(env3p != NULL && env3p->id != NULL, "3d perspective factory");
    CHECK(env2d != env25 && env25 != env3o && env3o != env3p,
          "environments are distinct descriptors");

    /* Light-kind policy travels with the env descriptor. The binding layer must
     * not switch on env_id to rebuild this table. */
    CHECK(zcsr_env_allows_light(env2d, ZCSR_ENV_LIGHT_POINT) &&
          zcsr_env_allows_light(env2d, ZCSR_ENV_LIGHT_PARALLEL) &&
          !zcsr_env_allows_light(env2d, ZCSR_ENV_LIGHT_SPOT),
          "2d allows point/parallel, not spot");
    CHECK(zcsr_env_allows_light(env25, ZCSR_ENV_LIGHT_POINT) &&
          !zcsr_env_allows_light(env25, ZCSR_ENV_LIGHT_PARALLEL) &&
          !zcsr_env_allows_light(env25, ZCSR_ENV_LIGHT_SPOT),
          "2.5d allows point only");
    CHECK(zcsr_env_allows_light(env3o, ZCSR_ENV_LIGHT_PARALLEL) &&
          !zcsr_env_allows_light(env3o, ZCSR_ENV_LIGHT_POINT) &&
          !zcsr_env_allows_light(env3o, ZCSR_ENV_LIGHT_SPOT),
          "3d ortho allows parallel only");
    CHECK(zcsr_env_allows_light(env3p, ZCSR_ENV_LIGHT_POINT) &&
          zcsr_env_allows_light(env3p, ZCSR_ENV_LIGHT_SPOT) &&
          !zcsr_env_allows_light(env3p, ZCSR_ENV_LIGHT_PARALLEL),
          "3d perspective allows point/spot");
    CHECK(!zcsr_env_allows_light(NULL, ZCSR_ENV_LIGHT_POINT),
          "null env rejects every kind");

    /* Shared 2D/2.5D algebra: one implementation, two environments. */
    CHECK(zcsr_linear_clamp01(-1.0f) == 0.0f &&
          zcsr_linear_clamp01(2.0f) == 1.0f, "shared clamp01");
    CHECK(approx(zcsr_linear_radial_fade(0.5f, 2.0f, 1.0f), 0.5f),
          "shared radial fade");

    /* --- 2D projection: no z, no shear --- */
    zcsr_env_config_2d(&cfg2d, 320, 240, 0.0f, 0.0f, 2.0f);
    CHECK(env2d->config_valid(&cfg2d), "2d config accepted");
    world = (zcsr_vec3){1.0f, 2.0f, 3.0f};
    env2d->project(env2d, &cfg2d, &world, &screen);
    CHECK(approx(screen.x, 162.0f), "2d screen x");
    CHECK(approx(screen.y, 124.0f), "2d screen y ignores z");
    CHECK(approx(screen.depth, 0.0f), "2d depth is zero");

    /* --- 2.5D projection: height shear + sort key --- */
    zcsr_env_config_2_5d(&cfg25, 320, 240, 0.0f, 0.0f, 2.0f, 0.5f);
    CHECK(env25->config_valid(&cfg25), "2.5d config accepted");
    env25->project(env25, &cfg25, &world, &screen);
    CHECK(approx(screen.x, 162.0f), "2.5d screen x");
    CHECK(approx(screen.y, 121.0f), "2.5d screen y uses height shear");
    CHECK(approx(screen.depth, 3.0f), "2.5d depth is z");
    CHECK(approx(screen.sort_key, 4.0f), "2.5d sort key");

    /* env sort_key must equal the camera's own q-key across k / center / height. */
    {
        zcsr_camera_2_5d cam;
        static const float ks[] = { 0.5f, 0.0f, 1.0f, 0.25f };
        static const float cxs[] = { 0.0f, 1.5f, -2.0f, 0.75f };
        static const float wzs[] = { 3.0f, 0.0f, 1.5f, 2.0f };
        int idx;
        for (idx = 0; idx < 4; ++idx) {
            zcsr_env_config_2_5d(&cfg25, 320, 240, cxs[idx], 0.0f, 2.0f, ks[idx]);
            if (!env25->config_valid(&cfg25)) continue;
            cam.center_x = cxs[idx];
            cam.center_y = 0.0f;
            cam.px_per_unit = 2.0f;
            cam.height_shear = ks[idx];
            cam.view_w = 320;
            cam.view_h = 240;
            world = (zcsr_vec3){ 1.0f, 2.0f, wzs[idx] };
            env25->project(env25, &cfg25, &world, &screen);
            {
                const float qcam = zcsr_camera_2_5d_sort_key(
                    &cam, world.x, world.y, world.z);
                CHECK(approx(screen.sort_key, qcam),
                      "env sort_key matches camera q-key");
            }
        }
    }

    /* k=0 remains the 2.5D environment's boundary, not a 2D identity. */
    cfg25.u.two_5d.height_shear = 0.0f;
    env25->project(env25, &cfg25, &world, &screen);
    CHECK(approx(screen.y, 124.0f), "2.5d k=0 boundary");
    CHECK(cfg25.id == ZCSR_LINEAR_ENV_2_5D, "k=0 does not re-tag the env");

    /* --- 3D orthographic projection --- */
    view = identity();
    projection = identity();
    zcsr_env_config_3d(&cfg3d, ZCSR_LINEAR_ENV_3D_ORTHO,
                       320, 240, &view, &projection);
    CHECK(env3o->config_valid(&cfg3d), "3d ortho config accepted");
    world = (zcsr_vec3){0.25f, 0.5f, 0.0f};
    env3o->project(env3o, &cfg3d, &world, &screen);
    CHECK(approx(screen.x, 200.0f), "3d ortho screen x");
    CHECK(approx(screen.y, 60.0f), "3d ortho screen y");
    CHECK(approx(screen.depth, 0.0f), "3d ortho depth");

    /* --- 3D perspective projection: w = -z, then divide --- */
    projection = identity();
    projection.m[11] = -1.0f;
    projection.m[15] = 0.0f;
    zcsr_env_config_3d(&cfg3d, ZCSR_LINEAR_ENV_3D_PERSPECTIVE,
                       320, 240, &view, &projection);
    CHECK(env3p->config_valid(&cfg3d), "3d perspective config accepted");
    world = (zcsr_vec3){0.5f, 0.0f, -2.0f};
    env3p->project(env3p, &cfg3d, &world, &screen);
    CHECK(approx(screen.x, 200.0f), "3d perspective x after w divide");
    CHECK(approx(screen.y, 120.0f), "3d perspective y after w divide");
    CHECK(approx(screen.depth, -1.0f), "3d perspective depth");

    /* Cross-environment config is refused, not reinterpreted. */
    CHECK(!env3o->config_valid(&cfg2d), "3d ortho refuses 2d config");
    CHECK(!env2d->config_valid(&cfg25), "2d refuses 2.5d config");
    env2d->project(env2d, &cfg25, &world, &screen);
    CHECK(approx(screen.x, 0.0f) && approx(screen.y, 0.0f),
          "wrong config projects to zero, not a fallback");

    /* --- 2D mask shadow --- */
    box = (zcsr_shadow_box){0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 0.7f};
    shadow = (zcsr_shadow_query){{0.0f, 0.0f, 1.0f},
                                 {0.5f, 0.5f, 0.0f},
                                 {0.0f, 0.0f, 1.0f},
                                 &box, 1, 1e-4f, NULL, identity()};
    CHECK(approx(env2d->shadow(env2d, &shadow), 0.3f), "2d mask shadow");
    shadow.surface_position = (zcsr_vec3){2.0f, 0.5f, 0.0f};
    CHECK(approx(env2d->shadow(env2d, &shadow), 1.0f), "2d outside mask lit");

    /* --- 2.5D height-prism shadow --- */
    shadow.surface_position = (zcsr_vec3){0.0f, 0.5f, 0.5f};
    CHECK(approx(env25->shadow(env25, &shadow), 0.3f), "2.5d slab blocks");
    box.min_x = 3.0f;
    box.max_x = 4.0f;
    CHECK(approx(env25->shadow(env25, &shadow), 1.0f), "2.5d outside slab lit");

    /* --- 3D shadow map: 3x3 dark map blocks, bright map is lit --- */
    for (i = 0; i < 9; ++i) {
        depth_dark[i] = 0.0f;
        depth_lit[i] = 1.0f;
    }
    map = (zcsr_shadow_map){depth_dark, 3, 3, 0.0f, 0};
    shadow = (zcsr_shadow_query){{0.0f, 0.0f, 1.0f},
                                 {0.0f, 0.0f, 0.0f},
                                 {0.0f, 0.0f, 1.0f},
                                 NULL, 0, 1e-4f, &map, identity()};
    CHECK(approx(env3o->shadow(env3o, &shadow), 0.0f), "3d dark map shadow");
    map.depth = depth_lit;
    CHECK(approx(env3p->shadow(env3p, &shadow), 1.0f), "3d lit map");
    map.depth = NULL;
    CHECK(approx(env3o->shadow(env3o, &shadow), 1.0f), "3d no map is lit");

    /* Oracle PCF kernel boundary: the oracle samples a square kernel with
     * radius 0..3 (radius 0 = center tap only; radius 1 = 3x3, 9 taps). This
     * is deliberately distinct from the GL 3D forward pass's fixed 4 diagonal
     * taps; the two are not a shared kernel, only a shared shadow contract. */
    {
        static float depth_mixed[9] = {1.0f, 1.0f, 1.0f,
                                       1.0f, 0.0f, 1.0f,
                                       1.0f, 1.0f, 1.0f};
        zcsr_mat4 vp = identity();
        map.depth = depth_mixed;
        map.radius = 0;
        CHECK(approx(zcsr_shadow_pcf(&map, &vp, (zcsr_vec3){0.0f, 0.0f, 0.2f}),
                     0.0f),
              "oracle radius-0 samples the center tap only");
        map.radius = 1;
        CHECK(approx(zcsr_shadow_pcf(&map, &vp, (zcsr_vec3){0.0f, 0.0f, 0.2f}),
                     1.0f - 1.0f / 9.0f),
              "oracle radius-1 samples the 3x3 square kernel");
    }

    /* --- palette: 2D ramp+tint, 2.5D height tint, 3P distance grade --- */
    {
        zcsr_linear_rgb ramp[2] = {{0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}};
        palette = (zcsr_palette_query){rgb(0.0f, 0.0f, 0.0f),
                                       rgb(0.5f, 0.5f, 0.5f),
                                       ramp, 2, 0.5f, 0.0f, 1.0f, 0.0f,
                                       rgb(1.0f, 1.0f, 1.0f)};
        env2d->palette(env2d, &palette, &out);
        CHECK(approx(out.r, 0.25f), "2d ramp*tint");
        palette.z = 1.0f;
        env25->palette(env25, &palette, &out);
        CHECK(approx(out.r, 0.25f), "2.5d height tint");
        palette.albedo = rgb(0.5f, 0.5f, 0.5f);
        palette.tint = rgb(1.0f, 1.0f, 1.0f);
        palette.ramp = NULL;
        palette.ramp_count = 0;
        palette.grade_amount = 0.5f;
        palette.grade_color = rgb(1.0f, 1.0f, 1.0f);
        env3p->palette(env3p, &palette, &out);
        CHECK(approx(out.r, 0.75f), "3d perspective distance grade");
        env3o->palette(env3o, &palette, &out);
        CHECK(approx(out.r, 0.5f), "3d ortho ignores perspective grade");
    }

    /* --- light: 2D radial, 2.5D N·L, 3O parallel, 3P inverse-square --- */
    light = (zcsr_light_query){ZCSR_ENV_LIGHT_POINT, {2.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 0.0f}, rgb(1.0f, 1.0f, 1.0f),
                               1.0f, 2.0f, 1.0f, 0.0f, 0.0f};
    surface = (zcsr_vec3){1.0f, 0.0f, 0.0f};
    normal = (zcsr_vec3){1.0f, 0.0f, 0.0f};
    env2d->light(env2d, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 0.25f), "2d radial light");
    env25->light(env25, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 0.25f), "2.5d N.L light");
    normal = (zcsr_vec3){0.0f, 1.0f, 0.0f};
    env25->light(env25, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 0.0f), "2.5d perpendicular normal is dark");

    /* A kind the env does not support leaves the output at zero instead of a
     * silent formula fallback; the caller must pre-check zcsr_env_allows_light. */
    light.kind = ZCSR_ENV_LIGHT_PARALLEL;
    env25->light(env25, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 0.0f) && approx(out.g, 0.0f) && approx(out.b, 0.0f),
          "2.5d rejects parallel light to zero");
    light.kind = ZCSR_ENV_LIGHT_POINT;
    env3o->light(env3o, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 0.0f) && approx(out.g, 0.0f) && approx(out.b, 0.0f),
          "3d ortho rejects point light to zero");

    light = (zcsr_light_query){ZCSR_ENV_LIGHT_PARALLEL, {0.0f, 0.0f, 0.0f},
                               {0.0f, 1.0f, 0.0f}, rgb(1.0f, 1.0f, 1.0f),
                               1.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    normal = (zcsr_vec3){0.0f, -1.0f, 0.0f};
    env3o->light(env3o, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 1.0f), "3d ortho parallel light");

    light = (zcsr_light_query){ZCSR_ENV_LIGHT_POINT, {2.0f, 0.0f, 0.0f},
                               {0.0f, 0.0f, 0.0f}, rgb(1.0f, 1.0f, 1.0f),
                               1.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    normal = (zcsr_vec3){1.0f, 0.0f, 0.0f};
    env3p->light(env3p, &light, &surface, &normal, &out);
    CHECK(approx(out.r, 1.0f), "3d perspective inverse-square light");

    /* --- shared composition: env internals do not enter the outer formula --- */
    lights[0] = rgb(0.5f, 0.5f, 0.5f);
    visibility[0] = 0.5f;
    out = zcsr_linear_compose(rgb(0.5f, 0.5f, 0.5f),
                              rgb(0.1f, 0.1f, 0.1f),
                              lights, visibility, 1,
                              rgb(0.1f, 0.1f, 0.1f));
    CHECK(approx(out.r, 0.225f), "linear compose");

    if (failures != 0) {
        printf("%d/%d checks failed\n", failures, checks);
        return 1;
    }
    printf("%d checks passed\n", checks);
    return 0;
}
