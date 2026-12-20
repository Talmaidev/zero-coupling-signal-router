#ifndef ZCSR_LINEAR_SPACE_RUNTIME_BINDING_H
#define ZCSR_LINEAR_SPACE_RUNTIME_BINDING_H
/* zcsr/linear_space/runtime_binding.h — backend-neutral 3D runtime binding.
 *
 * This is the single carrier-neutral runtime binding point for the two 3D
 * closed environments (3D_ORTHO / 3D_PERSPECTIVE). A carrier (today the GL 3D
 * renderer) consumes the binding; it never re-derives a view/projection from
 * eye/target/up and never keeps a second copy of the S/P/L contract.
 *
 * Matrix assembly: the strong-typed 3D cameras expose their View parameters
 * (orthonormal right/up/forward basis, eye, scale/q/half_h) through their own
 * view_make entry points; the binding layer is the only place that assembles
 * the standard OpenGL view/projection matrices (column-major zcsr_mat4). The
 * GL 3D carrier only consumes these matrices and does not recompute them.
 * Matrices follow the OpenGL convention: Y-up NDC, clip depth [-1,1], depth
 * range [0,1] (Normal-Z, GL_LESS, ClearDepth=1); the carrier's depth baseline
 * re-applies the same state at each 3D/shadow pass entry.
 *
 * The binding carries:
 *   - closed environment identity: env_id and the Coordinator-selected env
 *     descriptor;
 *   - the assembled view / projection matrices, camera position and viewport;
 *   - the neutral S (shadow), P (palette) and L (light) parameters.
 *
 * S/P/L neutral defaults: after construction the shadow is disabled with
 * bias 0 and map_size 0, the palette has exposure 1 and clear_alpha 1 (all
 * other palette fields zero), and light_count is 0. The caller fills the
 * environment-appropriate S/P/L before the carrier begins a pass; the
 * header-inline zcsr_linear_binding_3d_is_valid then checks the filled-in
 * binding. The builder does not copy any S/P/L from the closed environment's
 * CPU contract: that CPU oracle is test-only truth and is never consumed by
 * the carrier or by the binding builders.
 *
 * The builder resolves the environment through the Coordinator
 * (zcsr_linear_space_select) and validates the tagged 3D config against the
 * environment's own config_valid; it does not bypass the environment contract.
 *
 * Pure C, zero-heap, no GL / Vulkan / D3D12 / Metal dependency; includable
 * from C++17.
 */

#include <math.h>
#include <stdbool.h>

#include "zcsr/linear_space/env.h"
#include "zcsr/camera_3d_ortho.h"
#include "zcsr/camera_3d_persp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum explicit lights, matching the GL 3D carrier uniform arrays. */
#define ZCSR_LINEAR_BINDING_MAX_LIGHTS 8

/* Shadow (S) parameters. `light_view_projection` transforms world points into
 * the shadow map's NDC; `light_direction` is the normalized travel direction
 * (light toward the scene). */
typedef struct zcsr_linear_binding_shadow {
    bool enabled;
    float bias;            /* finite, 0..1; 0 is legal; no default fallback */
    int map_size;          /* 0 means the carrier default */
    zcsr_mat4 light_view_projection;
    zcsr_vec3 light_direction;
} zcsr_linear_binding_shadow;

/* Palette (P) parameters. `clear_color` is linear RGB with `clear_alpha`;
 * grade is the distance grade used by the perspective environment. */
typedef struct zcsr_linear_binding_palette {
    zcsr_linear_rgb ambient;
    float exposure;        /* positive linear scaling; must be > 0 */
    float grade_amount;    /* 0 = off, 1 = replace albedo with grade_color; [0,1] */
    zcsr_linear_rgb grade_color;
    zcsr_linear_rgb clear_color;
    float clear_alpha;
} zcsr_linear_binding_palette;

/* One explicit light (L). Reuses the closed-environment light kind:
 * POINT / PARALLEL / SPOT. `direction` is the light travel direction. */
typedef struct zcsr_linear_binding_light {
    zcsr_env_light_kind kind;
    zcsr_vec3 position;
    zcsr_vec3 direction;
    zcsr_linear_rgb color;
    float intensity;
    float radius;
    float decay;
    float inner_cos;
    float outer_cos;
} zcsr_linear_binding_light;

/* The complete neutral 3D binding consumed by a carrier. */
typedef struct zcsr_linear_space_3d_binding {
    /* Closed environment identity. */
    zcsr_linear_env_id env_id;
    const zcsr_linear_env* env;

    /* Assembled camera frame (column-major, OpenGL convention; see file note). */
    zcsr_mat4 view;
    zcsr_mat4 projection;
    zcsr_vec3 camera_position;
    int viewport_w;
    int viewport_h;

    /* Neutral S / P / L parameters; filled by the caller before begin and
     * checked by zcsr_linear_binding_3d_is_valid. */
    zcsr_linear_binding_shadow shadow;
    zcsr_linear_binding_palette palette;
    int light_count;
    zcsr_linear_binding_light lights[ZCSR_LINEAR_BINDING_MAX_LIGHTS];
} zcsr_linear_space_3d_binding;

/* Validate one light entry: kind in range, vectors finite, intensity
 * non-negative and finite, cone cosines in [-1, 1].
 *
 * The 3D carrier shader applies a fixed 1/d² attenuation and does NOT consume
 * `radius` / `decay`; the fields are retained for ABI/JSON round-trip only.
 * A non-zero radius or decay is therefore rejected here instead of being
 * silently ignored. (The 2D / 2.5D oracle and the Light2D GPU pass do consume
 * their own radius/decay through the env light query, not through this validator.)
 * Kept header-inline so a carrier can validate the neutral binding without
 * linking environment or camera modules. */
static inline bool zcsr_linear_binding_light_is_valid(
    const zcsr_linear_binding_light* light)
{
    if (light == NULL) return false;
    if (light->kind != ZCSR_ENV_LIGHT_POINT &&
        light->kind != ZCSR_ENV_LIGHT_PARALLEL &&
        light->kind != ZCSR_ENV_LIGHT_SPOT) {
        return false;
    }
    if (!isfinite(light->position.x) || !isfinite(light->position.y) ||
        !isfinite(light->position.z) || !isfinite(light->direction.x) ||
        !isfinite(light->direction.y) || !isfinite(light->direction.z)) {
        return false;
    }
    if (!isfinite(light->color.r) || !isfinite(light->color.g) ||
        !isfinite(light->color.b) || !isfinite(light->intensity) ||
        !isfinite(light->radius) || !isfinite(light->decay)) {
        return false;
    }
    if (light->intensity < 0.0f || light->radius < 0.0f ||
        light->decay < 0.0f) {
        return false;
    }
    /* 3D carrier fixed attenuation: radius/decay are accepted as zero only. */
    if (light->radius != 0.0f || light->decay != 0.0f) {
        return false;
    }
    if (light->inner_cos < -1.0f || light->inner_cos > 1.0f ||
        light->outer_cos < -1.0f || light->outer_cos > 1.0f) {
        return false;
    }
    return true;
}

/* Fill a PARALLEL light with normalized travel direction, linear color and
 * non-negative intensity. Invalid inputs are neutralized to zero. */
void zcsr_linear_binding_light_default_parallel(
    zcsr_linear_binding_light* out,
    zcsr_vec3 direction,
    zcsr_linear_rgb color,
    float intensity);

/* Validate the whole binding for carrier consumption: env_id is a 3D closed
 * environment, the camera and shadow matrices/directions are finite, bias is in
 * [0,1], shadow map_size is 0 (carrier default) or in [1, 4096], the light count
 * is within the cap and every light kind is declared supported by the bound
 * environment's own policy bitmask (3D_ORTHO: PARALLEL only; 3D_PERSPECTIVE:
 * POINT / SPOT). Header-inline so the carrier never links environment factories. */
static inline bool zcsr_linear_binding_3d_is_valid(
    const zcsr_linear_space_3d_binding* binding)
{
    int i;
    if (binding == NULL) return false;
    if (binding->env_id != ZCSR_LINEAR_ENV_3D_ORTHO &&
        binding->env_id != ZCSR_LINEAR_ENV_3D_PERSPECTIVE) {
        return false;
    }
    if (binding->env == NULL) return false;
    if (binding->shadow.map_size < 0 || binding->shadow.map_size > 4096) {
        return false;
    }
    {
        const zcsr_linear_binding_palette* pal = &binding->palette;
        if (!isfinite(pal->exposure) || pal->exposure <= 0.0f) return false;
        if (!isfinite(pal->grade_amount) || pal->grade_amount < 0.0f ||
            pal->grade_amount > 1.0f) return false;
        if (!isfinite(pal->grade_color.r) || !isfinite(pal->grade_color.g) ||
            !isfinite(pal->grade_color.b)) return false;
        if (!isfinite(pal->clear_color.r) || !isfinite(pal->clear_color.g) ||
            !isfinite(pal->clear_color.b)) return false;
        if (!isfinite(pal->clear_alpha) || pal->clear_alpha < 0.0f ||
            pal->clear_alpha > 1.0f) return false;
    }
    for (i = 0; i < 16; ++i) {
        if (!isfinite(binding->view.m[i]) ||
            !isfinite(binding->projection.m[i]) ||
            !isfinite(binding->shadow.light_view_projection.m[i])) {
            return false;
        }
    }
    if (!isfinite(binding->camera_position.x) ||
        !isfinite(binding->camera_position.y) ||
        !isfinite(binding->camera_position.z)) {
        return false;
    }
    if (!isfinite(binding->shadow.light_direction.x) ||
        !isfinite(binding->shadow.light_direction.y) ||
        !isfinite(binding->shadow.light_direction.z)) {
        return false;
    }
    if (binding->viewport_w <= 0 || binding->viewport_h <= 0) return false;
    if (!isfinite(binding->shadow.bias) ||
        binding->shadow.bias < 0.0f || binding->shadow.bias > 1.0f) {
        return false;
    }
    if (binding->light_count < 0 ||
        binding->light_count > ZCSR_LINEAR_BINDING_MAX_LIGHTS) {
        return false;
    }
    for (i = 0; i < binding->light_count; ++i) {
        const zcsr_linear_binding_light* light = &binding->lights[i];
        if (!zcsr_linear_binding_light_is_valid(light)) return false;
        /* Closed-environment light policy travels with the bound env descriptor;
         * the binding layer does not switch on env_id to rebuild it. */
        if (!zcsr_env_allows_light(binding->env, light->kind)) return false;
    }
    return true;
}

/* Build a 3D_ORTHO binding from the strong-typed orthographic camera. The
 * near/far clip range is supplied explicitly and validated (finite, near > 0,
 * far > near). The builder resolves the 3D_ORTHO environment through the
 * Coordinator and validates the tagged config against env->config_valid.
 * S/P/L are left at the neutral defaults documented in the file note; the
 * caller fills environment-appropriate S/P/L before begin. Returns false and
 * leaves *out untouched on any failure. */
bool zcsr_linear_space_bind_3d_ortho(
    const zcsr_camera_3d_ortho* camera,
    float near_z,
    float far_z,
    zcsr_linear_space_3d_binding* out);

/* Build a 3D_PERSPECTIVE binding from the strong-typed perspective camera. The
 * camera's own near_z/far_z, fov and viewport are validated by view_make.
 * S/P/L are left at the neutral defaults documented in the file note; the
 * caller fills environment-appropriate S/P/L before begin. Returns false and
 * leaves *out untouched on any failure. */
bool zcsr_linear_space_bind_3d_persp(
    const zcsr_camera_3d_persp* camera,
    zcsr_linear_space_3d_binding* out);

/* Shadow-pass helper: build the orthographic light camera matrix from the
 * supplied ortho camera and near/far range, and write its light
 * view-projection into inout->shadow. The light view/projection are resolved
 * through the Coordinator and validated against the 3D_ORTHO env config, the
 * same as the main ortho binding. The main camera view/projection of inout
 * are left untouched. Returns false and leaves inout (and every shadow field)
 * untouched on failure. */
bool zcsr_linear_space_bind_light_ortho(
    const zcsr_camera_3d_ortho* light_camera,
    float near_z,
    float far_z,
    zcsr_linear_space_3d_binding* inout);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LINEAR_SPACE_RUNTIME_BINDING_H */
