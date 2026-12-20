#ifndef ZCSR_CAMERA_3D_PERSP_H
#define ZCSR_CAMERA_3D_PERSP_H

/* CAM_3D_PERSP: independent 3D perspective camera (ZCSR_SPACE_PERSPECTIVE).
 *
 * Strong-typed camera type with its own complete computation: parameter
 * block -> coordinate convention -> its own View -> forward projection with
 * perspective division -> inverse ray/plane pick -> failure domain. It does
 * NOT share a base struct, a shared parameter block, or a runtime
 * projection-id branch with zcsr_camera_3d_ortho, and it does not call any
 * other camera module.
 *
 * World: Y-up, ground y = 0, x lateral, z ground depth; yaw = 0 looks toward
 * -Z. Screen: origin top-left, y down.
 *
 * View (yaw -> pitch, no roll):
 *   x1 = dx cos psi - dz sin psi
 *   z1 = dx sin psi + dz cos psi
 *   x_v = x1
 *   y_v = dy cos theta - z1 sin theta
 *   z_v = dy sin theta + z1 cos theta
 *   depth = -z_v
 *
 * Basis rebuilt from the stored angles (R x U = -F):
 *   R = ( cos psi, 0, -sin psi )
 *   U = ( -sin psi sin theta, cos theta, -cos psi sin theta )
 *   F = ( -sin psi cos theta, -sin theta, -cos psi cos theta )
 *
 * q = 1 / tan(fov_y / 2). Both axes map with the vertical half-height H/2:
 *   px = W/2 + (q x_v / depth) * H/2
 *   py = H/2 - (q y_v / depth) * H/2
 *
 * Pure float math, zero heap, no GL / platform dependency, C17; includable
 * from C++17.
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_camera_3d_persp_view {
    /* Unit camera basis rebuilt from the stored yaw/pitch. */
    float right_x, right_y, right_z;
    float up_x, up_y, up_z;
    float forward_x, forward_y, forward_z;
    /* Eye point in world space. */
    float eye_x, eye_y, eye_z;
    /* q = 1 / tan(fov_y / 2); half_h = H / 2. */
    float q;
    float half_h;
} zcsr_camera_3d_persp_view;

typedef struct zcsr_camera_3d_persp {
    float eye_x, eye_y, eye_z;   /* camera position in world space */
    float yaw_deg;               /* 0 = looking towards -Z */
    float pitch_deg;             /* + = looking down, [-pi/2, +pi/2] */
    float fov_y_deg;             /* vertical field of view, degrees */
    float near_z, far_z;         /* clip distances along the view axis */
    int   view_w, view_h;        /* viewport in pixels */
} zcsr_camera_3d_persp;

/* Initialize; near_z = 0.1f, far_z = 10000.0f. Invalid fov / clip values are
 * stored as given; project / view_make fail closed on use. */
void zcsr_camera_3d_persp_init(zcsr_camera_3d_persp* c,
                               int view_w, int view_h,
                               float eye_x, float eye_y, float eye_z,
                               float yaw_deg, float pitch_deg,
                               float fov_y_deg);

void zcsr_camera_3d_persp_set_viewport(zcsr_camera_3d_persp* c, int w, int h);

/* Replace the near/far clip range. Returns false and leaves every camera
 * field untouched when either bound is non-finite, near_z <= 0, or
 * far_z <= near_z. */
bool zcsr_camera_3d_persp_set_clip(zcsr_camera_3d_persp* c,
                                   float near_z, float far_z);

/* Point the camera at a world target.
 *
 * Returns true when the pose was accepted; returns false and leaves every
 * camera field untouched when Eye/Target are NaN/Inf, or when
 * |Target - Eye|^2 <= 1e-12. On failure no NaN/Inf is produced.
 *
 * Convention: D = Target - Eye, F = D/|D|, h = sqrt(Fx^2 + Fz^2).
 *   - h > 1e-4: yaw = atan2(-Fx, -Fz), pitch = atan2(-Fy, h) (positive down).
 *   - h <= 1e-4 (F parallel to +/-Y): the previous valid yaw is retained; the
 *     first vertical pose after init keeps yaw = 0. pitch = atan2(-Fy, h).
 */
bool zcsr_camera_3d_persp_look_at(zcsr_camera_3d_persp* c,
                                  float tx, float ty, float tz);

/* Build the View for the current pose. Returns false when fov_y is not in
 * (0, 180), the derived focal scale q = 1 / tan(fov_y / 2) is non-finite or
 * non-positive, near_z <= 0, far_z <= near_z, the viewport is zero/negative,
 * any stored value is non-finite, or the produced basis is degenerate
 * (non-finite, length² outside ±2e-3 of 1, pairwise dot > 1e-3, or the basis
 * cross product collapses toward zero). The basis check is a degeneracy
 * backstop, not a complete unit-orthonormal validation. The closed-form Euler
 * vertical pose (pitch = +/-90, F parallel to +/-Y) stays legal: the
 * retained-yaw R/U remain unit orthonormal and finite. On failure out_view is
 * left untouched. */
bool zcsr_camera_3d_persp_view_make(const zcsr_camera_3d_persp* c,
                                    zcsr_camera_3d_persp_view* out_view);

/* Project a world point. Returns false when the point is behind the camera
 * (depth <= near_z), outside the far plane (depth > far_z), the camera is
 * invalid, or a result is non-finite. out_depth receives the view-space
 * distance. Any out pointer may be NULL. */
bool zcsr_camera_3d_persp_project(const zcsr_camera_3d_persp* c,
                                   float x, float y, float z,
                                   float* out_px, float* out_py,
                                   float* out_depth);

/* Inverse ground-plane query: screen pixel -> world point on y = 0.
 * The ray is the exact inverse of project: O = eye, D = normalized view ray
 * (xv, yv, -1) mapped back through the inverse yaw/pitch rotation. Returns
 * false when the ray is parallel to the ground or points away from it.
 * out_x/out_z may be NULL. */
bool zcsr_camera_3d_persp_screen_to_ground(const zcsr_camera_3d_persp* c,
                                           float px, float py,
                                           float* out_x, float* out_z);

/* Screen pixel -> world point on the plane (P0, N).
 *   xv = ((px - W/2) / (H/2)) / q,  yv = ((H/2 - py) / (H/2)) / q
 *   view ray = (xv, yv, -1); D = normalize(view ray) in world space.
 *   lambda = N . (P0 - O) / (N . D),  X = O + lambda D.
 * Returns false when |N . D| <= 1e-6 (parallel), lambda < 0 (behind the
 * ray origin), inputs are non-finite, or the result is non-finite.
 * out_x/out_y/out_z may be NULL. */
bool zcsr_camera_3d_persp_screen_to_plane(const zcsr_camera_3d_persp* c,
                                          float px, float py,
                                          float plane_x, float plane_y,
                                          float plane_z,
                                          float nx, float ny, float nz,
                                          float* out_x, float* out_y,
                                          float* out_z);

/* Screen-space rect of a camera-facing billboard of world size
 * world_w x world_h centred at (x,y,z). Perspective shrinks it with
 * distance. out_x/out_y receive the top-left corner; out_w/out_h the size.
 * Returns false when world_w/world_h are non-finite, the camera is invalid,
 * or a derived size/offset is non-finite; on failure every out pointer is
 * left untouched. Any out pointer may be NULL. */
bool zcsr_camera_3d_persp_billboard(const zcsr_camera_3d_persp* c,
                                   float x, float y, float z,
                                   float world_w, float world_h,
                                   float* out_x, float* out_y,
                                   float* out_w, float* out_h);

/* Pixels per world unit at the given view-space depth (0 when the camera is
 * invalid or depth <= near_z). */
float zcsr_camera_3d_persp_px_per_unit(const zcsr_camera_3d_persp* c,
                                       float depth);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_CAMERA_3D_PERSP_H */
