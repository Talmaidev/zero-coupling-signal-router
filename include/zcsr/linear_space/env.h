#ifndef ZCSR_LINEAR_SPACE_ENV_H
#define ZCSR_LINEAR_SPACE_ENV_H
/* zcsr/linear_space/env.h — closed render-environment contract.
 *
 * A render environment is selected once for a scene/frame. It owns its
 * projection identity plus the shadow/palette/light formulas that are valid
 * only in that environment. There is no public selector that combines one
 * environment's projection with another environment's subsystem.
 *
 * This header is pure C and has no GL, heap, window or renderer dependency.
 * The renderer may consume it, but the environment modules can be unit-tested
 * on their own.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_vec2 {
    float x;
    float y;
} zcsr_vec2;

typedef struct zcsr_vec3 {
    float x;
    float y;
    float z;
} zcsr_vec3;

typedef struct zcsr_vec4 {
    float x;
    float y;
    float z;
    float w;
} zcsr_vec4;

/* Linear-light RGB. No display encoding is implied; callers must decode
 * DISPLAY values before constructing one of these. */
typedef struct zcsr_linear_rgb {
    float r;
    float g;
    float b;
} zcsr_linear_rgb;

/* Column-major 4x4 matrix: m[column * 4 + row]. */
typedef struct zcsr_mat4 {
    float m[16];
} zcsr_mat4;

/* Closed environment catalog. The X-list is the single source for both the
 * enum below and the coordinator's static identity table, so adding an
 * environment cannot leave the table/count out of sync. Values are stable and
 * must not be renumbered. ZCSR_LINEAR_ENV_COUNT is the terminal count and is
 * not a valid environment id. */
#define ZCSR_LINEAR_ENV_LIST(X) \
    X(ZCSR_LINEAR_ENV_2D, "2d", "zcsr.linear.env.2d", "zcsr_camera_2d") \
    X(ZCSR_LINEAR_ENV_2_5D, "2_5d", "zcsr.linear.env.2_5d", "zcsr_camera_2_5d") \
    X(ZCSR_LINEAR_ENV_3D_ORTHO, "3d_ortho", "zcsr.linear.env.3d_ortho", "zcsr_camera_3d_ortho") \
    X(ZCSR_LINEAR_ENV_3D_PERSPECTIVE, "3d_perspective", "zcsr.linear.env.3d_perspective", "zcsr_camera_3d_persp")

typedef enum zcsr_linear_env_id {
#define ZCSR_LINEAR_ENV_ENUM_MEMBER(id, env_name, descriptor_id, camera_type) id,
    ZCSR_LINEAR_ENV_LIST(ZCSR_LINEAR_ENV_ENUM_MEMBER)
#undef ZCSR_LINEAR_ENV_ENUM_MEMBER
    ZCSR_LINEAR_ENV_COUNT
} zcsr_linear_env_id;

typedef struct zcsr_env_2d_config {
    int view_w;
    int view_h;
    float center_x;
    float center_y;
    float px_per_unit;
} zcsr_env_2d_config;

typedef struct zcsr_env_2_5d_config {
    int view_w;
    int view_h;
    float center_x;
    float center_y;
    float px_per_unit;
    float height_shear;
} zcsr_env_2_5d_config;

typedef struct zcsr_env_3d_config {
    int screen_w;
    int screen_h;
    zcsr_mat4 view;
    zcsr_mat4 projection;
} zcsr_env_3d_config;

/* One tagged config. The environment validates its own id before reading the
 * matching union member; passing a 2D config to a 3D environment is refused,
 * never silently reinterpreted. */
typedef struct zcsr_env_config {
    zcsr_linear_env_id id;
    union {
        zcsr_env_2d_config two_d;
        zcsr_env_2_5d_config two_5d;
        zcsr_env_3d_config three_d;
    } u;
} zcsr_env_config;

typedef struct zcsr_screen_point {
    float x;
    float y;
    float depth;
    float sort_key;
} zcsr_screen_point;

/* Axis-aligned occluder box. x/y are the footprint; z spans [0, height].
 * `coverage` is the per-box shadow strength in [0, 1]. */
typedef struct zcsr_shadow_box {
    float min_x;
    float min_y;
    float max_x;
    float max_y;
    float height;
    float coverage;
} zcsr_shadow_box;

/* Depth map used by the 3D environments. `depth` stores [0, 1] depth values;
 * `light_view_projection` transforms world points into the map's NDC. */
typedef struct zcsr_shadow_map {
    const float* depth;
    int width;
    int height;
    float bias;
    int radius;
} zcsr_shadow_map;

typedef struct zcsr_shadow_query {
    zcsr_vec3 light_position;
    zcsr_vec3 surface_position;
    zcsr_vec3 surface_normal;
    const zcsr_shadow_box* boxes;
    int box_count;
    float epsilon;
    const zcsr_shadow_map* map;
    zcsr_mat4 light_view_projection;
} zcsr_shadow_query;

typedef struct zcsr_palette_query {
    /* Linear material albedo; ignored when a non-empty ramp is supplied. */
    zcsr_linear_rgb albedo;
    zcsr_linear_rgb tint;
    const zcsr_linear_rgb* ramp;
    int ramp_count;
    float ramp_t;
    /* Height used by the 2.5D height tint. */
    float z;
    float height_tint;
    /* Distance grade used by the 3D perspective environment. */
    float grade_amount;
    zcsr_linear_rgb grade_color;
} zcsr_palette_query;

typedef enum zcsr_env_light_kind {
    ZCSR_ENV_LIGHT_POINT = 0,
    ZCSR_ENV_LIGHT_PARALLEL,
    ZCSR_ENV_LIGHT_SPOT
} zcsr_env_light_kind;

typedef struct zcsr_light_query {
    zcsr_env_light_kind kind;
    zcsr_vec3 position;
    /* Direction the light travels (from the light toward the scene). */
    zcsr_vec3 direction;
    zcsr_linear_rgb color;
    float intensity;
    float radius;
    float decay;
    float inner_cos;
    float outer_cos;
} zcsr_light_query;

/* Bitmask over zcsr_env_light_kind: bit k is set when this closed environment
 * supports light kind k in its own L formula. The mask travels with the env
 * descriptor; the binding layer never switches on env_id to rebuild policy. */
#define ZCSR_ENV_LIGHT_KIND_BIT(kind) (1u << ((int)(kind)))

typedef struct zcsr_linear_env zcsr_linear_env;
struct zcsr_linear_env {
    const char* id;
    uint32_t allowed_light_kinds;
    bool (*config_valid)(const zcsr_env_config* config);
    void (*project)(const zcsr_linear_env* env,
                    const zcsr_env_config* config,
                    const zcsr_vec3* world,
                    zcsr_screen_point* out_screen);
    /* Returns visibility V in [0, 1]; 1 means fully lit. */
    float (*shadow)(const zcsr_linear_env* env,
                    const zcsr_shadow_query* query);
    void (*palette)(const zcsr_linear_env* env,
                    const zcsr_palette_query* query,
                    zcsr_linear_rgb* out_linear);
    void (*light)(const zcsr_linear_env* env,
                  const zcsr_light_query* query,
                  const zcsr_vec3* surface,
                  const zcsr_vec3* normal,
                  zcsr_linear_rgb* out_linear);
};

/* Config constructors. They only tag and fill; environment validation remains
 * the environment's responsibility. */
void zcsr_env_config_2d(zcsr_env_config* out,
                        int view_w,
                        int view_h,
                        float center_x,
                        float center_y,
                        float px_per_unit);
void zcsr_env_config_2_5d(zcsr_env_config* out,
                          int view_w,
                          int view_h,
                          float center_x,
                          float center_y,
                          float px_per_unit,
                          float height_shear);
void zcsr_env_config_3d(zcsr_env_config* out,
                        zcsr_linear_env_id id,
                        int screen_w,
                        int screen_h,
                        const zcsr_mat4* view,
                        const zcsr_mat4* projection);

/* Column-major transform helpers. */
zcsr_vec4 zcsr_mat4_transform_vec4(const zcsr_mat4* matrix, zcsr_vec4 v);
zcsr_vec3 zcsr_mat4_transform_point(const zcsr_mat4* matrix, zcsr_vec3 p);

/* True when `env` declares `kind` supported in its L formula. A NULL env or
 * an out-of-range kind returns false. The env->light entry itself leaves its
 * output at zero for a disallowed kind; callers must pre-check with this API.
 * Header-inline so consumers of the binding validator do not need to link a
 * particular environment module just to inspect the descriptor mask. */
static inline bool zcsr_env_allows_light(const zcsr_linear_env* env,
                                         zcsr_env_light_kind kind)
{
    if (env == NULL) return false;
    if (kind < ZCSR_ENV_LIGHT_POINT || kind > ZCSR_ENV_LIGHT_SPOT) return false;
    return (env->allowed_light_kinds & ZCSR_ENV_LIGHT_KIND_BIT(kind)) != 0u;
}

/* Shared 3D PCF utility; the 3D environments use their own query matrix. */
float zcsr_shadow_pcf(const zcsr_shadow_map* map,
                      const zcsr_mat4* light_view_projection,
                      zcsr_vec3 world_point);

/* Outer linear composition. `lights` and `visibility` may be NULL when
 * `count` is zero. The environment descriptor chooses the formula; this
 * function only performs the shared linear combine. */
zcsr_linear_rgb zcsr_linear_compose(zcsr_linear_rgb albedo,
                                    zcsr_linear_rgb self_luminescence,
                                    const zcsr_linear_rgb* lights,
                                    const float* visibility,
                                    int count,
                                    zcsr_linear_rgb ambient);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LINEAR_SPACE_ENV_H */
