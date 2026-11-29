# SPACE_CONTRACT.md — projection spaces, not camera parameters

This document is the canonical vocabulary for projection spaces in ZCSR.
It separates a **projection space** from a **camera parameter** and from a
**render path**. The engine currently ships projection math for four algebraic
classes; it does not ship a depth-correct rasterizer for the 3D classes.

## 1. Four algebraic classes

| id | algebra | what it preserves | current module | implementation status |
|---|---|---|---|---|
| `2d_ortho` | similarity (uniform scale + translation) | angles, length ratios | `zcsr_camera` with `height_shear = 0` | shipped as the `k=0` degeneration of the same 2.5D camera path |
| `2_5d_shear` | affine; similarity on ground `z=0`, linear lift off-plane | parallelism, ground metric | `zcsr_camera` with `height_shear != 0` | shipped; used by the 2.5D path |
| `3d_ortho` | rank-2 parallel projection (eye at infinity) | parallelism; ground metric is compressed by view pitch | `zcsr_scene_camera` with yaw/pitch/roll and `ortho_size` | math + `scene_render` projected-quad path + editor authoring; the Light2D submit bridge accepts only yaw=0/roll=0 and approximates depth foreshortening; no depth-correct scene rasterizer |
| `perspective` | central projection (finite eye) | cross-ratio, not length ratios | `zcsr_camera3d` | CPU point/billboard projection only; no depth-correct scene rasterizer |

The four classes are not four values of one formula. `zcsr_camera` covers the
first two because `height_shear = 0` degenerates the shear to a similarity; that
is a deliberate parameter degeneracy, not a claim that 2D and 2.5D are separate
modules. `zcsr_scene_camera` and `zcsr_camera3d` are separate modules with
different algebras.

## 2. Space vs camera vs renderer

- **camera math** answers “where does this world point land on screen?” It does
  not own GL state, attachments, sorting, or clipping.
- **projection space** is a bundle: the CPU mapping, the GPU shader source, the
  invariants asserted by tests, and the pipeline requirements the renderer must
  satisfy. A camera header alone is not a space.
- **render path** consumes a space and owns the attachments and ordering. A
  space that requires depth cannot be attached to the painter-order 2D path.

The proposed bundle shape is **not present as a C type in this tree**; the names
below are the target contract names, not claims about an existing header.

```c
typedef struct zcsr_space_bundle {
    const char *id;                 /* stable space id */
    zcsr_space_status status;       /* shipped / draft / unsupported */
    zcsr_space_cpu_map cpu_map;     /* world point -> screen point */
    const char *gpu_source;         /* GLSL source or shader module id */
    zcsr_space_invariants invariants; /* assertions run by the pixel gate */
    zcsr_space_pipeline_needs needs;  /* depth, sort, clip policy */
} zcsr_space_bundle;
```

`pipeline_needs` contains at least:

- `needs_depth`: the path must have a depth attachment and per-fragment depth.
- `sort_policy`: `painter`, `stable_key`, or `depth`.
- `clip_policy`: `hard_screen`, `frustum`, or `depth_range`.

A host that cannot satisfy `needs` must reject the bundle and keep the current
space. It must not load the bundle and silently draw in the wrong space.

## 3. What the current repository actually provides

| space | CPU math | GPU shader bundled with the space | pipeline needs declared | scene rendering |
|---|---|---|---|---|
| `2d_ortho` | yes (`zcsr_camera`) | no camera uniform in the shader; `zcsr_sprite_draw` maps world points to screen-space quads before path A | no depth; painter order | yes, 2D sprite path (`zcsr_sprite_draw`) |
| `2_5d_shear` | yes (`zcsr_camera`) | same sprite map; Light2D uses the shared 2.5D geometry shader | no depth; painter order | yes, 2.5D path |
| `3d_ortho` | yes (`zcsr_scene_camera`) | no separate 3D ortho shader; `scene_render` submits already-projected quads | not declared | projected-quad path; no depth-correct raster |
| `perspective` | yes, point/billboard only (`zcsr_camera3d`) | no perspective scene shader | not declared | no; CPU projection utility |

`zcsr_camera3d` must be described as **point/billboard perspective projection**,
not as a perspective scene. It has no per-fragment depth, no ground-texture
vanishing-point correction, and no interpenetration handling.

## 4. Default 2.5D core and alternate spaces

`RENDER2D_CONTRACT.md` §14.2 freezes the **default 2.5D space** used by the
shipped 2D/2.5D render paths: `zcsr_camera`, PPU, `height_shear`, and the GL
viewport. That freeze is not a ban on other spaces. An alternate space may be
loaded only as a bundle with its own `gpu_source` and `pipeline_needs`, and the
host must fail closed when the renderer cannot satisfy those needs.

The 3D orthographic and perspective classes remain draft/utility spaces until a
depth attachment, sort policy, and pixel gate exist for them. Do not cite this
document as evidence that those rasterizers are implemented.
