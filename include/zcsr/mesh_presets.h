#ifndef ZCSR_MESH_PRESETS_H
#define ZCSR_MESH_PRESETS_H
/* zcsr mesh_presets — pure-CPU, GL-free minimal 3D mesh generation from the
 * UIM basic geometry preset catalog.
 *
 * This module owns no GPU resource, calls no renderer API and allocates no
 * heap memory. The caller supplies the vertex and index storage; the
 * generators fill it and report the exact counts written. It is a
 * zero-coupling contract: it must not include gl_render3d.h, glrender or any
 * other module's header.
 *
 * Kind enumeration and default parameters mirror the UIM catalog
 * (uim_geometry_presets.h) one-to-one; the stable_key text is identical.
 *
 * Coordinate convention: local axes are width -> X, height -> Y, depth -> Z;
 * every shape is centered on the origin. Diameter-bearing shapes
 * (sphere / cylinder / capsule / cone) use width and depth as the X/Z
 * diameters, so rx = width/2, rz = depth/2.
 *
 * Vertex layout:
 *   zcsr_mesh_vertex { px, py, pz, nx, ny, nz, u, v } — eight floats, 32
 *   bytes. This matches the zcsr_gl_3d_vertex 8-float layout declared in
 *   zcsr/gl_render3d.h, so generated vertices can be reinterpreted directly
 *   by the GL 3D path. The module does not include that header and does not
 *   depend on glrender; a convenience helper that fills a
 *   zcsr_gl_3d_mesh_desc would introduce the renderer dependency and is
 *   deliberately not provided here.
 *
 * Geometry semantics (all shapes centered at the origin):
 *   - QUAD: single XY-plane quad, normal +Z, wound counter-clockwise viewed
 *     from +Z. Depth must be 0.
 *   - PLANE: XY-plane grid; radial_segments columns along X, height_segments
 *     rows along Y, normal +Z. Depth must be 0.
 *   - CUBE: six faces, 24 vertices / 36 indices; per-face outward normals,
 *     counter-clockwise outward winding.
 *   - SPHERE: UV ellipsoid with semi-axes rx = width/2, ry = height/2,
 *     rz = depth/2; radial segments revolve around Y, height segments are the
 *     latitude ring divisions.
 *   - CYLINDER: elliptical cross-section (rx, rz) along Y, top and bottom
 *     caps included; height_segments is the vertical side subdivision.
 *   - CAPSULE: total height = height; radius rx = width/2 (rz = depth/2 for
 *     the elliptical cross-section). The straight middle section length is
 *     height - 2*radius; when height < 2*radius the middle length is clamped
 *     to 0 and the shape collapses to a rounded (capsule) body without
 *     producing NaN or reversed faces.
 *   - CONE: elliptical base at Y = -height/2 with apex at Y = +height/2;
 *     base cap included.
 *
 * Validation mirrors UIM: width > 0, height > 0, finite and <= 100000;
 * depth is 0 only for QUAD/PLANE, otherwise > 0 and <= 100000; radial and
 * height segments are in 1..256. Invalid parameters make every entry point
 * fail closed without touching the output storage.
 *
 * For smooth bodies, radial_segments below 3 are clamped internally to 3 so
 * a valid 1- or 2-segment input still emits a closed, non-degenerate mesh.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCSR_MESH_PRESET_MAX_SIZE 100000.0f
#define ZCSR_MESH_PRESET_MAX_SEGMENTS 256u

typedef enum zcsr_mesh_preset_kind {
    ZCSR_MESH_PRESET_QUAD = 0,
    ZCSR_MESH_PRESET_PLANE,
    ZCSR_MESH_PRESET_CUBE,
    ZCSR_MESH_PRESET_SPHERE,
    ZCSR_MESH_PRESET_CYLINDER,
    ZCSR_MESH_PRESET_CAPSULE,
    ZCSR_MESH_PRESET_CONE,
    ZCSR_MESH_PRESET_COUNT
} zcsr_mesh_preset_kind;

typedef struct zcsr_mesh_preset_params {
    float size[3];            /* width (X), height (Y), depth (Z)          */
    uint32_t radial_segments;  /* around Y, for smooth bodies              */
    uint32_t height_segments;  /* latitude / vertical subdivision          */
} zcsr_mesh_preset_params;

/* Eight-float interleaved vertex; ABI-compatible with zcsr_gl_3d_vertex. */
typedef struct zcsr_mesh_vertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
} zcsr_mesh_vertex;

/* Number of built-in presets (ZCSR_MESH_PRESET_COUNT). */
size_t zcsr_mesh_preset_count(void);

/* Stable catalog key for the kind, e.g. "geometry.quad". Returns NULL for
 * an out-of-range kind. The text is identical to the UIM catalog. */
const char* zcsr_mesh_preset_stable_key(zcsr_mesh_preset_kind kind);

/* Copy the default parameters for the kind. Returns false on an invalid
 * kind and leaves out_params untouched. */
bool zcsr_mesh_preset_defaults(zcsr_mesh_preset_kind kind,
                                zcsr_mesh_preset_params* out_params);

/* Validate a parameter block against the catalog rules. Returns true only
 * for an in-range kind and a fully valid parameter block; does not modify the
 * input. */
bool zcsr_mesh_preset_validate(zcsr_mesh_preset_kind kind,
                                const zcsr_mesh_preset_params* params);

/* Report the vertex and index counts a successful generate would write for
 * these parameters. Counts follow the same internal segment clamping as
 * generate. Returns false (and leaves the outputs untouched) on invalid
 * parameters or NULL out pointers. */
bool zcsr_mesh_preset_counts(zcsr_mesh_preset_kind kind,
                             const zcsr_mesh_preset_params* params,
                             uint32_t* out_vcount,
                             uint32_t* out_icount);

/* Generate the mesh into caller-provided storage.
 *
 * verts / indices are caller-owned; the function allocates nothing. On
 * success it writes out_vcount / out_icount and fills exactly that many
 * entries. On invalid parameters, NULL required output, or capacity below
 * the required counts, it returns false and writes nothing past the
 * capacity; output counts are left untouched.
 */
bool zcsr_mesh_preset_generate(zcsr_mesh_preset_kind kind,
                               const zcsr_mesh_preset_params* params,
                               zcsr_mesh_vertex* verts,
                               uint32_t vcap,
                               uint32_t* indices,
                               uint32_t icap,
                               uint32_t* out_vcount,
                               uint32_t* out_icount);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_MESH_PRESETS_H */
