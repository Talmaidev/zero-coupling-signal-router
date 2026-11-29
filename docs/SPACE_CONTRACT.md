# SPACE_CONTRACT.md — projection spaces, not camera parameters

This document is the canonical vocabulary for projection spaces in ZCSR.
It separates a **projection space** from a **camera parameter**, from a
**GPU carrier**, and from a **render path**. The engine currently ships
projection math for four algebraic classes; it does not ship a depth-correct
rasterizer for the 3D classes.

## 1. Four algebraic classes

| id | algebra | what it preserves | CPU math / camera | GPU carrier | implementation status |
|---|---|---|---|---|---|
| `2d_ortho` | similarity (uniform scale + translation) | angles, length ratios | `zcsr_camera`, `height_shear = 0`; `world_to_px`, `px_to_world`, `world_to_px_size` | path A screen-space quad; `zcsr_sprite_draw` maps on CPU; no camera uniform | shipped as the `k=0` degeneration of the 2.5D camera math |
| `2_5d_shear` | affine; similarity on ground `z=0`, linear lift off-plane | parallelism, ground metric | `zcsr_camera`, `height_shear != 0`; same three entries | Light2D geometry shader with `u_k`; sprite path also maps on CPU | shipped; used by the 2.5D path |
| `3d_ortho` | rank-2 parallel projection (eye at infinity) | parallelism; ground metric is compressed by view pitch | `zcsr_scene_camera`; `world_to_px`, `px_to_world` (ground/plane), `world_to_px_size` | path A projected screen quad; path B converts to the Light2D shear shader (yaw=0/roll=0, approximate depth); no dedicated 3D shader | math + `scene_render` projected-quad path + editor authoring; no depth-correct rasterizer |
| `perspective` | central projection (finite eye) | cross-ratio, not length ratios | `zcsr_camera3d`; `world_to_px`, `px_to_world` (ground), `billboard` size; forward depth available | no scene shader; CPU point/billboard feeds path A screen quads | CPU point/billboard projection only; no depth-correct rasterizer |

The four classes are not four values of one formula. `zcsr_camera` covers the
first two because `height_shear = 0` degenerates the shear to a similarity; that
is a deliberate parameter degeneracy, not a claim that 2D and 2.5D are separate
modules. `zcsr_scene_camera` and `zcsr_camera3d` are separate modules with
different algebras.

**2D and 2.5D share CPU camera math, not a GPU carrier.** 2D sprites are mapped
by the CPU and submitted as screen-space path A quads; the 2D shader has no
camera uniform. 2.5D Light2D geometry uses the shared shader with `u_k`. Do not
infer the same render path from the same `zcsr_camera` module.

## 2. Space vs camera vs renderer

- **camera math** answers “where does this world point land on screen?” It does
  not own GL state, attachments, sorting, or clipping.
- **projection space** is a bundle: the CPU map, the GPU carrier id, the
  invariants asserted by tests, and the pipeline requirements the renderer must
  satisfy. A camera header alone is not a space.
- **GPU carrier** is the shader/program that implements a space on the GPU. A
  space whose CPU map runs before submission (2D sprites, `scene_render`'s
  projected quads) may have no camera-aware GPU carrier; that is a property of
  the carrier, not evidence that the space has no renderer.
- **render path** consumes a space and owns the attachments and ordering. A
  space that requires depth cannot be attached to the painter-order 2D path.

The proposed bundle shape is **not present as a C type in this tree**; the names
below are the target contract names, not claims about an existing header.

```c
typedef enum zcsr_space_z_semantics {
    ZCSR_SPACE_Z_GROUND = 1u << 0, /* px_to_world resolves the y=0 ground plane */
    ZCSR_SPACE_Z_PLANE  = 1u << 1, /* px_to_world needs caller-supplied plane_z */
    ZCSR_SPACE_Z_DEPTH  = 1u << 2  /* forward depth is known; world z is not recoverable */
} zcsr_space_z_semantics;

typedef bool (*zcsr_space_world_to_px_fn)(
    const void *space, float wx, float wy, float wz,
    float *out_px, float *out_py);
typedef bool (*zcsr_space_px_to_world_fn)(
    const void *space, float px, float py, float plane_z,
    float *out_wx, float *out_wy, float *out_wz);
typedef bool (*zcsr_space_world_to_px_size_fn)(
    const void *space, float wx, float wy, float wz,
    float *out_sx, float *out_sy);

typedef struct zcsr_space_cpu_map {
    zcsr_space_world_to_px_fn    world_to_px;
    zcsr_space_px_to_world_fn    px_to_world;
    zcsr_space_world_to_px_size_fn world_to_px_size;
} zcsr_space_cpu_map;

typedef struct zcsr_space_bundle {
    const char *id;                    /* stable space id */
    zcsr_space_status status;          /* shipped / draft / unsupported */
    zcsr_space_cpu_map cpu_map;        /* three entries; one map is not enough */
    zcsr_space_z_semantics z_semantics; /* bitmask: ground / plane / depth */
    const char *gpu_source_id;         /* shader module id, not GLSL text; NULL = no camera-aware carrier */
    const char *invariant_set_id;      /* test-side registry key; no test code in the product */
    zcsr_space_pipeline_needs needs;   /* depth, sort, clip policy */
} zcsr_space_bundle;
```

`px_to_world` must be read together with `z_semantics`: with `GROUND` it
resolves `y=0`; with `PLANE` it uses `plane_z`; with `DEPTH` only the forward
distance is known, so world `x/y/z` cannot be recovered from pixels alone. A
space that supports ground and plane inverse sets both bits; it does not
pretend one inverse is valid for every height.

`invariant_set_id` is a test registry key, not a function pointer. Assertions
live in tests and look up the id; the shipping product does not link test code.
A missing or unregistered id fails the test gate, not the runtime.

`gpu_source_id` is a build-generated shader module id, not GLSL source text.
Shader text does not travel in the bundle. A carrier is compiled only when its
`ZCSR_SPACE_ENABLE_<id>` CMake gate is ON; a disabled carrier is absent, and a
host that needs it must fail closed rather than silently using a fallback shader.

The projection formula itself (forward/inverse arithmetic) is owned by a
separate contract, `docs/PROJECTION_SOURCE_CONTRACT.md`; a space bundle carries
ids and invariants only, never formula text.

`pipeline_needs` contains at least:

- `needs_depth`: the path must have a depth attachment and per-fragment depth.
- `sort_policy`: `painter`, `stable_key`, or `depth`.
- `clip_policy`: `hard_screen`, `frustum`, or `depth_range`.

A host that cannot satisfy `needs` must reject the bundle and keep the current
space. It must not load the bundle and silently draw in the wrong space.

## 3. What the current repository actually provides

| space | CPU map | GPU carrier | pipeline needs declared | scene rendering |
|---|---|---|---|---|
| `2d_ortho` | `zcsr_camera` k=0; ground inverse only | path A screen-space quad; sprite maps on CPU; no camera uniform | no depth; painter order | 2D sprite path (`zcsr_sprite_draw`) |
| `2_5d_shear` | `zcsr_camera` k!=0; ground inverse only | Light2D geometry shader with `u_k`; sprite maps on CPU | no depth; painter order | 2.5D path |
| `3d_ortho` | `zcsr_scene_camera`; ground and plane inverse | path A projected screen quad; path B converts to Light2D shear shader, yaw=0/roll=0, depth approximated; no dedicated 3D shader | not declared | projected-quad path; no depth-correct raster |
| `perspective` | `zcsr_camera3d`; ground inverse and forward depth; billboard size | no scene shader; CPU point/billboard feeds path A screen quads | not declared | no; CPU projection utility |

`zcsr_camera3d` must be described as **point/billboard perspective projection**,
not as a perspective scene. It has no per-fragment depth, no ground-texture
vanishing-point correction, and no interpenetration handling.

`zcsr_scene_camera` is the 3D orthographic CPU map used by the editor authoring
view and by `scene_render`'s projected-quad path. Its Light2D submit bridge is
an adapter, not a second projection: it accepts only yaw=0/roll=0, pitch in
(0,90], and approximates depth foreshortening with one isotropic PPU.

## 4. Default 2.5D core and alternate spaces

`RENDER2D_CONTRACT.md` §14.2 freezes the **default 2.5D space** used by the
shipped 2D/2.5D render paths: `zcsr_camera`, PPU, `height_shear`, and the GL
viewport. That freeze is not a ban on other spaces. An alternate space may be
loaded only as a bundle with its own `gpu_source_id` and `pipeline_needs`, and
the host must fail closed when the renderer cannot satisfy those needs.

The 3D orthographic and perspective classes remain draft/utility spaces until a
depth attachment, sort policy, and pixel gate exist for them. Do not cite this
document as evidence that those rasterizers are implemented.
