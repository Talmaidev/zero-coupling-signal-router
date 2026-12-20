#ifndef ZCSR_CAMERA_2D_H
#define ZCSR_CAMERA_2D_H
/* Strongly typed 2D orthographic similarity camera (CAM_2D).
 *
 * Independent projection identity: this type owns its full parameter block,
 * its own 2D similarity View, forward map and unique ground inverse. It does
 * not share a struct, a View or a formula with the 2.5D height-shear camera,
 * and it never calls a 2.5D formula. Algebraically it is the k = 0 special
 * case of CAM_2_5D; an algebraic special case is not an identity merge.
 *
 * Coordinate convention: planar world axes x/y; screen origin top-left,
 * screen y down. Pure float math, zero heap, no GL / platform dependency.
 *
 * Forward (docs/CAMERA_MATH_MODEL.md §5.1):
 *   sx = W/2 + p * (x - c_x)
 *   sy = H/2 + p * (y - c_y)
 *
 * Inverse (unique ground inverse):
 *   x = c_x + (sx - W/2) / p
 *   y = c_y + (sy - H/2) / p
 *
 * Failure conditions: p non-finite or <= 0, viewport W/H <= 0, centre or
 * inputs/results non-finite. On failure the bool entry point returns false
 * and writes nothing; an out pointer may be NULL, and a non-NULL out pointer
 * is written only on success.
 */
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mutable camera parameter block (docs/CAMERA_ARCHITECTURE.md §3.1). */
typedef struct {
    float center_x;       /* world coordinate at the viewport centre */
    float center_y;       /* world coordinate at the viewport centre */
    float px_per_unit;    /* zoom: pixels per world unit, p > 0 */
    int   view_w;         /* viewport width in pixels, W > 0 */
    int   view_h;         /* viewport height in pixels, H > 0 */
} zcsr_camera_2d;

/* Own 2D similarity View: centre + p + pixel half extents. No basis vectors,
 * no matrix stack, no depth term. */
typedef struct {
    float center_x;
    float center_y;
    float px_per_unit;
    float half_width_px;  /* W/2 in pixels */
    float half_height_px; /* H/2 in pixels */
} zcsr_camera_2d_view;

/* Initialise the camera. Returns false (and leaves *c untouched) when p is
 * non-finite or <= 0, the viewport is <= 0, or a centre coordinate is
 * non-finite. */
bool zcsr_camera_2d_init(zcsr_camera_2d* c, int view_w, int view_h,
                          float center_x, float center_y, float px_per_unit);

/* Replace the viewport size. Returns false and keeps the old size when either
 * dimension is <= 0. */
bool zcsr_camera_2d_set_viewport(zcsr_camera_2d* c, int w, int h);

/* Replace the zoom (pixels per world unit). Returns false and keeps the old
 * zoom when p is non-finite or <= 0. */
bool zcsr_camera_2d_set_zoom(zcsr_camera_2d* c, float px_per_unit);

/* Re-centre the camera on a world point. Returns false and keeps the old
 * centre when the point is non-finite. */
bool zcsr_camera_2d_move_to(zcsr_camera_2d* c, float wx, float wy);

/* Build the own 2D similarity View from the current camera state. Returns
 * false when the camera state is invalid or out_view is NULL. */
bool zcsr_camera_2d_view_make(const zcsr_camera_2d* c,
                             zcsr_camera_2d_view* out_view);

/* World -> pixels (y-down screen). Returns false when the camera state or an
 * input is non-finite/invalid, or when a result is non-finite. Out pointers
 * may be NULL. */
bool zcsr_camera_2d_world_to_px(const zcsr_camera_2d* c,
                                float wx, float wy,
                                float* out_px, float* out_py);

/* Pixels -> world (unique ground inverse). Returns false when the camera state
 * or an input is non-finite/invalid, or when a result is non-finite. Out
 * pointers may be NULL. */
bool zcsr_camera_2d_px_to_world(const zcsr_camera_2d* c,
                                float px, float py,
                                float* out_wx, float* out_wy);

/* World length -> pixel length (scales sprite world sizes to screen):
 * px = world_size * px_per_unit. world_size is a non-negative length.
 * Fail-closed posture: 0.0f is returned when the camera is invalid, world_size
 * is negative or non-finite, or the scaled result is non-finite. A legitimate
 * zero-length input also yields 0.0f, so a returned 0 cannot by itself
 * distinguish failure; callers that must separate the two should validate the
 * camera through the bool entry points and treat a non-positive derived size as
 * non-drawable. */
float zcsr_camera_2d_world_to_px_size(const zcsr_camera_2d* c,
                                      float world_size);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_CAMERA_2D_H */
