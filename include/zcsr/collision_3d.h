#ifndef ZCSR_COLLISION_3D_H
#define ZCSR_COLLISION_3D_H
/* zcsr_collision — 3D query primitives.
 * Pure functions, no state, no heap allocation; all inputs and outputs are
 * held by the caller. Lives in the zcsr_collision target next to collision.h
 * (2D); collision.h and glrender_3d.* are untouched. No zcsr_vec3 redefinition:
 * all types use the zcsr_col_* prefix.
 *
 * zcsr_collision — 3D 查询图元。
 * 纯函数、无状态、无堆分配；所有输入输出由调用方持有。归属 zcsr_collision
 * 目标，不改 collision.h；类型全部使用 zcsr_col_* 前缀。 */
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_col_vec3 { float x, y, z; } zcsr_col_vec3;

/* Axis-aligned box: valid when finite and min <= max on every axis. */
typedef struct zcsr_col_aabb3 { zcsr_col_vec3 min, max; } zcsr_col_aabb3;
/* Sphere: valid when center is finite and radius > 0. */
typedef struct zcsr_col_sphere3 { zcsr_col_vec3 center; float radius; } zcsr_col_sphere3;
/* Capsule: segment a-b inflated by radius (> 0); a == b degenerates to a sphere. */
typedef struct zcsr_col_capsule3 { zcsr_col_vec3 a, b; float radius; } zcsr_col_capsule3;
/* Ray: direction need not be normalized; maximum_distance uses the same unit as
 * direction and hit distance (out_distance) is a multiple of direction. */
typedef struct zcsr_col_ray3 {
    zcsr_col_vec3 origin;
    zcsr_col_vec3 direction;
    float maximum_distance;
} zcsr_col_ray3;

/* Strict overlap: boundary contact does not count (same as 2D). */
bool zcsr_col_aabb3_intersect(zcsr_col_aabb3 a, zcsr_col_aabb3 b);
/* Point containment uses [min, max) on every axis (same as 2D). */
bool zcsr_col_aabb3_contains_point(zcsr_col_aabb3 box, zcsr_col_vec3 point);

/* First ray/AABB hit. Origin inside -> true, distance 0. out_distance may be
 * NULL; untouched on failure. */
bool zcsr_col_ray3_aabb(zcsr_col_ray3 ray, zcsr_col_aabb3 box, float *out_distance);
/* First ray/sphere hit (boundary counts). Origin inside -> distance 0. */
bool zcsr_col_ray3_sphere(zcsr_col_ray3 ray, zcsr_col_sphere3 sphere, float *out_distance);
/* First ray/capsule hit (capsule = segment + radius, boundary counts). */
bool zcsr_col_ray3_capsule(zcsr_col_ray3 ray, zcsr_col_capsule3 capsule, float *out_distance);

/* Boundary contact counts as intersection; invalid radius <= 0 -> false. */
bool zcsr_col_sphere3_aabb3_intersect(zcsr_col_sphere3 sphere, zcsr_col_aabb3 box);
bool zcsr_col_capsule3_aabb3_intersect(zcsr_col_capsule3 capsule, zcsr_col_aabb3 box);
bool zcsr_col_capsule3_sphere3_intersect(zcsr_col_capsule3 capsule, zcsr_col_sphere3 sphere);

/* Continuous sweep over the normalized interval t in [0, 1]; velocity is the
 * whole-interval displacement. Already overlapping at start -> true, time 0;
 * zero velocity without overlap -> false. out_time may be NULL. */
bool zcsr_col_aabb3_sweep(zcsr_col_aabb3 moving_box, zcsr_col_vec3 velocity,
                          zcsr_col_aabb3 fixed_box, float *out_time);
bool zcsr_col_sphere3_sweep_aabb3(zcsr_col_sphere3 sphere, zcsr_col_vec3 velocity,
                                  zcsr_col_aabb3 box, float *out_time);

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_COLLISION_3D_H */
