#ifndef ZCSR_GL_RENDER3D_SCENE_H
#define ZCSR_GL_RENDER3D_SCENE_H
/* Tier 0 3D scene list for the GL/GLES linear pipeline.
 *
 * This is not a second renderer: it is a fixed-capacity instance list on top of
 * zcsr_gl_3d_draw_mesh. Mesh upload, depth, shadow, and material semantics stay
 * in gl_render3d.h. The scene layer only adds model transforms, per-instance
 * tint/opacity with a sorted transparent pass, distance LOD selection, and
 * clip-space AABB culling for the main and shadow passes.
 *
 * The caller owns the scene storage. A scene is valid for one render thread;
 * mesh handles remain owned by the caller and are not destroyed with it.
 *
 * Transparent pass boundary (heuristic, not OIT): the sort key is the model
 * translation projected into view space; it does not include the rotated or
 * scaled mesh AABB center, so overlapping or rotated blends may still order
 * incorrectly. Instances with an equal depth key fall back to submission
 * order. There is no order-independent transparency, no per-pixel depth sort,
 * and no screen-size LOD in Tier 0.
 */
#include "gl_render3d.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCSR_GL_3D_MAX_SCENE_INSTANCES 256

typedef struct zcsr_gl_3d_scene_instance {
    zcsr_gl_3d_mesh mesh;
    float model[16];  /* column-major local -> world */
    float tint[3];    /* linear RGB multiplied with the mesh base color */
    bool cast_shadow;
    bool visible;
    /* Transparent instance. opacity is multiplied by the mesh opacity;
     * alpha_blend=true or a resulting opacity below 1 routes the instance to
     * the sorted back-to-front pass. */
    bool alpha_blend;
    float opacity;    /* 0..1; <= 0 means 1.0 */
    /* Optional distance LOD. lod_mesh[0] is the nearest level; each entry is
     * used while distance <= lod_distance[i]. A zero mesh falls back to the
     * base mesh. lod_count==0 keeps the base mesh. */
    uint32_t lod_count;
    zcsr_gl_3d_mesh lod_mesh[ZCSR_GL_3D_MAX_LOD];
    float lod_distance[ZCSR_GL_3D_MAX_LOD];
} zcsr_gl_3d_scene_instance;

typedef struct zcsr_gl_3d_scene {
    zcsr_gl_3d_scene_instance instances[ZCSR_GL_3D_MAX_SCENE_INSTANCES];
    uint32_t count;
    /* Number of transparent instances that could not be routed to the sorted
     * bucket because the fixed capacity was reached. Always 0 in the current
     * fixed-capacity layout (bucket size == instance capacity); the counter is
     * the explicit failure signal if a future layout widens the gap. */
    uint32_t transparent_dropped;
} zcsr_gl_3d_scene;

/* Clear the list. Does not touch meshes. */
void zcsr_gl_3d_scene_init(zcsr_gl_3d_scene* scene);

/* Append one instance. Returns the instance index, or -1 when the list is full,
 * the mesh handle is zero, the model matrix is non-finite, or tint is invalid. */
int zcsr_gl_3d_scene_add(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                         const float model[16], const float tint[3],
                         bool cast_shadow);

/* Add an instance with explicit opacity and blend intent. */
int zcsr_gl_3d_scene_add_ex(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                            const float model[16], const float tint[3],
                            bool cast_shadow, float opacity, bool alpha_blend);

/* Add an instance with up to three distance LOD meshes. `lod_count` is clamped
 * to 3; distances must be positive and non-decreasing. The base mesh is used
 * when no LOD level matches. */
int zcsr_gl_3d_scene_add_lod(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                             const float model[16], const float tint[3],
                             bool cast_shadow, const zcsr_gl_3d_mesh* lod_meshes,
                             const float* lod_distances, uint32_t lod_count);

/* Draw visible instances into the active main pass. The binding supplies the
 * view-projection used for culling and the camera position for LOD selection.
 * The scene is mutated to record the transparent-bucket overflow counter;
 * returns the number of instances sent. */
size_t zcsr_gl_3d_draw_scene(zcsr_gl_renderer* renderer,
                             zcsr_gl_3d_scene* scene,
                             const zcsr_linear_space_3d_binding* binding);

/* Draw cast_shadow instances into the active shadow pass, culled against the
 * light clip volume from the binding's shadow light_view_projection.
 * Returns the number of instances sent. */
size_t zcsr_gl_3d_draw_scene_shadow(zcsr_gl_renderer* renderer,
                                    const zcsr_gl_3d_scene* scene,
                                    const zcsr_linear_space_3d_binding* binding);

/* Number of transparent instances dropped because the sorted bucket reached
 * its fixed capacity (0 in the current layout). Read this after a draw call to
 * detect an overflow instead of relying on a silent drop. */
size_t zcsr_gl_3d_scene_transparent_dropped(const zcsr_gl_3d_scene* scene);

/* Clip-space AABB test shared by the two scene passes. The matrix is the
 * column-major projection * view product. Inverted or non-finite boxes return
 * false. */
bool zcsr_gl_3d_clip_aabb_visible(const float view_projection[16],
                                  const float world_min[3],
                                  const float world_max[3]);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_GL_RENDER3D_SCENE_H */
