#include "zcsr/linear_space/env_2_5d.h"
#include "zcsr/linear_space/detail_2d_common.h"
#include "zcsr/generated/camera_2_5d_forward.h"

#include <math.h>

static bool env25_config_valid(const zcsr_env_config* config) {
    if (config == NULL || config->id != ZCSR_LINEAR_ENV_2_5D) return false;
    if (!zcsr_linear_2d_view_valid(config->u.two_5d.view_w,
                                   config->u.two_5d.view_h,
                                   config->u.two_5d.center_x,
                                   config->u.two_5d.center_y,
                                   config->u.two_5d.px_per_unit)) {
        return false;
    }
    return isfinite(config->u.two_5d.height_shear);
}

static bool segment_blocked(float lx, float ly, float lz,
                            float px, float py, float pz,
                            float min_x, float min_y, float max_x,
                            float max_y, float height, float epsilon) {
    const float dx = px - lx;
    const float dy = py - ly;
    const float dz = pz - lz;
    float t0 = epsilon;
    float t1 = 1.0f - epsilon;
    float a;
    float b;
    float swap;
    if (epsilon <= 0.0f || epsilon >= 0.5f) {
        t0 = 1e-4f;
        t1 = 1.0f - 1e-4f;
    }
    if (fabsf(dx) < 1e-6f) {
        if (lx < min_x || lx > max_x) return false;
    } else {
        a = (min_x - lx) / dx;
        b = (max_x - lx) / dx;
        if (a > b) { swap = a; a = b; b = swap; }
        if (a > t0) t0 = a;
        if (b < t1) t1 = b;
    }
    if (fabsf(dy) < 1e-6f) {
        if (ly < min_y || ly > max_y) return false;
    } else {
        a = (min_y - ly) / dy;
        b = (max_y - ly) / dy;
        if (a > b) { swap = a; a = b; b = swap; }
        if (a > t0) t0 = a;
        if (b < t1) t1 = b;
    }
    if (fabsf(dz) < 1e-6f) {
        if (lz < 0.0f || lz > height) return false;
    } else {
        a = (0.0f - lz) / dz;
        b = (height - lz) / dz;
        if (a > b) { swap = a; a = b; b = swap; }
        if (a > t0) t0 = a;
        if (b < t1) t1 = b;
    }
    return t0 < t1;
}

static void env25_project(const zcsr_linear_env* env,
                          const zcsr_env_config* config,
                          const zcsr_vec3* world,
                          zcsr_screen_point* out_screen) {
    const zcsr_env_2_5d_config* c;
    zcsr_camera_2_5d cam;
    float sx, sy;
    (void)env;
    if (out_screen == NULL) return;
    out_screen->x = 0.0f;
    out_screen->y = 0.0f;
    out_screen->depth = 0.0f;
    out_screen->sort_key = 0.0f;
    if (!env25_config_valid(config) || world == NULL) return;
    c = &config->u.two_5d;
    cam.center_x = c->center_x;
    cam.center_y = c->center_y;
    cam.px_per_unit = c->px_per_unit;
    cam.height_shear = c->height_shear;
    cam.view_w = c->view_w;
    cam.view_h = c->view_h;
    /* Height-shear forward: the single CPU arithmetic source generated from
     * projection/camera_2_5d.proj.json. */
    zcsr_generated_camera_2_5d_forward(&cam, world->x, world->y, world->z,
                                       &sx, &sy);
    out_screen->x = sx;
    out_screen->y = sy;
    out_screen->depth = world->z;
    /* Painter q-key: the camera's own single implementation, not an env copy. */
    out_screen->sort_key = zcsr_camera_2_5d_sort_key(&cam, world->x, world->y,
                                                     world->z);
}

static float env25_shadow(const zcsr_linear_env* env,
                          const zcsr_shadow_query* query) {
    float strength = 0.0f;
    float epsilon;
    int i;
    (void)env;
    if (query == NULL || query->boxes == NULL || query->box_count <= 0) {
        return 1.0f;
    }
    epsilon = (query->epsilon > 0.0f && query->epsilon < 0.5f)
                  ? query->epsilon
                  : 1e-4f;
    for (i = 0; i < query->box_count; ++i) {
        const zcsr_shadow_box* box = &query->boxes[i];
        if (!(box->height > 0.0f)) continue;
        if (segment_blocked(query->light_position.x,
                             query->light_position.y,
                             query->light_position.z,
                             query->surface_position.x,
                             query->surface_position.y,
                             query->surface_position.z,
                             box->min_x, box->min_y, box->max_x, box->max_y,
                             box->height, epsilon)) {
            if (box->coverage > strength) strength = box->coverage;
        }
    }
    return 1.0f - zcsr_linear_clamp01(strength);
}

static void env25_palette(const zcsr_linear_env* env,
                          const zcsr_palette_query* query,
                          zcsr_linear_rgb* out_linear) {
    zcsr_linear_rgb base;
    float height_mix;
    (void)env;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL) return;
    base = zcsr_linear_ramp_sample(query);
    height_mix = zcsr_linear_clamp01(query->height_tint * query->z);
    *out_linear = zcsr_linear_palette_height_tint(base, query->tint,
                                                  height_mix);
}

static void env25_light(const zcsr_linear_env* env,
                        const zcsr_light_query* query,
                        const zcsr_vec3* surface,
                        const zcsr_vec3* normal,
                        zcsr_linear_rgb* out_linear) {
    float dx;
    float dy;
    float dz;
    float r;
    float ndotl;
    float fade;
    float len;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL || surface == NULL || normal == NULL) return;
    /* Fail closed: only point lights are supported here; a disallowed kind
     * leaves the output at zero after a pre-check via zcsr_env_allows_light. */
    if (!zcsr_env_allows_light(env, query->kind)) return;
    if (!(query->radius > 0.0f) || !isfinite(query->radius)) return;
    dx = query->position.x - surface->x;
    dy = query->position.y - surface->y;
    dz = query->position.z - surface->z;
    r = sqrtf(dx * dx + dy * dy + dz * dz);
    if (r <= 1e-6f) return;
    len = sqrtf(normal->x * normal->x + normal->y * normal->y +
                normal->z * normal->z);
    if (len <= 1e-6f) return;
    ndotl = (normal->x * dx + normal->y * dy + normal->z * dz) /
            (len * r);
    if (ndotl < 0.0f) ndotl = 0.0f;
    fade = zcsr_linear_radial_fade(r, query->radius, query->decay);
    if (fade <= 0.0f) return;
    out_linear->r = query->color.r * query->intensity * fade * ndotl;
    out_linear->g = query->color.g * query->intensity * fade * ndotl;
    out_linear->b = query->color.b * query->intensity * fade * ndotl;
}

static const zcsr_linear_env g_env_2_5d = {
    "zcsr.linear.env.2_5d",
    ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_POINT),
    env25_config_valid,
    env25_project,
    env25_shadow,
    env25_palette,
    env25_light
};

const zcsr_linear_env* zcsr_linear_env_2_5d(void) {
    return &g_env_2_5d;
}
