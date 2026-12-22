# ZCSR Decisions

The `Ruling N` labels in glrender comments are shorthand for the constraints
below. They are recorded here so every reference resolves; the current code and
public contract headers remain the authority.

## Ruling 1 — Instanced selection pass 1

The select traversal classifies instances once and writes the culling bitmap
plus the 4-byte index array. It also accumulates the scanned-instance count.
There is no separate classification pass.

## Ruling 2 — Cull gate

Dead, offscreen and alpha-zero instances are classified inside the existing
select traversal. The viewport threshold has one macro definition, the branch is
unlikely, and the hot path carries no per-frame bool switch. Classification
counters are diagnostics only.

## Ruling 3 — Selection index pass 2

Pass 2 walks only the 4-byte index array produced by pass 1. It does not
re-scan the 168-byte instance records. `stat_inst_touch_bytes` reports the
index bytes walked.

## Ruling 4 — Selection staging

Retained instances are copied into one gathered upload chunk, so the source
records do not need to be consecutive. `stat_inst_upload_bytes` reports the
record bytes gathered. The COMPACT tier uses its own 36-byte staging array.

## Ruling 5 — Tier axes are compile-time

Layout, color and persistent-ring choices are selected at compile or assembly
time. The hot path carries no per-frame bool argument for those axes.

## Ruling 6 — Instance layout tier

The layout tier is a closed compile-time choice: FULL, POS_UV or COMPACT.
It fixes the per-instance stride and attribute table. POS_UV compiles only
center, size and UV. COMPACT uses the 36-byte packed record. The axis is
resolved once in `modules/glrender/glrender_layout.h`; VAO, upload, cull and
draw code reads capability flags (`ZCSR_LAYOUT_HAS_PLAIN`, `..._HAS_GENERIC_ENTRY`,
`..._USES_PACKED_ATTR`, `..._IS_POS_UV`), not the numeric tier value.

## Ruling 7 — Sort stage

The instance sort uses a 4-byte key plus a 4-byte index order, runs on the CPU,
and does not allocate heap memory. The resulting permutation is applied in
place; the caller-provided scratch is only a staging area.

## Ruling 8 — Color pipeline tier

The color tier is a closed compile-time choice. LINEAR_HDR assembles the HSV,
OKLab, recolor, ramp, glow, chroma, emissive and rim stages. DIRECT_SRGB
compiles a slim fragment with none of those optional stages. There is no
per-frame stage switch.

## Ruling 9 — Optional persistent ring

The persistent-mapped ring is opt-in and capability-probed at init. Its
mapping state is not a per-frame switch. Upload and mapping counters are
diagnostics for the active ring path.

## Ruling 10 — Per-program uniform location

Each instanced program records its own `u_ramp` uniform location. Drawing binds
the location belonging to the program that is actually active.

## Ruling 11 — Native backends are DEFERRED

D3D12, VK, and Metal stay at the diagram/contract layer as adapter slots; no
adapter code is present in this tree. GL/GLES is the implemented baseline;
`NativeHighPerformance` is a reserved profile name, not a selectable backend.

## Ruling 12 — Split projection formulas, share the contract and RHI slot

3D orthographic and perspective are separate camera/environment formula
modules; what they share is the camera/space contract headers, the material
and shader identity, and the RHI adapter slot. ECS, a Render Graph, and mesh
upload batching are not shared shipped layers in this tree; asset/glTF loading
and an asset cache are `OUT_OF_CONTRACT` under the status vocabulary defined in
`docs/API_REFERENCE.md`, and this Ruling does not define a second status table.
Projection, lighting and shadow updates stay within their own module. It is not
a split into two renderers, and it is not a per-map projection switch.

## Ruling 13 — Tier 0 3D scene layer is fixed-capacity and caller-owned

`gl_render3d_scene.h` is a scene list over `gl_render3d`, not a second renderer
and not a `zcsr_scene` replacement. It owns no heap, no asset cache, and no
mesh lifetime; the caller owns the fixed 256-instance storage and immutable
mesh slots. It adds model transforms, per-instance linear RGB tint, an
opacity/alpha-blend intent routed to a sorted back-to-front transparent pass,
up to three distance LOD meshes, and CPU clip-space AABB culling for the main
and shadow passes. The bounded transparent pass and distance LOD meshes are the
Tier 0 features listed in Ruling 14; glTF import, skinning, full PBR/IBL,
per-triangle order-independent transparency, and GPU instancing remain outside
this layer.

## Ruling 14 — Tier 0 3D linear pipeline is closed; asset/PBR stay outside

The 3D color pipeline is one linear working space: DISPLAY/SRGB textures decode
in the sampler, LINEAR textures pass through, and base color, tint, lights,
ambient, clear color, grade, and exposure are linear inputs. The frame has a
bounded directional/point/spot light list, linear palette grade, and linear
exposure; it writes the shared RGBA16F frame, and present/readback encodes
exactly once. The only Tier 0 shadow is the directional shadow map; point and
spot lights are unshadowed. The pixel gate covers sRGB/linear 3D texture
roundtrip, exposure, tint, grade, point/spot contribution, directional shadow,
and scene culling.

Tier 0 also includes an optional metallic-roughness direct-light PBR-lite
material, per-instance opacity with a back-to-front transparent pass, and up to
three distance LOD meshes per instance. These are bounded Tier 0 features, not
full PBR/IBL, per-triangle order-independent transparency, or screen-size LOD.

glTF/asset import, skinning, full PBR/IBL, post-processing, and GPU instancing
are asset or feature layers, not prerequisites for the linear color pipeline; in
this tree they are `OUT_OF_CONTRACT` per the status table in
`docs/API_REFERENCE.md`, not shipped layers. This Ruling reuses that vocabulary
instead of defining its own status words.
