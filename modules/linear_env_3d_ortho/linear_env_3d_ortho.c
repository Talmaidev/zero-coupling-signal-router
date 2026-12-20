#include "zcsr/linear_space/env_3d_ortho.h"

#include <math.h>

static bool mat4_finite(const zcsr_mat4* m) {
    int i;
    if (m == NULL) return false;
    for (i = 0; i < 16; ++i) {
        if (!isfinite(m->m[i])) return false;
    }
    return true;
}

static bool env3o_config_valid(const zcsr_env_config* config) {
    if (config == NULL || config->id != ZCSR_LINEAR_ENV_3D_ORTHO) return false;
    if (config->u.three_d.screen_w <= 0 || config->u.three_d.screen_h <= 0) {
        return false;
    }
    return mat4_finite(&config->u.three_d.view) &&
           mat4_finite(&config->u.three_d.projection);
}

static void env3o_project(const zcsr_linear_env* env,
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
    if (!env3o_config_valid(config) || world == NULL) return;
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

static float env3o_shadow(const zcsr_linear_env* env,
                          const zcsr_shadow_query* query) {
    (void)env;
    if (query == NULL || query->map == NULL) return 1.0f;
    return zcsr_shadow_pcf(query->map, &query->light_view_projection,
                           query->surface_position);
}

static void env3o_palette(const zcsr_linear_env* env,
                          const zcsr_palette_query* query,
                          zcsr_linear_rgb* out_linear) {
    (void)env;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL) return;
    out_linear->r = query->albedo.r * query->tint.r;
    out_linear->g = query->albedo.g * query->tint.g;
    out_linear->b = query->albedo.b * query->tint.b;
}

static void env3o_light(const zcsr_linear_env* env,
                        const zcsr_light_query* query,
                        const zcsr_vec3* surface,
                        const zcsr_vec3* normal,
                        zcsr_linear_rgb* out_linear) {
    float dir_len;
    float normal_len;
    float ndotl;
    float dx;
    float dy;
    float dz;
    (void)surface;
    if (out_linear == NULL) return;
    out_linear->r = 0.0f;
    out_linear->g = 0.0f;
    out_linear->b = 0.0f;
    if (query == NULL || normal == NULL) return;
    /* Fail closed: ortho supports parallel lights only; a disallowed kind
     * leaves the output at zero after a pre-check via zcsr_env_allows_light. */
    if (!zcsr_env_allows_light(env, query->kind)) return;
    dir_len = sqrtf(query->direction.x * query->direction.x +
                    query->direction.y * query->direction.y +
                    query->direction.z * query->direction.z);
    normal_len = sqrtf(normal->x * normal->x + normal->y * normal->y +
                       normal->z * normal->z);
    if (dir_len <= 1e-6f || normal_len <= 1e-6f) return;
    dx = -query->direction.x / dir_len;
    dy = -query->direction.y / dir_len;
    dz = -query->direction.z / dir_len;
    ndotl = (normal->x * dx + normal->y * dy + normal->z * dz) / normal_len;
    if (ndotl < 0.0f) ndotl = 0.0f;
    out_linear->r = query->color.r * query->intensity * ndotl;
    out_linear->g = query->color.g * query->intensity * ndotl;
    out_linear->b = query->color.b * query->intensity * ndotl;
}

static const zcsr_linear_env g_env_3d_ortho = {
    "zcsr.linear.env.3d_ortho",
    ZCSR_ENV_LIGHT_KIND_BIT(ZCSR_ENV_LIGHT_PARALLEL),
    env3o_config_valid,
    env3o_project,
    env3o_shadow,
    env3o_palette,
    env3o_light
};

const zcsr_linear_env* zcsr_linear_env_3d_ortho(void) {
    return &g_env_3d_ortho;
}
