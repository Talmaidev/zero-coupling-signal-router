#include "zcsr/linear_space/detail_2d_common.h"

#include <math.h>

float zcsr_linear_clamp01(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

bool zcsr_linear_2d_view_valid(int view_w,
                               int view_h,
                               float center_x,
                               float center_y,
                               float px_per_unit) {
    if (view_w <= 0 || view_h <= 0) return false;
    if (!isfinite(center_x) || !isfinite(center_y) ||
        !isfinite(px_per_unit) || px_per_unit <= 0.0f) {
        return false;
    }
    return true;
}

void zcsr_linear_project_height_shear(int view_w,
                                      int view_h,
                                      float center_x,
                                      float center_y,
                                      float px_per_unit,
                                      float shear,
                                      const zcsr_vec3* world,
                                      zcsr_screen_point* out_screen) {
    if (world == NULL || out_screen == NULL) return;
    out_screen->x = (float)view_w * 0.5f +
                    (world->x - center_x) * px_per_unit;
    out_screen->y = (float)view_h * 0.5f +
                    ((world->y - center_y) - shear * world->z) * px_per_unit;
}

zcsr_linear_rgb zcsr_linear_ramp_sample(const zcsr_palette_query* query) {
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
    t = zcsr_linear_clamp01(query->ramp_t);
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

zcsr_linear_rgb zcsr_linear_palette_height_tint(zcsr_linear_rgb base,
                                                zcsr_linear_rgb tint,
                                                float height_mix) {
    zcsr_linear_rgb out;
    const float mix = zcsr_linear_clamp01(height_mix);
    out.r = base.r * (1.0f + (tint.r - 1.0f) * mix);
    out.g = base.g * (1.0f + (tint.g - 1.0f) * mix);
    out.b = base.b * (1.0f + (tint.b - 1.0f) * mix);
    return out;
}

float zcsr_linear_radial_fade(float distance, float radius, float decay) {
    if (!(radius > 0.0f) || !isfinite(radius)) return 0.0f;
    if (!(distance >= 0.0f) || !isfinite(distance)) return 0.0f;
    if (distance >= radius) return 0.0f;
    if (!(decay >= 0.0f) || !isfinite(decay)) return 0.0f;
    return powf(1.0f - distance / radius, decay) / (distance + 1.0f);
}
