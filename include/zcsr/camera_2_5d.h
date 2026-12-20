#ifndef ZCSR_CAMERA_2_5D_H
#define ZCSR_CAMERA_2_5D_H
/* Strongly typed 2.5D affine height-shear camera (CAM_2_5D).
 *
 * Independent projection identity: this type owns its full parameter block,
 * its own shear View, forward map and height/ground inverses. It does not
 * share a struct, a View or a formula with the 2D similarity camera, and it
 * never depends on the 2D type. Algebraically CAM_2D is the k = 0 special
 * case of this camera; an algebraic special case is not an identity merge.
 *
 * Coordinate convention: Z-up world, ground z = 0; y is ground depth, z is
 * height; screen origin top-left, screen y down. Pure float math, zero heap,
 * no GL / platform dependency.
 *
 * Own shear View (docs/CAMERA_MATH_MODEL.md §5.2):
 *   u = x - c_x,  v = y - c_y - k * z,  k = cot(theta)
 *
 * Forward (isotropic p_x = p_y = p):
 *   sx = W/2 + p * u
 *   sy = H/2 + p * v
 *
 * Inverse, known height z:
 *   x = c_x + (sx - W/2) / p
 *   y = c_y + (sy - H/2) / p + k * z
 *
 * Ground inverse, z = 0:
 *   x = c_x + (sx - W/2) / p
 *   y = c_y + (sy - H/2) / p
 *
 * Domain: theta in (0°, 90°] keeps k finite. A finite pitch outside
 * (0°, 90°] (pitch <= 0 or pitch > 90) is rejected: the stored state is
 * left untouched. Product domain is k >= 0; k non-finite or < 0 is
 * rejected. The kernel is span{(0, k, 1)}: one screen pixel corresponds to
 * a ray, so an inverse must fix a height or intersect a plane.
 *
 * Failure conditions: p non-finite or <= 0, viewport W/H <= 0, centre or
 * inputs/results non-finite, k non-finite or < 0. On failure the bool entry
 * point returns false and writes nothing; an out pointer may be NULL, and a
 * non-NULL out pointer is written only on success.
 */
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mutable camera parameter block (docs/CAMERA_ARCHITECTURE.md §3.2). */
typedef struct {
    float center_x;       /* world coordinate at the viewport centre */
    float center_y;      /* world coordinate at the viewport centre */
    float px_per_unit;   /* zoom: pixels per world unit, p > 0 */
    float height_shear;  /* k = cot(theta), product domain k >= 0 */
    int   view_w;        /* viewport width in pixels, W > 0 */
    int   view_h;        /* viewport height in pixels, H > 0 */
} zcsr_camera_2_5d;

/* Own height-shear View: centre + p + k + pixel half extents. No 3D basis
 * vectors, no perspective division, no clip/NDC. */
typedef struct {
    float center_x;
    float center_y;
    float px_per_unit;
    float height_shear;
    float half_width_px;  /* W/2 in pixels */
    float half_height_px; /* H/2 in pixels */
} zcsr_camera_2_5d_view;

/* Initialise the camera. Returns false (and leaves *c untouched) when p is
 * non-finite or <= 0, the viewport is <= 0, a centre coordinate is
 * non-finite, or k is non-finite or < 0. */
bool zcsr_camera_2_5d_init(zcsr_camera_2_5d* c, int view_w, int view_h,
                           float center_x, float center_y,
                           float px_per_unit, float height_shear);

/* Replace the viewport size. Returns false and keeps the old size when either
 * dimension is <= 0. */
bool zcsr_camera_2_5d_set_viewport(zcsr_camera_2_5d* c, int w, int h);

/* Re-centre the camera on a world point. Returns false and keeps the old
 * centre when the point is non-finite. */
bool zcsr_camera_2_5d_move_to(zcsr_camera_2_5d* c, float wx, float wy);

/* Set pitch in degrees. Non-finite input, or a finite pitch outside the
 * math domain (0°, 90°] (pitch <= 0 or pitch > 90), returns false and
 * leaves every camera field untouched. An accepted pitch is stored as
 * k = cot(theta); 90° stores k = 0. */
bool zcsr_camera_2_5d_set_pitch_deg(zcsr_camera_2_5d* c, float pitch_deg);

/* Convert a pitch in degrees (math domain (0°, 90°]) to the stored shear
 * k = cot(theta) and the ground foreshortening factor sin(theta). This is the
 * single source any adapter uses to obtain a 2.5D shear; no other module may
 * re-derive cot(theta) or keep a second copy of this trig. out_shear must be
 * non-NULL; out_ground_sin may be NULL when only the shear is wanted. Returns
 * false when out_shear is NULL, the pitch is non-finite, outside (0°, 90°], or
 * the resulting k is non-finite or negative; on failure nothing is written. */
bool zcsr_camera_2_5d_pitch_to_shear(float pitch_deg,
                                     float* out_shear,
                                     float* out_ground_sin);

/* Current pitch in degrees. k <= 0 reads back as 90°; a non-finite stored k
 * reads back as 90°. */
float zcsr_camera_2_5d_get_pitch_deg(const zcsr_camera_2_5d* c);

/* Build the own shear View from the current camera state. Returns false when
 * the camera state is invalid or out_view is NULL. */
bool zcsr_camera_2_5d_view_make(const zcsr_camera_2_5d* c,
                                 zcsr_camera_2_5d_view* out_view);

/* World -> pixels (y-down screen), including the height-shear rise for wz.
 * Returns false when the camera state or an input is non-finite/invalid, or
 * when a result is non-finite. Out pointers may be NULL. */
bool zcsr_camera_2_5d_world_to_px(const zcsr_camera_2_5d* c,
                                  float wx, float wy, float wz,
                                  float* out_px, float* out_py);

/* Pixels -> world at the given fixed height z. Reverses the subtracted k*z.
 * Returns false when the camera state or an input is non-finite/invalid, or
 * when a result is non-finite. Out pointers may be NULL. */
bool zcsr_camera_2_5d_px_to_world_at_z(const zcsr_camera_2_5d* c,
                                       float px, float py, float z,
                                       float* out_wx, float* out_wy);

/* Pixels -> world on the ground plane z = 0. Returns false when the camera
 * state or an input is non-finite/invalid, or when a result is non-finite.
 * Out pointers may be NULL. */
bool zcsr_camera_2_5d_px_to_world_ground(const zcsr_camera_2_5d* c,
                                        float px, float py,
                                        float* out_wx, float* out_wy);

/* World length -> pixel length (scales world sizes to screen):
 * px = world_size * px_per_unit. world_size is a non-negative scalar length in
 * the screen-parallel plane (X / ground Y); the isotropic px_per_unit applies,
 * there is no height_shear factor — projected height uses k = height_shear
 * through world_to_px separately. Fail-closed posture: 0.0f is returned when the
 * camera is invalid, world_size is negative or non-finite, or the scaled result
 * is non-finite. Note a legitimate zero-length input also yields 0.0f, so a
 * returned 0 cannot by itself distinguish failure; callers that must separate
 * the two should validate the camera through the bool entry points and treat a
 * non-positive derived size as non-drawable. */
float zcsr_camera_2_5d_world_to_px_size(const zcsr_camera_2_5d* c,
                                       float world_size);

/* Painter sort key (far-to-near ascending) for a world point in this camera's
 * own axes: q = height_shear * (wy - center_y) + wz. Returns 0 when the camera
 * state or an input is non-finite/invalid; callers must treat a rejected
 * result as a non-drawable entity rather than comparing against 0. */
float zcsr_camera_2_5d_sort_key(const zcsr_camera_2_5d* c,
                                float wx, float wy, float wz);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_CAMERA_2_5D_H */
