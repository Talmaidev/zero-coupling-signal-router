#ifndef ZCSR_SCENE_SUBMIT_H
#define ZCSR_SCENE_SUBMIT_H

/* Unified scene submission bridge.
 *
 * One caller-facing entry decides how a zcsr_scene reaches the renderer:
 *   DISPLAY -> screen-space quads (path A, unlit, painter order);
 *   LIT     -> world-space faces through the Light2D G-buffer (path B).
 *
 * The bridge owns no scene data and no GL state. It reuses two canonical
 * sources instead of duplicating them:
 *   - zcsr_scene_entity_quad() for the entity shape (pivot/rotation/override);
 *   - zcsr_scene_draw_quads() for the display path.
 *
 * Axis adapter: zcsr_scene is x/z ground + y height; Light2D is x/y ground +
 * z elevation. Therefore scene (x,y,z) -> Light2D (x, z, y).
 *
 * Camera adapter is a restricted approximate adapter for the supported slice
 * only (yaw = 0, roll = 0, pitch in (0, 90]). The 2.5D shear camera has one
 * isotropic ppu, so the pitched ortho camera's depth foreshortening is
 * approximated: the horizontal scale agrees exactly, but depth/height
 * separation (1/sin theta) is folded into the single shear k = cot theta and
 * is not reproduced exactly. The 20° figure in zcsr_camera_2_5d_set_pitch_deg
 * is only that API's convenience clamp, not this bridge's math domain; the
 * bridge still accepts 0 < pitch < 20° by mathematical cot. At 90° the shear
 * is k = 0, matching zcsr_camera_2_5d_set_pitch_deg. Non-zero yaw/roll are
 * rejected rather than silently mis-projected.
 */

#include "zcsr/gl_render.h"
#include "zcsr/scene.h"
#include "zcsr/scene_render.h"
#include "zcsr/camera_2_5d.h"
#include "zcsr/camera_3d_ortho.h"
#include "zcsr/camera_3d_persp.h"
#include "zcsr/linear_space/runtime_binding.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef enum zcsr_scene_submit_path {
    ZCSR_SCENE_SUBMIT_DISPLAY = 0, /* path A: screen-space, unlit */
    ZCSR_SCENE_SUBMIT_LIT = 1      /* path B: world G-buffer faces */
} zcsr_scene_submit_path;

/* One scene entity in Light2D world axes. corners_xyz is four points in the
 * scene's boundary order; normal_xyz follows that boundary order (consistent
 * winding required: reversing the four points flips the normal), so explicit
 * quads work too. tint is the scene's display-domain tint. */
typedef struct zcsr_scene_world_quad {
    zcsr_entity_id id;
    float corners_xyz[12];
    float normal_xyz[3];
    float tint_rgba[4];
    uint32_t texture;
} zcsr_scene_world_quad;

typedef struct zcsr_scene_submit_stats {
    size_t visible;   /* visible entities, including lights */
    size_t drawable;  /* visible, non-light entities with a valid canonical quad */
    size_t submitted; /* faces/quads accepted by the renderer */
    size_t skipped;   /* visible - submitted (lights, invalid, or renderer-rejected) */
} zcsr_scene_submit_stats;

/* Path-B bridge: convert the scene's 3D orthographic camera to the Light2D
 * 2.5D shear camera. Supported slice only: yaw = 0, roll = 0, pitch in
 * (0, 90] degrees. The camera setter's 20° convenience clamp does NOT apply
 * here; the bridge accepts 0 < pitch < 20° by mathematical cot. A near-90°
 * cosine rounding residue (cos in (-1e-6, 0)) is flattened to 0, the same
 * threshold as zcsr_camera_2_5d_set_pitch_deg; 90° stores k = 0. Returns
 * false for a non-zero yaw/roll, non-positive pitch/ortho/view, a degenerate
 * cotangent, or any non-finite value. The result is populated through
 * zcsr_camera_2_5d_init; pure math, no GL. */
bool zcsr_scene_submit_camera_2_5d(const zcsr_camera_3d_ortho* ortho,
                                   zcsr_camera_2_5d* out);

/* Build the canonical world quad for one entity, converting scene axes to
 * Light2D axes. Returns false when the entity is missing or the resulting
 * quad/normal is non-finite. Pure math, no GL. */
bool zcsr_scene_entity_world_quad(const zcsr_scene* scene,
                                  zcsr_entity_id id,
                                  zcsr_scene_world_quad* out_quad);

/* Path-B submission order: visible, non-light entities with a valid canonical
 * quad, sorted by the bound 2.5D shear-camera q key ascending (far-to-near),
 * then insertion index. Path B has no depth attachment, so layer/order are
 * NOT depth keys; they remain Path-A painter controls only. q is averaged over
 * the four face corners:
 *   q = camera->height_shear * (light2d_world_y - camera->center_y)
 *       + light2d_world_z
 * where light2d_world_y is scene z (ground depth) and light2d_world_z is
 * scene y (height). This is the only LIT sort used by zcsr_scene_submit.
 * Pure math, no GL. Returns the number of indices written (<= capacity); 0 on
 * invalid input or no drawable entities. */
size_t zcsr_scene_build_lit_order(const zcsr_scene* scene,
                                  const zcsr_camera_2_5d* camera,
                                  size_t* out_indices,
                                  size_t capacity);

/* Submit the whole scene through one path.
 *   DISPLAY requires scratch/capacity >= drawable count (visible non-light
 *   entities with a valid canonical quad; lights are skipped). It performs its
 *   own begin/flush through zcsr_scene_draw_quads and succeeds only when
 *   submitted == drawable.
 *   LIT ignores scratch/capacity, sorts faces by the documented q key, and
 *   performs geo_begin/geo_end. geo_begin fails unless the current GL
 *   framebuffer is a valid four-attachment Light2D G-buffer bound through
 *   zcsr_light2d_begin_geometry / zcsr_gl_l2d_gbuffer_begin. LIT also succeeds
 *   only when submitted == drawable.
 * Returns false on invalid input, unsupported camera, insufficient display
 * scratch, unbound/invalid LIT G-buffer, or a renderer begin/end/face failure.
 * Stats may be NULL; when present they are zeroed first and filled on both
 * success and failure. */
bool zcsr_scene_submit(zcsr_gl_renderer* renderer,
                       const zcsr_scene* scene,
                       zcsr_scene_submit_path path,
                       zcsr_scene_quad_instance* scratch,
                       size_t capacity,
                       zcsr_scene_submit_stats* out_stats);

/* ---- 3D main-pass begin wrappers -----------------------------------------
 * These wrap the closed-environment binding builder and the GL 3D carrier
 * begin. They do not derive a view/projection, select an environment outside
 * the coordinator binding, or keep a second S/P/L contract.
 *
 * Flow: build the neutral 3D binding through zcsr_linear_space_bind_3d_ortho /
 * zcsr_linear_space_bind_3d_persp (coordinator-resolved, env-config validated),
 * then call zcsr_gl_3d_begin on that binding. S/P/L start at the binding
 * builder's neutral defaults.
 *
 * Lifecycle: when `out_binding` is non-NULL the constructed binding is written
 * back there on success; the caller may refill its palette/lights/shadow and
 * call zcsr_gl_3d_begin again before the next begin. When `out_binding` is NULL
 * the binding is kept stack-local and not exposed. Bind failure writes nothing
 * to *out_binding and returns false; begin failure also returns false.
 *
 * To customize palette/lights/shadow before the first begin, build the binding
 * with zcsr_linear_space_bind_3d_*, fill S/P/L, and call zcsr_gl_3d_begin
 * directly; this wrapper ships neutral S/P/L only. */
bool zcsr_scene_submit_3d_begin_ortho(zcsr_gl_renderer* renderer,
                                     const zcsr_camera_3d_ortho* camera,
                                     float near_z,
                                     float far_z,
                                     zcsr_linear_space_3d_binding* out_binding);
bool zcsr_scene_submit_3d_begin_persp(zcsr_gl_renderer* renderer,
                                     const zcsr_camera_3d_persp* camera,
                                     zcsr_linear_space_3d_binding* out_binding);

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_SCENE_SUBMIT_H */
