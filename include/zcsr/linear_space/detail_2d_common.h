#ifndef ZCSR_LINEAR_SPACE_DETAIL_2D_COMMON_H
#define ZCSR_LINEAR_SPACE_DETAIL_2D_COMMON_H
/* Shared 2D/2.5D formula algebra.
 *
 * This header is deliberately not an environment. It contains only formulas
 * that are identical in the 2D and 2.5D environments: the planar projection
 * axis, ramp interpolation, tint application, radial falloff and the common
 * view validation. Each environment still owns its descriptor and decides
 * which shared formula it calls; this module never selects an environment.
 */

#include "zcsr/linear_space/env.h"

#ifdef __cplusplus
extern "C" {
#endif

float zcsr_linear_clamp01(float v);

/* Shared view validation for 2D/2.5D. Does not check the config tag. */
bool zcsr_linear_2d_view_valid(int view_w,
                               int view_h,
                               float center_x,
                               float center_y,
                               float px_per_unit);

/* Planar projection axis shared by 2D and 2.5D. The 2D environment passes
 * shear=0; the 2.5D environment passes its height_shear. Only x/y are written;
 * depth/sort_key remain the caller environment's identity. */
void zcsr_linear_project_height_shear(int view_w,
                                      int view_h,
                                      float center_x,
                                      float center_y,
                                      float px_per_unit,
                                      float shear,
                                      const zcsr_vec3* world,
                                      zcsr_screen_point* out_screen);

/* Linear ramp interpolation shared by 2D and 2.5D palettes. */
zcsr_linear_rgb zcsr_linear_ramp_sample(const zcsr_palette_query* query);

/* Tint formula shared by 2D and 2.5D. 2D passes height_mix=0; 2.5D passes
 * clamp01(height_tint * z). */
zcsr_linear_rgb zcsr_linear_palette_height_tint(zcsr_linear_rgb base,
                                                zcsr_linear_rgb tint,
                                                float height_mix);

/* Radial falloff shared by 2D and 2.5D point lights:
 * pow(1 - distance/radius, decay) / (distance + 1).
 * Returns 0 outside [0, radius). */
float zcsr_linear_radial_fade(float distance, float radius, float decay);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LINEAR_SPACE_DETAIL_2D_COMMON_H */
