#ifndef ZCSR_LIGHT2D_H
#define ZCSR_LIGHT2D_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zcsr/gl_render.h"
#include "zcsr/camera_2d.h"
#include "zcsr/camera_2_5d.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_light2d_ctx zcsr_light2d_ctx;

typedef enum zcsr_light_quality {
    ZCSR_LIGHT_QUALITY_LOW = 0,
    ZCSR_LIGHT_QUALITY_MEDIUM = 1,
    ZCSR_LIGHT_QUALITY_HIGH = 2,
    ZCSR_LIGHT_QUALITY_ULTRA = 3
} zcsr_light_quality;

typedef enum zcsr_light_type {
    ZCSR_LIGHT_POINT = 0,     /* radial falloff from a world position */
    ZCSR_LIGHT_PARALLEL = 1,  /* fixed travel direction, no falloff */
    ZCSR_LIGHT_SPOT = 2       /* point light restricted to a cone */
} zcsr_light_type;

/*
 * Lights live in WORLD units: x/y locate the light
 * on the ground plane, radius/decay measure falloff in world units, and
 * `height` is the light's elevation above the plane: up-facing surfaces are
 * lit only through this elevation (a ground-level light leaves them dark),
 * in-plane wall normals catch horizontal rays full-strength.
 * PARALLEL lights instead travel along the normalized (dir_x, dir_y, dir_z)
 * direction (like the reference engine's rotated (0,-1,1).unit): no distance
 * falloff, shadow extrusion follows the direction's in-plane projection, and
 * radius/decay/position are ignored. Parallel lights need HIGH quality; the
 * LOW fallback skips them.
 * RGB are linear-light colors and `a` is the per-light intensity multiplier
 * (color rgb * a drives the pass, like the reference engine's color.w x gain);
 * values may exceed 1.0 for HDR-style inputs, provided they remain finite
 * and non-negative.
 */
typedef struct zcsr_light {
    float x;
    float y;
    float height;
    float radius;
    float decay;
    float dir_x, dir_y, dir_z; /* parallel: normalized travel direction;
                                  spot: normalized cone aim direction */
    float inner_angle;         /* spot: full cone radius (radians) at full power */
    float outer_angle;         /* spot: full cone radius (radians) at zero power */
    zcsr_light_type type;
    float r;
    float g;
    float b;
    float a;
} zcsr_light;

/* ---- Scene environment: ambient + sun (first-class parallel light) ----------
 * The sun is NOT another local point light. It is one scene-wide parallel
 * light owned by the environment, has no position/radius/decay, and is
 * submitted before local lights. dir_* is the normalized direction of travel
 * (sunlight travels DOWN: dir_z < 0). RGB is linear-light color, `intensity`
 * scales it (0 = disabled). cast_shadow enables the parallel shadow mask;
 * shadow_length_scale multiplies the geometric shadow length derived from
 * dir_z (1 = physically consistent, 0.5 = half length).
 *
 * ambient_* is linear ambient radiance. exposure is a positive linear scaling
 * applied before the x/(x+1) tonemap. ambient_occlusion is a global [0,1]
 * multiplier on ambient only (1 = no occlusion); it never darkens direct
 * light. A per-pixel AO mask is not part of this contract yet.
 *
 * QUALITY: HIGH/ULTRA consume the sun. LOW/MEDIUM are the forward path and
 * ignore the sun (explicitly, not silently): the forward shader has no
 * direction term. */
typedef struct zcsr_light2d_sun {
    bool enabled;
    bool cast_shadow;
    float dir_x, dir_y, dir_z;
    float r, g, b;
    float intensity;
    float shadow_length_scale;
} zcsr_light2d_sun;

typedef struct zcsr_light2d_scene_lighting {
    float ambient_r, ambient_g, ambient_b;
    float exposure;
    float ambient_occlusion;
    zcsr_light2d_sun sun;
} zcsr_light2d_scene_lighting;

/* Fill *out with the historical defaults: ambient 0.03, exposure 1, AO off,
 * sun disabled (travel direction (0,0.5,-1) normalized by the validator). */
void zcsr_light2d_scene_lighting_default(zcsr_light2d_scene_lighting* out);

/* Validate every field (finite, non-negative, normalized direction, ranges).
 * Does not mutate. Returns false on any invalid field. */
bool zcsr_light2d_scene_lighting_is_valid(const zcsr_light2d_scene_lighting* env);

/* Convert an enabled sun to the parallel-light record consumed by the
 * pipeline. Returns false for a disabled or invalid sun. The output `a`
 * carries intensity, type is ZCSR_LIGHT_PARALLEL, and x/y/height/radius/decay
 * are zero. */
bool zcsr_light2d_sun_to_light(const zcsr_light2d_sun* sun, zcsr_light* out);

/* Geometric ground-shadow length for a parallel light, in pixels:
 *
 *   height * |dir_xy| / |dir_z| * shadow_length_scale * ppu
 *
 * dir_xy is (dir_x, dir_y); the direction may be non-normalized. Returns 0
 * for a non-positive height/scale/ppu, and 100000 px when |dir_z| is within
 * 1e-6 of zero (the light is horizontal and the band is unbounded). This is
 * pure math shared by the light2d occluder emitter and unit tests; it does
 * not clamp to the scene. */
float zcsr_light2d_parallel_shadow_length_px(float occluder_height,
                                              float dir_x,
                                              float dir_y,
                                              float dir_z,
                                              float shadow_length_scale,
                                              float ppu);

/* ---- Camera (world-unit orthographic, strong-typed) -----------------------
 * The light2d pipeline projects through the caller's strong-typed camera. The
 * setter stores the POINTER (not a copy), so pan/zoom changes apply the next
 * frame without re-setting — the caller's struct is the single source of
 * truth and must stay alive until the next setter or destroy.
 *
 * The camera type must pair with the bound environment input: an ENV_2D input
 * only accepts a zcsr_camera_2d, an ENV_2_5D input only accepts a
 * zcsr_camera_2_5d. A mismatched setter is rejected; a mismatch detected at
 * lighting begin fails closed. Light2D reads only center_x/center_y/px_per_unit
 * from the camera; the viewport is ALWAYS the context's own
 * transactionally-resized width/height, so the camera's view fields never
 * override the render target. Occluders (below) are registered in the same
 * world units. */
bool zcsr_light2d_set_camera_2d(zcsr_light2d_ctx* ctx,
                               const zcsr_camera_2d* camera);
bool zcsr_light2d_set_camera_2_5d(zcsr_light2d_ctx* ctx,
                                 const zcsr_camera_2_5d* camera);

/* Introspection: returns the bound typed camera, or NULL when the matching
 * camera type is not bound. */
const zcsr_camera_2d* zcsr_light2d_get_camera_2d(const zcsr_light2d_ctx* ctx);
const zcsr_camera_2_5d* zcsr_light2d_get_camera_2_5d(const zcsr_light2d_ctx* ctx);

/* Debug/introspection: the G-buffer render target (HIGH quality only), for
 * caller-side channel inspectors drawn after end_lighting — note that
 * end_lighting pops the pipeline's saved GL state, so re-bind the target's
 * textures (zcsr_gl_l2d_bind_target_textures) before sampling. Invalid
 * handle when the context has no G-buffer (LOW quality / create failed). */
#include "gl_render_light2d_ext.h"
zcsr_gl_l2d_target zcsr_light2d_gbuffer_handle(const zcsr_light2d_ctx* ctx);

/*
 * Capacity is caller-owned, never a quality tier. A light2d context stores its
 * light records, occluder records and scratch space in ONE caller buffer; the
 * limits below describe that buffer, not an engine policy. Quality only selects
 * the algorithm path (LOW/MEDIUM forward, HIGH/ULTRA deferred) and the
 * light/shadow buffer resolution; it does not cap how many lights a caller may
 * submit.
 *
 * max_occluder_verts is a storage/ABI bound (occluder vertex counts are
 * uint8_t, so 3..255). It is not a shadow-algorithm cap: any convex polygon
 * the caller can store is valid.
 *
 * Use zcsr_light2d_limits_default() only as an EXAMPLE preset. A game or
 * backend may pass any valid limits to zcsr_light2d_create_ex and remains the
 * owner of its own tier/capacity policy.
 */
typedef struct {
    size_t max_lights;         /* >= 1 */
    size_t max_occluders;      /* 0 = shadows off; > 0 reserves this many polygons */
    size_t max_occluder_verts; /* 3..255 when max_occluders > 0 */
} zcsr_light2d_limits;

/* No numeric capacity ceiling is defined here. `limits_default` returns one
 * example preset per quality; callers that need a specific budget pass their
 * own zcsr_light2d_limits to zcsr_light2d_create_ex. */
void zcsr_light2d_limits_default(zcsr_light_quality preset,
                                 zcsr_light2d_limits* out);

/* Required bytes for the limits, including the context header and alignment
 * slack. Returns 0 for invalid limits. The allocation remains caller-owned. */
size_t zcsr_light2d_buffer_bytes_required_ex(const zcsr_light2d_limits* limits);

/* Convenience preset: derives limits from max_quality through
 * zcsr_light2d_limits_default and calls zcsr_light2d_buffer_bytes_required_ex.
 * It is a preset, not the engine's capacity policy; new code should pass
 * explicit limits. */
size_t zcsr_light2d_buffer_bytes_required(zcsr_light_quality max_quality);

zcsr_light2d_ctx* zcsr_light2d_create(zcsr_gl_renderer* renderer,
                                      zcsr_light_quality initial_quality,
                                      zcsr_light_quality max_quality,
                                      int width,
                                      int height,
                                      void* buffer,
                                      size_t bytes);

/* Explicit-capacity constructor. max_quality is the highest strategy the
 * context may switch to later; limits own the storage. The caller buffer must
 * remain alive and exclusively owned by this context until
 * zcsr_light2d_destroy() returns. */
zcsr_light2d_ctx* zcsr_light2d_create_ex(zcsr_gl_renderer* renderer,
                                         zcsr_light_quality initial_quality,
                                         zcsr_light_quality max_quality,
                                         const zcsr_light2d_limits* limits,
                                         int width,
                                         int height,
                                         void* buffer,
                                         size_t bytes);

void zcsr_light2d_destroy(zcsr_light2d_ctx* ctx);

/*
 * resize is valid only between frames. The renderer's target-resize operation
 * must be transactional: on failure the previous target remains usable.
 */
bool zcsr_light2d_resize(zcsr_light2d_ctx* ctx, int width, int height);

/* Runtime strategy switching is valid only between frames. Requests above the
 * context's max_quality, or HIGH/ULTRA without a G-buffer, return false and
 * leave the active quality unchanged. */
bool zcsr_light2d_set_quality(zcsr_light2d_ctx* ctx,
                              zcsr_light_quality quality);

/* Frame sequence: begin_geometry -> caller draws scene geometry ->
 * begin_lighting -> add_light zero or more times -> end_lighting.
 * LOW leaves the existing geometry target untouched. HIGH binds a four-target
 * G-buffer; caller geometry shaders must write the attachment contract listed
 * in gl_render_light2d_ext.h. */
bool zcsr_light2d_begin_geometry(zcsr_light2d_ctx* ctx);
bool zcsr_light2d_begin_lighting(zcsr_light2d_ctx* ctx);
bool zcsr_light2d_add_light(zcsr_light2d_ctx* ctx, const zcsr_light* light);
bool zcsr_light2d_end_lighting(zcsr_light2d_ctx* ctx);

/* Replace the scene lighting parameters (ambient + sun) for the selected
 * environment. Valid between frames only. Invalid values (non-finite, negative
 * RGB/intensity, non-normalized sun direction, exposure <= 0,
 * ambient_occlusion outside [0,1]) are rejected and leave the previous params
 * intact. HIGH/ULTRA use every field; LOW/MEDIUM ignore the sun.
 * Defaults are zcsr_light2d_scene_lighting_default(). */
bool zcsr_light2d_set_scene_lighting(zcsr_light2d_ctx* ctx,
                                  const zcsr_light2d_scene_lighting* scene_lighting);
void zcsr_light2d_get_scene_lighting(const zcsr_light2d_ctx* ctx,
                                  zcsr_light2d_scene_lighting* out);

/* ---- Environment minimal input (coordinator-selected) ------------------------
 * Light2D never selects an environment itself, never calls an Environment
 * Factory, and never receives a whole closed environment object. The external
 * coordinator picks the closed environment and maps that choice onto this
 * minimal input: the environment kind plus the capability/constraint flags
 * the Light2D lighting pass actually reads. The input carries no projection
 * identity and no S/P/L coefficients; those stay owned by the environment.
 *
 * Real environment rules enforced by zcsr_light2d_env_input_is_valid():
 *   ENV_2D:    point + parallel allowed, spot rejected; ray_shadows and
 *               normals NOT required (2D distance, no N·L).
 *   ENV_2_5D:  point allowed only; parallel/spot rejected; ray_shadows and
 *               normals required (3D distance + N·L).
 *
 * Binding an ENV_2D / ENV_2_5D input requires HIGH/ULTRA (the deferred
 * G-buffer path); the setter then applies the environment's formula options
 * (ENV_2D: ray_shadows=false, normals=false; ENV_2_5D: ray_shadows=true,
 * normals=true). Without a bound input the lighting phase fails closed; there
 * is no built-in fallback GPU formula. Binding is between-frames only. */
typedef enum zcsr_light2d_env_kind {
    ZCSR_LIGHT2D_ENV_2D = 0,
    ZCSR_LIGHT2D_ENV_2_5D = 1
} zcsr_light2d_env_kind;

typedef struct zcsr_light2d_env_input {
    zcsr_light2d_env_kind kind;
    bool allow_point;
    bool allow_parallel;
    bool allow_spot;
    bool require_ray_shadows;
    bool require_normals;
} zcsr_light2d_env_input;

/* Fill *out with the canonical capability/constraint set for `kind`.
 * Returns false for an unknown kind and leaves *out untouched. */
bool zcsr_light2d_env_input_make(zcsr_light2d_env_kind kind,
                                 zcsr_light2d_env_input* out);

/* Validate a hand-built input: known kind and a flag combination consistent
 * with the environment's real rules. Does not mutate. */
bool zcsr_light2d_env_input_is_valid(const zcsr_light2d_env_input* in);

/* True when this input can be bound at the given quality tier: ENV_2D /
 * ENV_2_5D only on HIGH/ULTRA. */
bool zcsr_light2d_env_input_supported(const zcsr_light2d_env_input* in,
                                     zcsr_light_quality quality);

/* Pure CPU light-acceptance check against the input's capability flags.
 * Returns false for NULL arguments or an unknown kind. */
bool zcsr_light2d_env_input_accepts_light(const zcsr_light2d_env_input* in,
                                         const zcsr_light* light);

/* Bind the minimal environment input between frames. Invalid inputs are
 * rejected and leave the previous input intact. The environment must be
 * explicitly bound before the lighting phase; an unbound context fails closed
 * rather than falling back to a built-in formula. */
bool zcsr_light2d_set_env_input(zcsr_light2d_ctx* ctx,
                                const zcsr_light2d_env_input* in);
void zcsr_light2d_get_env_input(const zcsr_light2d_ctx* ctx,
                               zcsr_light2d_env_input* out);

/* Optional explicit clear while the context is between frames. begin_geometry
 * also clears the list automatically. */
bool zcsr_light2d_clear_lights(zcsr_light2d_ctx* ctx);

/* ---- HIGH pipeline runtime options (between-frames only, like set_quality) ----------
 * shadows: render a per-light shadow mask from the registered occluders (default on).
 * normals: apply the 2D N.L term (default on).
 * gain: light gain multiplier, >= 0 (default 1.0).
 * light_scale_pct: light/shadow buffer scale in percent, one of 25/50/100 (default 50).
 * bloom: composite through the bloom variant — 9-tap brightness-gated blur of
 *   the light and emissive buffers before the tonemap (default off).
 * ray_shadows: per-pixel segment-vs-prism occlusion in the light shader
 *   (occluder HEIGHT shortens/lengthens shadows); each registered occluder is
 *   uploaded as its footprint AABB + height, the 2D extrusion mask is bypassed.
 *   Point lights only (default off). */
typedef struct {
    bool shadows;
    bool normals;
    float gain;
    int light_scale_pct;
    bool bloom;
    bool ray_shadows;
} zcsr_light2d_options;

bool zcsr_light2d_set_options(zcsr_light2d_ctx* ctx, const zcsr_light2d_options* options);
void zcsr_light2d_get_options(const zcsr_light2d_ctx* ctx, zcsr_light2d_options* out);

/* ---- Occluders: convex polygons in the same WORLD units as lights --------------------
 * For each shadow-casting light the pipeline extrudes the selected occluder
 * edges away from the light into a mask RT (MAX-blended); the light pass
 * multiplies by (1 - mask). Per-occluder attributes (reference engine's
 * Block/Wall/SelfShadow semantics):
 *   height      top elevation; auto_disable/self_shadow compare it to the
 *               light's height,
 *   factor      shadow density (0..1],
 *   distance    extrusion length in world units; <= 0 = infinite (the
 *               default wedge), finite values give bounded wall-style bands,
 *   reverse     extrude the opposite edges toward the light,
 *   self_shadow fill the polygon itself into the mask instead of extruding
 *               (covered while the light is ABOVE the occluder's height,
 *               or always when auto_disable is false),
 *   auto_disable skip the occluder entirely while the light is at or below
 *               its height (an at/above-light block is lit, casting nothing).
 * Storage capacity comes from zcsr_light2d_limits::max_occluders and
 * max_occluder_verts; overflow and non-finite input are rejected with false.
 * Valid between frames only. */
typedef struct {
    const float* xy;      /* world units, convex order */
    size_t count;         /* 3..limits.max_occluder_verts */
    float height;         /* top elevation, world units */
    float factor;         /* shadow density (0..1] */
    float distance;       /* extrusion length, world units; <= 0 = infinite */
    bool reverse;         /* extrude toward the light */
    bool self_shadow;     /* fill the polygon itself, no extrusion */
    bool auto_disable;    /* no shadow while the light is at/below `height` */
} zcsr_light2d_occluder;
bool zcsr_light2d_add_occluder(zcsr_light2d_ctx* ctx, const zcsr_light2d_occluder* occluder);
void zcsr_light2d_clear_occluders(zcsr_light2d_ctx* ctx);

#ifdef __cplusplus
}
#endif
#endif
