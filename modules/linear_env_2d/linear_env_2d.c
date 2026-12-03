#include "zcsr/linear_space/env_2d.h"

#include <math.h>

static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static bool env2d_config_valid(const zcsr_env_config* config) {
    if (config == NULL || config->id != ZCSR_LINEAR_ENV_2D) return false;
    if (config->u.two_d.view_w <= 0 || config->u.two_d.view_h <= 0) return false;
    if (!isfinite(config->u.two_d.center_x) ||
        !isfinite(config->u.two_d.center_y) ||
        !isfinite(config->u.two_d.px_per_unit) ||
        config->u.two_d.px_per_unit <= 0.0f) {
        return false;
    }
    return true;
}

static void env2d_project(const zcsr_linear_env* env,
                          const zcsr_env_config* config,
                          const zcsr_vec3* world,
                          zcsr_screen_point* out_screen) {
    const zcsr_env_2d_config* c;
    (void)env;
    if (out_screen == NULL) return;
    out_screen->x = 0.0f;
    out_screen->y = 0.0f;
    out_screen->depth = 0.0f;
    out_screen->sort_key = 0.0f;
    if (!env2d_config_valid(config) || world == NULL) return;
    c = &config->u.two_d;
    out_screen->x = (float)c->view_w * 0.5f +
                    (world->x - c->center_x) * c->px_per_unit;
    out_screen->y = (float)c->view_h * 0.5f +
                    (world->y - c->center_y) * c->px_per_unit;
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
    return 1.0f - clamp01(strength);
}

static zcsr_linear_rgb env2d_ramp_sample(const zcsr_palette_query* query) {
    zcsr_linear_rgb out;
    float t;
    float scaled;
    int lo;
    int hi;
    float frac;
    out.r = query->albedo.r;
    out.g = query->albedo.g;
    out.b = query->albedo.b;
    if (query->ramp == NULL || query->ramp_count <= 0) return out;
    if (query->ramp_count == 1) return query->ramp[0];
    t = clamp01(query->ramp_t);
    scaled = t * (float)(query->ramp_count - 1);
    lo = (int)floorf(scaled);
    hi = lo + 1;
    if (lo < 0) lo = 0;
    if (hi >= query->ramp_count) hi = query->ramp_count - 1;
    frac = scaled - (float)lo;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    out.r = query->ramp[lo].r + (query->ramp[hi].r - query->ramp[lo].r) * frac;
    out.g = query->ramp[lo].g + (query->ramp[hi].g - query->ramp[lo].g) * frac;
    out.b = query->ramp[lo].b + (query->ramp[hi].b - query->ramp[lo].b) * frac;
    return out;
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
    base = env2d_ramp_sample(query);
    out_linear->r = base.r * query->tint.r;
    out_linear->g = base.g * query->tint.g;
    out_linear->b = base.b * query->tint.b;
}

static void env2d_light(const zcsr_linear_env* env,
                        const zcsr_light_query* query,
                        const zcsr_vec3* surface,
                        const zcsr_vec3* normal,
                        zcsr_linear_rgb* out_linear) {
    float r;
    float radius;
    float fade;
    (void)env;
    (void)normal;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL || surface == NULL) return;
    if (query->kind == ZCSR_ENV_LIGHT_PARALLEL) {
        out_linear->r = query->color.r * query->intensity;
        out_linear->g = query->color.g * query->intensity;
        out_linear->b = query->color.b * query->intensity;
        return;
    }
    if (query->kind != ZCSR_ENV_LIGHT_POINT) return;
    radius = query->radius;
    if (!(radius > 0.0f) || !isfinite(radius)) return;
    r = hypotf(surface->x - query->position.x,
               surface->y - query->position.y);
    if (r >= radius) return;
    fade = powf(1.0f - r / radius, query->decay) / (r + 1.0f);
    out_linear->r = query->color.r * query->intensity * fade;
    out_linear->g = query->color.g * query->intensity * fade;
    out_linear->b = query->color.b * query->intensity * fade;
}

static const zcsr_linear_env g_env_2d = {
    "zcsr.linear.env.2d",
    env2d_config_valid,
    env2d_project,
    env2d_shadow,
    env2d_palette,
    env2d_light
};

const zcsr_linear_env* zcsr_linear_env_2d(void) {
    return &g_env_2d;
}
