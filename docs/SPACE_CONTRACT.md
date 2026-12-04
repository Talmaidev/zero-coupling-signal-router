# SPACE_CONTRACT.md — projection spaces, not camera parameters

This document is the canonical vocabulary for projection spaces in ZCSR.
It separates a **projection space** from a **camera parameter**, from a
**GPU carrier**, and from a **render path**. The engine ships projection math
for the algebraic classes below. It also ships a separate GL/GLES Tier 0
depth-correct 3D baseline (`zcsr/gl_render3d.h`). The `zcsr_space` registry
below describes the always-on scene path; the baseline is an independent render
path and is not registered as a `zcsr_space` carrier.

## 1. Algebraic classes

| id | algebra | what it preserves | CPU math / camera | GPU carrier | implementation status |
|---|---|---|---|---|---|
| `2d_ortho` | similarity (uniform scale + translation) | angles, length ratios | `zcsr_camera`, explicit `height_shear = 0` case; `world_to_px`, `px_to_world`, `world_to_px_size` | path A screen-space quad; `zcsr_sprite_draw` maps on CPU; no camera uniform | shipped; 2D formula case |
| `2_5d_shear` | affine; similarity on ground `z=0`, linear lift off-plane | parallelism, ground metric | `zcsr_camera`, explicit `height_shear != 0` case; same three entries | Light2D geometry shader with `u_k`; sprite path also maps on CPU | shipped; 2.5D formula case |
| `3d_ortho` | rank-2 parallel projection (eye at infinity) | parallelism; ground metric is compressed by view pitch | `zcsr_scene_camera`; `world_to_px`, `px_to_world` (ground/plane), `world_to_px_size` | path A projected screen quad; path B converts to the Light2D shear shader (yaw=0/roll=0, approximate depth); no dedicated 3D shader in the scene path | math + `scene_render` projected-quad path + editor authoring; separate `gl_render3d` + `gl_render3d_scene` baseline; no depth-correct raster in `zcsr_scene` |
| `perspective` | central projection (finite eye) | cross-ratio, not length ratios | `zcsr_camera3d`; `world_to_px`, `px_to_world` (ground), `billboard` size; forward depth available | no scene shader; CPU point/billboard feeds path A screen quads | CPU point/billboard projection + separate `gl_render3d` + `gl_render3d_scene` baseline; `zcsr_scene` is not a perspective scene |

These classes are not values of one formula. `zcsr_camera` implements the first
two as **two explicit formula cases**: a similarity for 2D and an affine
height-shear for 2.5D. They share the module and the parameter block, not a
formula and not a GPU carrier; `k = 0` is the exact boundary between the cases,
not the definition of the 2D case. `zcsr_scene_camera` and `zcsr_camera3d` are
separate modules with different algebras.

The four classes are also four **render-environment identities**: each
environment owns its projection plus the shadow/palette/light formulas that are
valid only in that environment. There is no public selector that combines a
projection from one class with a subsystem from another; the closed environment
is the unit of selection. The complete definition is
`docs/LINEAR_SPACE_ARCHITECTURE.md`.

**2D and 2.5D are independent linear-space computations with independent
carriers.** 2D sprites are mapped by the CPU and submitted as screen-space path
A quads; the 2D shader has no camera uniform. 2.5D Light2D geometry uses the
geometry shader with `u_k`. Do not infer the same render path from the same
`zcsr_camera` module. The full formulas and ownership map are in
`docs/CAMERA_ARCHITECTURE.md`.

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

`include/zcsr/space.h` is the declaration: `zcsr_space_bundle` (id, status,
`cpu_map`, `z_semantics`, `gpu_source_id`, `invariant_set_id`, `needs`),
`zcsr_space_host` (depth attachment, depth sort, clip planes, carrier bits) and
`zcsr_space_can_attach`. This document states semantics; the header states the C
shape. The field list is not repeated here on purpose — a second copy of a
declaration is the drift this file exists to prevent.

`modules/space/space.c` carries the read-only table and the refusal predicate
(fixed order: status, then depth, then depth sort, then clip, then carrier). Every `cpu_map`
slot is still NULL: the type landed before the adapters, and
`tests/test_space_attach.c` pins that so the table cannot claim otherwise.

`px_to_world` must be read together with `z_semantics`: with `GROUND` it
resolves `y=0`; with `PLANE` it uses `plane_z`; with `DEPTH` only the forward
distance is known, so world `x/y/z` cannot be recovered from pixels alone. A
space that supports ground and plane inverse sets both bits; it does not
pretend one inverse is valid for every height.

`invariant_set_id` is a test registry key, not a function pointer. Assertions
live in tests and look up the id; the shipping product does not link test code.
A missing or unregistered id fails the test gate, not the runtime.

`gpu_source_id` is a build-generated shader module id, not GLSL source text.
Shader text does not travel in the bundle. The intended end state is a per-space
CMake gate (`ZCSR_SPACE_ENABLE_<id>`) so that a disabled carrier is absent and a
host that needs it fails closed instead of using a fallback shader. That gate
does not exist yet: `host->carriers` is a bitmap the caller fills in to say which
carriers it claims to have compiled, and the module compiles none itself.

The projection formula itself (forward/inverse arithmetic) is owned by a
separate contract, `docs/PROJECTION_SOURCE_CONTRACT.md`; a space bundle carries
ids and invariants only, never formula text.

`pipeline_needs` is three bit fields, named exactly as in `include/zcsr/space.h`:

- `depth`: the path must have a depth attachment and per-fragment depth.
- `depth_sort`: the path must order fragments or instances by depth; painter
  order is not admissible.
- `clip`: the path must clip against the frustum or a depth range; hard screen
  clip is not admissible.

A host that cannot satisfy `needs` must reject the bundle and keep the current
space. It must not load the bundle and silently draw in the wrong space.

### Status decides admissibility before `needs` does

`status` answers "what can a render path do with this space"; it is a separate
axis from whether the `cpu_map` adapters are wired.

- `SHIPPED`: a shipped render path draws this space today (`2d_ortho`,
  `2_5d_shear`). Their `cpu_map` slots are still `NULL`: shipping the path and
  wiring the adapter table are different facts.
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

## 3. What the current repository actually provides

The table describes `zcsr_scene` and the `zcsr_space` registry. The separate
`gl_render3d` Tier 0 linear pipeline consumes camera matrices and owns a depth
frame, a directional shadow map, a bounded directional/point/spot light list,
linear exposure/grade, optional metallic-roughness PBR-lite, and a tested
sRGB/linear 3D texture gate. Its `gl_render3d_scene` layer adds caller-owned
instances, per-instance tint, opacity with a sorted transparent pass, up to
three distance LOD meshes, and AABB culling for the main and shadow passes. It
does not register a space bundle and is not a perspective scene.

| space | CPU map | GPU carrier | pipeline needs declared | scene rendering |
|---|---|---|---|---|
| `2d_ortho` | `zcsr_camera` k=0; ground inverse only | path A screen-space quad; sprite maps on CPU; no camera uniform | no depth; painter order | 2D sprite path (`zcsr_sprite_draw`) |
| `2_5d_shear` | `zcsr_camera` k!=0; ground inverse only | Light2D geometry shader with `u_k`; sprite maps on CPU | no depth; painter order | 2.5D path |
| `3d_ortho` | `zcsr_scene_camera`; ground and plane inverse | path A projected screen quad; path B converts to Light2D shear shader, yaw=0/roll=0, depth approximated; no dedicated 3D shader in the scene path | depth + depth sort | projected-quad path; no depth-correct raster in `zcsr_scene`; separate `gl_render3d` + `gl_render3d_scene` 3D linear pipeline |
| `perspective` | `zcsr_camera3d`; ground inverse and forward depth; billboard size | no scene shader; CPU point/billboard feeds path A screen quads | depth + depth sort | no in `zcsr_scene`; CPU point/billboard utility; separate `gl_render3d` + `gl_render3d_scene` 3D linear pipeline |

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

The `zcsr_scene` 3D orthographic and perspective classes remain draft/utility
spaces: the registered scene path has no depth attachment, depth sort, or pixel
gate for them. The separate `gl_render3d` Tier 0 linear pipeline has those
attachments, explicit linear lights, exposure/grade, and a tested cube/shadow
and sRGB/linear texture gate, but it is not a `zcsr_space` carrier and does not
upgrade these registry statuses. Do not cite this document as evidence that the
registered `zcsr_scene` path implements those rasterizers.
