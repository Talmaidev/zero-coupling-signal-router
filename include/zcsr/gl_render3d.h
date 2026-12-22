#ifndef ZCSR_GL_RENDER3D_H
#define ZCSR_GL_RENDER3D_H
/* GPU 3D Tier 0 linear pipeline for the OpenGL/GLES renderer.
 *
 * This is the Tier 0 3D path: one depth-correct forward renderer with a
 * directional/orthographic shadow map shared by the light list, mesh upload
 * (plain indexed/array draw, no GPU instancing), a small explicit light list,
 * optional metallic-roughness PBR-lite, linear exposure/grade, and a
 * linear-frame output. It is deliberately small. Native explicit backends
 * (D3D12/VK/Metal) are separate adapter slots and are not implemented here.
 *
 * Contract:
 *   - a mesh is immutable GPU data; create/destroy on the render thread;
 *   - all matrices are column-major (m[column * 4 + row]);
 *   - the 3D pass renders into the renderer's linear frame target, then the
 *     existing present/read_rgba path applies the color pipeline once;
 *   - the carrier consumes the backend-neutral zcsr_linear_space_3d_binding:
 *     view/projection, camera position, shadow, palette and lights all come
 *     from the binding. The GL path never builds a view/projection from
 *     eye/target/up and keeps no second S/P/L definition.
 */
#include "gl_render.h"
#include "zcsr/linear_space/runtime_binding.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t zcsr_gl_3d_mesh; /* 0 = invalid; slot handle */

#define ZCSR_GL_3D_MAX_LIGHTS ZCSR_LINEAR_BINDING_MAX_LIGHTS
#define ZCSR_GL_3D_MAX_LOD 3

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
    /* Optional metallic-roughness direct-light material. pbr=false keeps the
     * Lambert path; pbr=true adds GGX direct specular. */
    bool pbr;
    float metallic;  /* [0,1]; clamped into range on mesh create */
    float roughness; /* [0,1]; <= 0 defaults to 0.5; clamped on mesh create */
    float opacity;  /* [0,1]; <= 0 defaults to opaque 1.0; clamped on mesh create.
                      * Non-finite material values are rejected at mesh create. */
} zcsr_gl_3d_mesh_desc;

/* --- 3D transform / shadow-bias validation ------------------------------
 * The current 3D GL path accepts only model matrices whose upper-left 3x3 is
 * sR: s > 0 uniform scale, R an orthogonal rotation with det +1. Non-uniform,
 * negative or zero scale, shear and singular matrices are rejected at the
 * submit boundary and again at draw time. Relative tolerance is 1e-5. */

/* Raw scale layer: sx, sy, sz must all be finite, > 0 and equal within
 * 1e-5 relative. */
bool zcsr_gl_3d_validate_scale(float sx, float sy, float sz);

/* Model-matrix layer (column-major 4x4, upper-left 3x3 columns c0/c1/c2):
 * all 16 components finite; column lengths > 0 and approximately equal;
 * pairwise orthogonal; det > 0; the normalized R is unit-length, orthogonal
 * and det ≈ +1. The translation entries are checked for finiteness only. */
bool zcsr_gl_3d_validate_model_matrix(const float m[16]);

/* Shadow-bias layer: finite and 0 <= b <= 1. Pure CPU check, no renderer state
 * is read or modified. */
bool zcsr_gl_3d_validate_shadow_bias(float bias);

/* Column-major matrix helpers (m[column * 4 + row], column-vector M·v).
 * mat4_multiply computes out = a * b (so a model transform composes as
 * P·V·M); out may alias a and/or b. */
void zcsr_gl_3d_mat4_identity(float out[16]);
void zcsr_gl_3d_mat4_multiply(float out[16], const float a[16], const float b[16]);

/* Mesh lifetime. `desc` is copied to GPU storage; the caller may release its
 * arrays after this call. Returns 0 when the slot pool is full or the payload
 * is invalid. */
zcsr_gl_3d_mesh zcsr_gl_3d_mesh_create(zcsr_gl_renderer* renderer,
                                       const zcsr_gl_3d_mesh_desc* desc);
void zcsr_gl_3d_mesh_destroy(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh);

/* Main pass. `begin` validates the closed-environment binding, binds the
 * linear frame, clears color/depth, and enables depth testing/culling. An
 * unknown / unimplemented env_id, invalid bias, invalid matrix, or a light
 * kind rejected by the closed environment fails closed: no GL state is
 * modified. `draw` uses the binding's view/projection and the mesh's model
 * matrix. `end` restores the 2D-friendly state (blend on, depth and culling
 * off) and leaves the linear frame bound for later 2D draws. */
bool zcsr_gl_3d_begin(zcsr_gl_renderer* renderer,
                      const zcsr_linear_space_3d_binding* binding);
/* Returns true when the mesh was submitted for draw; false when the matrix
 * is not a valid sR transform, the pass is inactive, or the mesh is invalid.
 * A rejected draw binds nothing, uploads nothing and issues no GL draw. */
bool zcsr_gl_3d_draw_mesh(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                          const float model[16]);

/* Same draw, with a linear RGB tint multiplied by the mesh base color. */
bool zcsr_gl_3d_draw_mesh_tinted(zcsr_gl_renderer* renderer, zcsr_gl_3d_mesh mesh,
                                 const float model[16], const float tint[3]);

/* Same draw with an explicit opacity in [0,1]. The caller owns blend state:
 * the scene layer enables the sorted transparent pass; a standalone caller
 * that wants blending must enable it before this call. */
bool zcsr_gl_3d_draw_mesh_material(zcsr_gl_renderer* renderer,
                                   zcsr_gl_3d_mesh mesh,
                                   const float model[16],
                                   const float tint[3],
                                   float opacity);
void zcsr_gl_3d_end(zcsr_gl_renderer* renderer);

/* Shadow pass. Draw the same meshes with this pass active before the main
 * pass. It binds the renderer-owned depth texture and uses the binding's
 * shadow light_view_projection. Returns false when shadows are disabled, the
 * binding is invalid, or the depth target cannot be created. */
bool zcsr_gl_3d_begin_shadow(zcsr_gl_renderer* renderer,
                             const zcsr_linear_space_3d_binding* binding);
void zcsr_gl_3d_end_shadow(zcsr_gl_renderer* renderer);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_GL_RENDER3D_H */
