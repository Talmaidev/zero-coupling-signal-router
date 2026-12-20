#include "zcsr/linear_space/env_2d.h"
#include "zcsr/linear_space/detail_2d_common.h"
#include "zcsr/generated/camera_2d_forward.h"

#include <math.h>

static bool env2d_config_valid(const zcsr_env_config* config) {
    if (config == NULL || config->id != ZCSR_LINEAR_ENV_2D) return false;
    return zcsr_linear_2d_view_valid(config->u.two_d.view_w,
                                     config->u.two_d.view_h,
                                     config->u.two_d.center_x,
                                     config->u.two_d.center_y,
                                     config->u.two_d.px_per_unit);
}

static void env2d_project(const zcsr_linear_env* env,
                          const zcsr_env_config* config,
                          const zcsr_vec3* world,
                          zcsr_screen_point* out_screen) {
    const zcsr_env_2d_config* c;
    zcsr_camera_2d cam;
    float sx, sy;
    (void)env;
    if (out_screen == NULL) return;
    out_screen->x = 0.0f;
    out_screen->y = 0.0f;
    out_screen->depth = 0.0f;
    out_screen->sort_key = 0.0f;
    if (!env2d_config_valid(config) || world == NULL) return;
    c = &config->u.two_d;
    cam.center_x = c->center_x;
    cam.center_y = c->center_y;
    cam.px_per_unit = c->px_per_unit;
    cam.view_w = c->view_w;
    cam.view_h = c->view_h;
    /* 2D similarity forward: the single CPU arithmetic source generated from
     * projection/camera_2d.proj.json. */
    zcsr_generated_camera_2d_forward(&cam, world->x, world->y, &sx, &sy);
    out_screen->x = sx;
    out_screen->y = sy;
    /* The 2D identity has no geometric depth and no 2.5D sort key. */
    out_screen->depth = 0.0f;
    out_screen->sort_key = 0.0f;
}

static float env2d_shadow(const zcsr_linear_env* env,
                          const zcsr_shadow_query* query) {
    float strength = 0.0f;
    int i;
    (void)env;
    if (query == NULL || query->boxes == NULL || query->box_count <= 0) {
        return 1.0f;
    }
    for (i = 0; i < query->box_count; ++i) {
        const zcsr_shadow_box* box = &query->boxes[i];
        if (query->surface_position.x < box->min_x ||
            query->surface_position.x > box->max_x ||
            query->surface_position.y < box->min_y ||
            query->surface_position.y > box->max_y) {
            continue;
        }
        if (box->coverage > strength) strength = box->coverage;
    }
    return 1.0f - zcsr_linear_clamp01(strength);
}

static void env2d_palette(const zcsr_linear_env* env,
                          const zcsr_palette_query* query,
                          zcsr_linear_rgb* out_linear) {
    zcsr_linear_rgb base;
    (void)env;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL) return;
    base = zcsr_linear_ramp_sample(query);
    *out_linear = zcsr_linear_palette_height_tint(base, query->tint, 1.0f);
}

static void env2d_light(const zcsr_linear_env* env,
                        const zcsr_light_query* query,
                        const zcsr_vec3* surface,
                        const zcsr_vec3* normal,
                        zcsr_linear_rgb* out_linear) {
    float r;
    float fade;
    (void)normal;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL || surface == NULL) return;
    /* Fail closed: a light kind this env does not support leaves the output at
     * zero; the caller must pre-check zcsr_env_allows_light. */
    if (!zcsr_env_allows_light(env, query->kind)) return;
    if (query->kind == ZCSR_ENV_LIGHT_PARALLEL) {
        out_linear->r = query->color.r * query->intensity;
        out_linear->g = query->color.g * query->intensity;
        out_linear->b = query->color.b * query->intensity;
        return;
    }
    if (query->kind != ZCSR_ENV_LIGHT_POINT) return;
    r = hypotf(surface->x - query->position.x,
               surface->y - query->position.y);
    fade = zcsr_linear_radial_fade(r, query->radius, query->decay);
    if (fade <= 0.0f) return;
    out_linear->r = query->color.r * query->intensity * fade;
    out_linear->g = query->color.g * query->intensity * fade;
    out_linear->b = query->color.b * query->intensity * fade;
}

static const zcsr_linear_env g_env_2d = {
    "zcsr.linear.env.2d",
    ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_POINT) |
        ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_PARALLEL),
    env2d_config_valid,
    env2d_project,
    env2d_shadow,
    env2d_palette,
    env2d_light
};

const zcsr_linear_env* zcsr_linear_env_2d(void) {
    return &g_env_2d;
}
