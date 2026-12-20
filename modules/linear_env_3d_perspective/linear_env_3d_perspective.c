#include "zcsr/linear_space/env_3d_perspective.h"

#include <math.h>

static float clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

static bool mat4_finite(const zcsr_mat4* m) {
    int i;
    if (m == NULL) return false;
    for (i = 0; i < 16; ++i) {
        if (!isfinite(m->m[i])) return false;
    }
    return true;
}

static bool env3p_config_valid(const zcsr_env_config* config) {
    if (config == NULL || config->id != ZCSR_LINEAR_ENV_3D_PERSPECTIVE) return false;
    if (config->u.three_d.screen_w <= 0 || config->u.three_d.screen_h <= 0) {
        return false;
    }
    return mat4_finite(&config->u.three_d.view) &&
           mat4_finite(&config->u.three_d.projection);
}

static void env3p_project(const zcsr_linear_env* env,
                          const zcsr_env_config* config,
                          const zcsr_vec3* world,
                          zcsr_screen_point* out_screen) {
    zcsr_vec4 clip;
    const zcsr_env_3d_config* c;
    (void)env;
    if (out_screen == NULL) return;
    out_screen->x = 0.0f;
    out_screen->y = 0.0f;
    out_screen->depth = 0.0f;
    out_screen->sort_key = 0.0f;
    if (!env3p_config_valid(config) || world == NULL) return;
    c = &config->u.three_d;
    clip = zcsr_mat4_transform_vec4(&c->view,
                                    (zcsr_vec4){world->x, world->y,
                                                world->z, 1.0f});
    clip = zcsr_mat4_transform_vec4(&c->projection, clip);
    if (fabsf(clip.w) < 1e-6f) return;
    out_screen->x = (float)c->screen_w * 0.5f *
                    (1.0f + clip.x / clip.w);
    out_screen->y = (float)c->screen_h * 0.5f *
                    (1.0f - clip.y / clip.w);
    out_screen->depth = clip.z / clip.w;
    out_screen->sort_key = out_screen->depth;
}

static float env3p_shadow(const zcsr_linear_env* env,
                          const zcsr_shadow_query* query) {
    (void)env;
    if (query == NULL || query->map == NULL) return 1.0f;
    return zcsr_shadow_pcf(query->map, &query->light_view_projection,
                           query->surface_position);
}

static void env3p_palette(const zcsr_linear_env* env,
                          const zcsr_palette_query* query,
                          zcsr_linear_rgb* out_linear) {
    float grade;
    (void)env;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL) return;
    grade = clamp01(query->grade_amount);
    out_linear->r = query->albedo.r * query->tint.r * (1.0f - grade) +
                    query->grade_color.r * grade;
    out_linear->g = query->albedo.g * query->tint.g * (1.0f - grade) +
                    query->grade_color.g * grade;
    out_linear->b = query->albedo.b * query->tint.b * (1.0f - grade) +
                    query->grade_color.b * grade;
}

static float spot_window(float cos_angle, float inner_cos, float outer_cos) {
    float t;
    if (cos_angle >= inner_cos) return 1.0f;
    if (cos_angle <= outer_cos) return 0.0f;
    if (!(inner_cos > outer_cos)) return 0.0f;
    t = (cos_angle - outer_cos) / (inner_cos - outer_cos);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static void env3p_light(const zcsr_linear_env* env,
                        const zcsr_light_query* query,
                        const zcsr_vec3* surface,
                        const zcsr_vec3* normal,
                        zcsr_linear_rgb* out_linear) {
    float dx;
    float dy;
    float dz;
    float r2;
    float r;
    float normal_len;
    float ndotl;
    float attenuation;
    float spot;
    float cos_angle;
    float dir_len;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL || surface == NULL || normal == NULL) return;
    /* Fail closed: perspective supports point and spot lights; a disallowed
     * kind leaves the output at zero after a pre-check via zcsr_env_allows_light. */
    if (!zcsr_env_allows_light(env, query->kind)) return;
    dx = query->position.x - surface->x;
    dy = query->position.y - surface->y;
    dz = query->position.z - surface->z;
    r2 = dx * dx + dy * dy + dz * dz;
    if (r2 <= 1e-8f) return;
    r = sqrtf(r2);
    normal_len = sqrtf(normal->x * normal->x + normal->y * normal->y +
                       normal->z * normal->z);
    if (normal_len <= 1e-6f) return;
    ndotl = (normal->x * dx + normal->y * dy + normal->z * dz) /
            (normal_len * r);
    if (ndotl < 0.0f) ndotl = 0.0f;
    attenuation = 1.0f / r2;
    spot = 1.0f;
    if (query->kind == ZCSR_ENV_LIGHT_SPOT) {
        dir_len = sqrtf(query->direction.x * query->direction.x +
                        query->direction.y * query->direction.y +
                        query->direction.z * query->direction.z);
        if (dir_len <= 1e-6f) return;
        cos_angle = (-dx * query->direction.x -
                     dy * query->direction.y -
                     dz * query->direction.z) / (r * dir_len);
        if (cos_angle > 1.0f) cos_angle = 1.0f;
        if (cos_angle < -1.0f) cos_angle = -1.0f;
        spot = spot_window(cos_angle, query->inner_cos, query->outer_cos);
    }
    out_linear->r = query->color.r * query->intensity * ndotl *
                    attenuation * spot;
    out_linear->g = query->color.g * query->intensity * ndotl *
                    attenuation * spot;
    out_linear->b = query->color.b * query->intensity * ndotl *
                    attenuation * spot;
}

static const zcsr_linear_env g_env_3d_perspective = {
    "zcsr.linear.env.3d_perspective",
    ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_POINT) |
        ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_SPOT),
    env3p_config_valid,
    env3p_project,
    env3p_shadow,
    env3p_palette,
    env3p_light
};

const zcsr_linear_env* zcsr_linear_env_3d_perspective(void) {
    return &g_env_3d_perspective;
}
