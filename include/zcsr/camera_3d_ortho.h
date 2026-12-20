#ifndef ZCSR_CAMERA_3D_ORTHO_H
#define ZCSR_CAMERA_3D_ORTHO_H

/* CAM_3D_ORTHO: independent 3D orthographic camera (ZCSR_SPACE_3D_ORTHO).
 *
 * This is a strong-typed camera type with its own complete computation:
 * parameter block -> coordinate convention -> its own View -> forward project
 * -> inverse ray/plane pick -> failure domain. It does NOT share a base
 * struct, a shared parameter block, or a runtime projection-id branch with
 * zcsr_camera_3d_persp, and it does not call any other camera module.
 *
 * World: Y-up, ground y = 0, x lateral, z ground depth.
 * Screen: origin top-left, y down.
 *
 * ortho_size is the visible vertical half-height S_v (declared here):
 *   scale s = H / (2 * ortho_size),  visible half width = S_v * W / H.
 *
 * Basis (psi = yaw, theta = pitch, phi = roll), before roll:
 *   r = ( cos psi, 0, -sin psi )
 *   f = ( -sin psi cos theta, -sin theta, -cos psi cos theta )
 *   u = r x f = ( -sin psi sin theta, cos theta, -cos psi sin theta )
 * Roll rotates the screen axes around the view axis:
 *   r' =  r cos phi + u sin phi
 *   u' = -r sin phi + u cos phi
 * Eye: e = t - d f.
 *
 * Pure float math, zero heap, no GL / platform dependency, C17; includable
 * from C++17.
 */

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_camera_3d_ortho_view {
    /* Unit screen basis after roll: r' (right), u' (up), f (forward). */
    float right_x, right_y, right_z;
    float up_x, up_y, up_z;
    float forward_x, forward_y, forward_z;
    /* Eye point in world space. */
    float eye_x, eye_y, eye_z;
    /* Pixels per world unit: s = H / (2 * ortho_size) (vertical half-height). */
    float scale;
} zcsr_camera_3d_ortho_view;

typedef struct zcsr_camera_3d_ortho {
    float target_x, target_y, target_z; /* look-at target point */
    float yaw_deg;                        /* around +Y; 0 looks toward -Z */
    float pitch_deg;                      /* positive = above target, looking down */
    float roll_deg;                       /* rotation around the view axis */
    float distance;                       /* eye distance behind the target */
    float ortho_size;                     /* visible vertical half-height S_v */
    int   view_w, view_h;                 /* viewport in pixels */
} zcsr_camera_3d_ortho;

/* Initialize with target = (0,0,0). Invalid viewport / ortho_size values are
 * stored as given; the project / view_make entry points fail closed on use. */
void zcsr_camera_3d_ortho_init(zcsr_camera_3d_ortho* c,
                               int view_w, int view_h,
                               float yaw_deg, float pitch_deg, float roll_deg,
                               float distance, float ortho_size);

void zcsr_camera_3d_ortho_set_target(zcsr_camera_3d_ortho* c,
                                     float tx, float ty, float tz);

void zcsr_camera_3d_ortho_set_viewport(zcsr_camera_3d_ortho* c, int w, int h);

/* Build the View for the current pose. Returns false when the viewport is
 * zero/negative, ortho_size <= 0, distance < 0, any stored value is
 * non-finite, the derived scale H / (2 * ortho_size) is non-finite or
 * non-positive, or the produced basis is degenerate (non-finite, length²
 * outside ±2e-3 of 1, pairwise dot > 1e-3, or the basis cross product
 * collapses toward zero). distance == 0 is legal: eye = target, and R/U/F are
 * still built independently from the Euler angles. The basis check is a
 * degeneracy backstop, not a complete unit-orthonormal validation. The
 * closed-form Euler vertical pose (pitch = +/-90, F parallel to +/-Y) stays
 * legal: the retained-yaw R/U remain unit orthonormal and finite. On failure
 * out_view is left untouched. */
bool zcsr_camera_3d_ortho_view_make(const zcsr_camera_3d_ortho* c,
                                    zcsr_camera_3d_ortho_view* out_view);

/* World (x,y,z) -> screen pixels. out_depth receives the eye-plane forward
 * distance depth = d + z_t. Returns false when the point is behind the eye
 * plane (depth <= 0), the camera is invalid, or a result is non-finite.
 * Any out pointer may be NULL. */
bool zcsr_camera_3d_ortho_project(const zcsr_camera_3d_ortho* c,
                                  float x, float y, float z,
                                  float* out_px, float* out_py,
                                  float* out_depth);

/* Screen pixel -> world point on the ground plane y = 0 (P0 = (0,0,0),
 * N = (0,1,0)). Returns false when the ray is parallel to the ground,
 * points away from it, or the camera is invalid. out_x/out_z may be NULL. */
bool zcsr_camera_3d_ortho_screen_to_ground(const zcsr_camera_3d_ortho* c,
                                           float px, float py,
                                           float* out_x, float* out_z);

/* Screen pixel -> world point on the plane (P0, N). The ray direction is
 * D = f; the ray origin is O = eye + r' u_px + u' v_px, with
 * u_px = (px - W/2)/s, v_px = (H/2 - py)/s.
 *   lambda = N . (P0 - O) / (N . D),  X = O + lambda D.
 * Returns false when |N . D| <= 1e-6 (parallel), lambda < 0 (behind the
 * ray origin), the plane/normal/ray inputs are non-finite, or the result is
 * non-finite. out_x/out_y/out_z may be NULL. */
bool zcsr_camera_3d_ortho_screen_to_plane(const zcsr_camera_3d_ortho* c,
                                         float px, float py,
                                         float plane_x, float plane_y, float plane_z,
                                         float nx, float ny, float nz,
                                         float* out_x, float* out_y,
                                         float* out_z);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_CAMERA_3D_ORTHO_H */
