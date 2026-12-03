#ifndef ZCSR_GL_RENDER3D_H
#define ZCSR_GL_RENDER3D_H
/* GPU 3D baseline for the OpenGL/GLES renderer.
 *
 * This is the Tier 0 3D path: one depth-correct forward renderer with a
 * directional shadow map, instanced mesh upload, and a linear-frame output.
 * It is deliberately small. Native explicit backends (D3D12/VK/Metal) are
 * separate adapter slots and are not implemented here. glTF import and
 * asset streaming are a later asset-layer step; this header accepts only
 * immutable mesh data the caller has already decoded.
 *
 * Contract:
 *   - a mesh is immutable GPU data; create/destroy on the render thread;
 *   - all matrices are column-major (m[column * 4 + row]);
 *   - the 3D pass renders into the renderer's linear frame target, then the
 *     existing present/read_rgba path applies the color pipeline once;
 *   - no per-map or per-mode API switch; one product profile selects this path.
 */
#include "gl_render.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t zcsr_gl_3d_mesh; /* 0 = invalid; slot handle */

typedef struct zcsr_gl_3d_vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
} zcsr_gl_3d_vertex;

typedef struct zcsr_gl_3d_mesh_desc {
    const zcsr_gl_3d_vertex* vertices;
    uint32_t vertex_count;
    const uint32_t* indices; /* NULL = non-indexed draw */
    uint32_t index_count;
    zcsr_gl_texture texture; /* 0 = use base_color only */
    float base_color[3];     /* linear RGB; usually {1,1,1} */
} zcsr_gl_3d_mesh_desc;

typedef struct zcsr_gl_3d_frame {
    float view[16];       /* column-major view matrix */
    float projection[16]; /* column-major projection matrix */
    float light_view_projection[16]; /* world -> light clip space */
    float light_direction[3];        /* surface -> light, normalized by the renderer */
    float light_color[3];            /* linear RGB */
    float ambient[3];                /* linear RGB */
    float clear_color[4];            /* linear RGBA; alpha ignored */
    float shadow_bias;               /* 0 = default */
    int shadow_map_size;             /* 0 = 1024 */
    bool enable_shadows;
} zcsr_gl_3d_frame;

typedef struct zcsr_gl_3d_perspective_camera {
    float eye[3];
    float target[3];
    float up[3];
    float fov_y_radians;
    float near_z;
    float far_z;
    float aspect; /* width / height; <= 0 means 1.0 */
} zcsr_gl_3d_perspective_camera;

typedef struct zcsr_gl_3d_ortho_camera {
    float eye[3];
    float target[3];
    float up[3];
    float ortho_size; /* visible height in world units */
    float near_z;
    float far_z;
    float aspect; /* width / height; <= 0 means 1.0 */
} zcsr_gl_3d_ortho_camera;

/* Column-major matrix helpers. */
void zcsr_gl_3d_mat4_identity(float out[16]);
void zcsr_gl_3d_mat4_multiply(float out[16], const float a[16], const float b[16]);

/* Camera helpers; view and projection are written separately so the caller
 * can compose them once and reuse the pair. Returns false for a degenerate
 * camera (zero basis, invalid FOV, near >= far, or ortho_size <= 0). */
bool zcsr_gl_3d_make_perspective(const zcsr_gl_3d_perspective_camera* camera,
                                 float view[16], float projection[16]);
bool zcsr_gl_3d_make_ortho(const zcsr_gl_3d_ortho_camera* camera,
                           float view[16], float projection[16]);

/* Mesh lifetime. `desc` is copied to GPU storage; the caller may release its
 * arrays after this call. Returns 0 when the slot pool is full or the payload
 * is invalid. */
zcsr_gl_3d_mesh zcsr_gl_3d_mesh_create(zcsr_gl_renderer* renderer,
                                       const zcsr_gl_3d_mesh_desc* desc);
void zcsr_gl_3d_mesh_destroy(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh);

/* Main pass. `begin` binds the linear frame, clears color/depth, and enables
 * depth testing/culling. `draw` uses the frame's view/projection and the
 * mesh's model matrix. `end` restores the 2D-friendly state (blend on, depth
 * and culling off) and leaves the linear frame bound for later 2D draws. */
bool zcsr_gl_3d_begin(zcsr_gl_renderer* renderer, const zcsr_gl_3d_frame* frame);
void zcsr_gl_3d_draw_mesh(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                          const float model[16]);

/* Same draw, with a linear RGB tint multiplied by the mesh base color. */
void zcsr_gl_3d_draw_mesh_tinted(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                                 const float model[16], const float tint[3]);
void zcsr_gl_3d_end(zcsr_gl_renderer* renderer);

/* Shadow pass. Draw the same meshes with this pass active before the main
 * pass. It binds the renderer-owned depth texture and uses the frame's
 * light_view_projection. Returns false when shadows are disabled or the depth
 * target cannot be created. */
bool zcsr_gl_3d_begin_shadow(zcsr_gl_renderer* renderer, const zcsr_gl_3d_frame* frame);
void zcsr_gl_3d_end_shadow(zcsr_gl_renderer* renderer);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_GL_RENDER3D_H */
