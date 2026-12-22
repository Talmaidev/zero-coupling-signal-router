# SPACE_CONTRACT.md — projection spaces, not camera parameters

This document is the canonical vocabulary for projection spaces in ZCSR.
It separates a **projection space** from a **camera parameter**, from a
**GPU carrier**, and from a **render path**. The engine provides projection math
for the algebraic classes below. It also provides a separate GL/GLES Tier 0
depth-correct 3D baseline (`zcsr/gl_render3d.h`). The `zcsr_space` registry
below describes the always-on scene path; the baseline is an independent render
path and is not registered as a `zcsr_space` carrier.

## 1. Algebraic classes

| id | space enum | algebra | what it preserves | CPU math / camera | GPU carrier | implementation status |
|---|---|---|---|---|---|---|
| `2d_ortho` | `ZCSR_SPACE_2D_ORTHO` | similarity (uniform scale + translation) | angles, length ratios | `zcsr_camera_2d` (`world_to_px`, `px_to_world`, `world_to_px_size`, own View) | path A screen-space quad; `zcsr_sprite_draw` maps on CPU. Light2D geo 2D carrier (`glrender_l2d_geo.c`, 2D 3 programs) consumes the 2D View uniforms `u_cam / u_ppu / u_view`; 2D programs do not declare `u_k` | shipped; 2D formula case |
| `2_5d_shear` | `ZCSR_SPACE_2_5D_SHEAR` | affine; similarity on ground `z=0`, linear lift off-plane | parallelism, ground metric | `zcsr_camera_2_5d` (own View, known-height and ground inverse) | Light2D geometry shader with `u_k`; sprite path also maps on CPU | shipped; 2.5D formula case |
| `3d_ortho` | `ZCSR_SPACE_3D_ORTHO` | rank-2 parallel projection (eye at infinity) | parallelism; ground metric is compressed by view pitch | `zcsr_camera_3d_ortho` (own View, ground/plane inverse) | path A projected screen quad; path B converts to the Light2D shear shader (yaw=0/roll=0, approximate depth); no dedicated 3D shader in the scene path | math + `scene_render` projected-quad path + editor authoring; separate `gl_render3d` + `gl_render3d_scene` baseline; no depth-correct raster in `zcsr_scene` |
| `perspective` | `ZCSR_SPACE_PERSPECTIVE` | central projection (finite eye) | cross-ratio, not length ratios | `zcsr_camera_3d_persp` (own View, look_at, ground/plane inverse, billboard) | no scene shader; CPU point/billboard feeds path A screen quads | CPU point/billboard projection + separate `gl_render3d` + `gl_render3d_scene` baseline; `zcsr_scene` is not a perspective scene |

These classes are not values of one formula. The four strong-typed cameras
`zcsr_camera_2d` / `zcsr_camera_2_5d`, `zcsr_camera_3d_ortho`, and
`zcsr_camera_3d_persp` each own their complete computation and View; there is no
shared base struct, no shared parameter-block branch, and no hand-written second
projection copy. The 2D/2.5D CPU forward and GLSL fragments come from each camera's
independent generation source and generated products (see
`docs/PROJECTION_SOURCE_CONTRACT.md`).
There is no generic camera, scene camera, or compatibility perspective camera
shell; the four strong-typed cameras above are the only projections. The closed environment
coordinator `zcsr_linear_space_select` selects one environment plus one carrier slot
(GL implemented; Vulkan/D3D12/Metal are `DEFERRED` contract slots with no adapter code;
state words follow `docs/API_REFERENCE.md`).

The four classes are also four **render-environment identities**: each
environment owns its projection plus the shadow/palette/light formulas that are
valid only in that environment. There is no public selector that combines a
projection from one class with a subsystem from another; the closed environment
is the unit of selection. The complete definition is
`docs/LINEAR_SPACE_ARCHITECTURE.md`.

**2D and 2.5D are independent linear-space computations with independent
carriers.** 2D sprites are mapped by the CPU and submitted as screen-space path
A quads; that CPU sprite path carries no camera uniform. The Light2D geo 2D
carrier (2D 3 programs) instead consumes the 2D View uniforms `u_cam / u_ppu /
u_view` and declares no `u_k`; the 2.5D geo carrier additionally declares `u_k`.
Do not infer the same render path from the same camera module. The full formulas
and ownership map are in `docs/CAMERA_ARCHITECTURE.md`.

## 2. Space vs camera vs renderer

- **camera math** answers “where does this world point land on screen?” It does
  not own GL state, attachments, sorting, or clipping.
- **projection space** is a bundle: the CPU map, the GPU carrier id, the
  invariants declared for the space, and the pipeline requirements the renderer must
  satisfy. A camera header alone is not a space.
- **GPU carrier** is the shader/program that implements a space on the GPU. A
  space whose CPU map runs before submission (2D sprites, `scene_render`'s
  projected quads) may have no camera-aware GPU carrier; that is a property of
  the carrier and does not mean the space lacks a renderer.
- **render path** consumes a space and owns the attachments and ordering. A
  space that requires depth cannot be attached to the painter-order 2D path.

`include/zcsr/space.h` is the declaration: `zcsr_space_bundle` (id, status,
`cpu_map`, `z_semantics`, `gpu_source_id`, `invariant_set_id`, `needs`),
`zcsr_space_host` (depth attachment, depth sort, clip planes, carrier bits) and
`zcsr_space_can_attach`. This document states semantics; the header states the C
shape. The field list is not repeated here; duplicating a declaration is the drift
this contract exists to prevent.

`modules/space/space.c` carries the read-only table and the refusal predicate
(fixed order: status, then depth, then depth sort, then clip, then carrier). Every
`cpu_map` slot is NULL; the table does not register an adapter.

`px_to_world` must be read together with `z_semantics`: with `GROUND` it
resolves `y=0`; with `PLANE` it uses `plane_z`; with `DEPTH` only the forward
distance is known, so world `x/y/z` cannot be recovered from pixels alone. A
space that supports ground and plane inverse sets both bits; it does not
pretend one inverse is valid for every height.

`invariant_set_id` is a registry key identifying the space's invariant set, not a
function pointer. The runtime does not dereference the id; a missing or
unregistered id fails the attachment gate, not the runtime.

`gpu_source_id` is a build-generated shader module id, not GLSL source text.
Shader text does not travel in the bundle. The per-space CMake gate
(`ZCSR_SPACE_ENABLE_<id>`) is intended, not present; a disabled carrier is
currently absent by source layout, and a
host that needs it fails closed instead of using a fallback shader. The
bundle compiles no carrier modules itself: `host->carriers` is a bitmap the
caller fills in to declare which carriers it has compiled.

The projection formula itself (forward/inverse arithmetic) is owned by a
separate contract, `docs/PROJECTION_SOURCE_CONTRACT.md`; a space bundle carries
ids and invariants only, never formula text.

`pipeline_needs` is three bit fields, named exactly as in `include/zcsr/space.h`:

- `depth`: the path must have a depth attachment and per-fragment depth.
- `depth_sort`: the path must order fragments or instances by depth; painter
  order is not admissible.
- `clip`: the path must clip against the frustum or a depth range; hard screen
  clip is not admissible.

A host that cannot satisfy `needs` must reject the bundle and keep the attached
space. It must not load the bundle and silently draw in the wrong space.

### Status decides admissibility before `needs` does

`status` answers "what can a render path do with this space"; it is a separate
axis from whether the `cpu_map` adapters are attached.

- `SHIPPED`: a render path draws this space (`2d_ortho`,
  `2_5d_shear`). Their `cpu_map` slots are `NULL`: having a render path and
  populating the adapter table are distinct facts.
- `MATH_ONLY`: the CPU math exists, and the registered scene path has no
  depth-correct raster for it. It is usable through CPU projection or
  billboards, not as a `zcsr_scene` raster. The separate `gl_render3d` baseline
  is not registered here and does not change this status.
- `DECLARED`: only the name exists. `zcsr_space_can_attach` refuses it with
  `"space is declared, not implemented"`, whatever the host can do.

`zcsr_space_can_attach` returning `ok` means: the bundle is not `DECLARED` and
the host satisfies every declared need. It does not mean that a render path will
adopt this space; adoption is decided by the caller, and the predicate answers
preconditions only.

## 3. Registry scope and the Tier 0 baseline

The table describes `zcsr_scene` and the `zcsr_space` registry. The separate
`gl_render3d` Tier 0 linear pipeline consumes the neutral 3D runtime binding
and owns a depth frame, a directional shadow map, a bounded
directional/point/spot light list, linear exposure/grade, optional
metallic-roughness PBR-lite, and an sRGB/linear 3D texture gate. Its
`gl_render3d_scene` layer adds caller-owned instances, per-instance tint,
opacity with a sorted transparent pass, up to three distance LOD meshes, and
AABB culling for the main and shadow passes. It does not register a space bundle
and is not a perspective scene.

| space | space enum | CPU map | GPU carrier | pipeline needs declared | scene rendering |
|---|---|---|---|---|---|
| `2d_ortho` | `ZCSR_SPACE_2D_ORTHO` | `zcsr_camera_2d`; ground inverse only | path A screen-space quad; sprite maps on CPU; Light2D geo 2D carrier consumes the 2D View uniforms (`u_cam / u_ppu / u_view`), 2D programs declare no `u_k` | no depth; painter order | 2D sprite path (`zcsr_sprite_draw`) |
| `2_5d_shear` | `ZCSR_SPACE_2_5D_SHEAR` | `zcsr_camera_2_5d`; known-height/ground inverse | Light2D geometry shader with `u_k`; sprite maps on CPU | no depth; painter order | 2.5D path |
| `3d_ortho` | `ZCSR_SPACE_3D_ORTHO` | `zcsr_camera_3d_ortho`; ground and plane inverse | path A projected screen quad; path B converts to Light2D shear shader, yaw=0/roll=0, depth approximated; no dedicated 3D shader in the scene path | depth + depth sort | projected-quad path; no depth-correct raster in `zcsr_scene`; separate `gl_render3d` + `gl_render3d_scene` 3D linear pipeline |
| `perspective` | `ZCSR_SPACE_PERSPECTIVE` | `zcsr_camera_3d_persp`; ground/plane inverse, forward depth, billboard size | no scene shader; CPU point/billboard feeds path A screen quads | depth + depth sort | no in `zcsr_scene`; CPU point/billboard utility; separate `gl_render3d` + `gl_render3d_scene` 3D linear pipeline |

`zcsr_camera_3d_persp` is the perspective camera: central projection with
perspective division, near/far clip, and a billboard size query. It has no
per-fragment depth, no ground-texture vanishing-point correction, and no
interpenetration handling.

`zcsr_camera_3d_ortho` is the 3D orthographic CPU map used by the editor
authoring view and by `scene_render`'s projected-quad path. Its Light2D submit
bridge is an adapter, not a second projection: it accepts only yaw=0/roll=0,
pitch in (0,90], and approximates depth foreshortening with one isotropic PPU.

## 4. Default 2.5D core and alternate spaces

`RENDER2D_CONTRACT.md` §14.2 freezes the **default 2.5D space** used by the
2D/2.5D render paths: `zcsr_camera_2_5d`, PPU, `height_shear`, and the
GL viewport. That freeze is not a ban on other spaces. An alternate space may be
loaded only as a bundle with its own `gpu_source_id` and `pipeline_needs`, and
the host must fail closed when the renderer cannot satisfy those needs.

The `zcsr_scene` 3D orthographic and perspective classes are utility
spaces: the registered scene path has no depth attachment, depth sort, or pixel
gate for them. The separate `gl_render3d` Tier 0 linear pipeline has those
attachments, explicit linear lights, exposure/grade, and a cube/shadow
and sRGB/linear texture gate, but it is not a `zcsr_space` carrier and does not
upgrade these registry statuses. The registered `zcsr_scene` path does not
implement those rasterizers.
