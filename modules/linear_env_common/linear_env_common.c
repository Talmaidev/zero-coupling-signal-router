#include "zcsr/linear_space/env.h"

#include <math.h>
#include <string.h>

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void zcsr_env_config_2d(zcsr_env_config* out,
                        int view_w,
                        int view_h,
                        float center_x,
                        float center_y,
                        float px_per_unit) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->id = ZCSR_LINEAR_ENV_2D;
    out->u.two_d.view_w = view_w;
    out->u.two_d.view_h = view_h;
    out->u.two_d.center_x = center_x;
    out->u.two_d.center_y = center_y;
    out->u.two_d.px_per_unit = px_per_unit;
}

void zcsr_env_config_2_5d(zcsr_env_config* out,
                          int view_w,
                          int view_h,
                          float center_x,
                          float center_y,
                          float px_per_unit,
                          float height_shear) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->id = ZCSR_LINEAR_ENV_2_5D;
    out->u.two_5d.view_w = view_w;
    out->u.two_5d.view_h = view_h;
    out->u.two_5d.center_x = center_x;
    out->u.two_5d.center_y = center_y;
    out->u.two_5d.px_per_unit = px_per_unit;
    out->u.two_5d.height_shear = height_shear;
}

void zcsr_env_config_3d(zcsr_env_config* out,
                        zcsr_linear_env_id id,
                        int screen_w,
                        int screen_h,
                        const zcsr_mat4* view,
                        const zcsr_mat4* projection) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->id = id;
    out->u.three_d.screen_w = screen_w;
    out->u.three_d.screen_h = screen_h;
    if (view != NULL) out->u.three_d.view = *view;
    if (projection != NULL) out->u.three_d.projection = *projection;
}

zcsr_vec4 zcsr_mat4_transform_vec4(const zcsr_mat4* matrix, zcsr_vec4 v) {
    zcsr_vec4 out;
    out.x = 0.0f;
    out.y = 0.0f;
    out.z = 0.0f;
    out.w = 0.0f;
    if (matrix == NULL) return out;
    out.x = matrix->m[0] * v.x + matrix->m[4] * v.y + matrix->m[8] * v.z +
            matrix->m[12] * v.w;
    out.y = matrix->m[1] * v.x + matrix->m[5] * v.y + matrix->m[9] * v.z +
            matrix->m[13] * v.w;
    out.z = matrix->m[2] * v.x + matrix->m[6] * v.y + matrix->m[10] * v.z +
            matrix->m[14] * v.w;
    out.w = matrix->m[3] * v.x + matrix->m[7] * v.y + matrix->m[11] * v.z +
            matrix->m[15] * v.w;
    return out;
}

zcsr_vec3 zcsr_mat4_transform_point(const zcsr_mat4* matrix, zcsr_vec3 p) {
    zcsr_vec4 v;
    zcsr_vec4 out;
    zcsr_vec3 result;
    v.x = p.x;
    v.y = p.y;
    v.z = p.z;
    v.w = 1.0f;
    out = zcsr_mat4_transform_vec4(matrix, v);
    result.x = out.x;
    result.y = out.y;
    result.z = out.z;
    return result;
}


float zcsr_shadow_pcf(const zcsr_shadow_map* map,
                      const zcsr_mat4* light_view_projection,
                      zcsr_vec3 world_point) {
    zcsr_vec4 clip;
    float ndc_x;
    float ndc_y;
    float ndc_z;
    float u;
    float v;
    float surface_depth;
    int radius;
    int taps;
    int occluded;
    int dy;
    int dx;

    if (map == NULL || map->depth == NULL || map->width <= 0 ||
        map->height <= 0 || light_view_projection == NULL) {
        return 1.0f;
    }

    clip = zcsr_mat4_transform_vec4(light_view_projection,
                                    (zcsr_vec4){world_point.x, world_point.y,
                                                world_point.z, 1.0f});
    if (fabsf(clip.w) < 1e-6f) return 1.0f;
    ndc_x = clip.x / clip.w;
    ndc_y = clip.y / clip.w;
    ndc_z = clip.z / clip.w;
    u = (ndc_x + 1.0f) * 0.5f;
    v = (ndc_y + 1.0f) * 0.5f;
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return 1.0f;

    surface_depth = (ndc_z + 1.0f) * 0.5f;
    radius = map->radius;
    if (radius < 0) radius = 0;
    if (radius > 3) radius = 3;

    taps = 0;
    occluded = 0;
    for (dy = -radius; dy <= radius; ++dy) {
        for (dx = -radius; dx <= radius; ++dx) {
            int sx = (int)(u * (float)(map->width - 1)) + dx;
            int sy = (int)(v * (float)(map->height - 1)) + dy;
            float sample;
            if (sx < 0 || sx >= map->width || sy < 0 || sy >= map->height) {
                continue;
            }
            sample = map->depth[sy * map->width + sx];
            ++taps;
            if (sample < surface_depth - map->bias) ++occluded;
        }
    }
    if (taps == 0) return 1.0f;
    return 1.0f - (float)occluded / (float)taps;
}

zcsr_linear_rgb zcsr_linear_compose(zcsr_linear_rgb albedo,
                                    zcsr_linear_rgb self_luminescence,
                                    const zcsr_linear_rgb* lights,
                                    const float* visibility,
                                    int count,
                                    zcsr_linear_rgb ambient) {
    zcsr_linear_rgb out;
    int i;
    out.r = self_luminescence.r + ambient.r;
    out.g = self_luminescence.g + ambient.g;
    out.b = self_luminescence.b + ambient.b;
    if (count > 0 && lights != NULL && visibility != NULL) {
        for (i = 0; i < count; ++i) {
            float v = clampf(visibility[i], 0.0f, 1.0f);
            out.r += lights[i].r * v;
            out.g += lights[i].g * v;
            out.b += lights[i].b * v;
        }
    }
    out.r *= albedo.r;
    out.g *= albedo.g;
    out.b *= albedo.b;
    return out;
}
