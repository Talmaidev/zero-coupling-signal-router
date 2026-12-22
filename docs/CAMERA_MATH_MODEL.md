# CAMERA_MATH_MODEL.md — Mathematical basis of cameras and projection

## 0. Positioning

This document defines the conceptual structure of the ZCSR camera math, the coordinate conventions, the formulas for the four projection identities (2D, 2.5D height shear, 3D orthographic, 3D perspective), the algebraic relations between identities, clipping and depth, unprojection and picking, normal transforms, and acceptance values.

Module boundaries and carrier ownership are defined in `CAMERA_ARCHITECTURE.md`; projection space identity and pipeline requirements are defined in `SPACE_CONTRACT.md`; this document defines the mathematical formulas.

This document studies only mathematical relations and does not change existing type boundaries; an algebraic inclusion relation in mathematics does not constitute a license to merge camera types or share a View. The type names, space enums, and env enums corresponding to the four projection identities are listed in `CAMERA_ARCHITECTURE.md` §1.1:

| Projection identity | Strong-typed camera | space id | env id | Coordinate system | Own View |
|---|---|---|---|---|---|
| 2D orthographic similarity | `zcsr_camera_2d` | `ZCSR_SPACE_2D_ORTHO` | `ZCSR_LINEAR_ENV_2D` | plane x/y (the height term of the Z-up world is always 0) | 2D similarity (`c_x, c_y, p`) |
| 2.5D height shear | `zcsr_camera_2_5d` | `ZCSR_SPACE_2_5D_SHEAR` | `ZCSR_LINEAR_ENV_2_5D` | Z-up | height-shear view (`y − c_y − k z`) |
| 3D orthographic | `zcsr_camera_3d_ortho` | `ZCSR_SPACE_3D_ORTHO` | `ZCSR_LINEAR_ENV_3D_ORTHO` | Y-up | basis `r', u', f` + `target` origin |
| 3D perspective | `zcsr_camera_3d_persp` | `ZCSR_SPACE_PERSPECTIVE` | `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` | Y-up | yaw→pitch rotation around `eye`, `depth = −z_v` |

### 0.1 Status labels

The camera manual uses the following status labels; each status describes only the evidence level or contract requirement of an item. A settled rule is distinct from implementation status: rules decided but not landed in source are recorded as `BUILD_REQUIRED` until the build is run, and as `NOT_VERIFIED` until runtime evidence is collected.

| Status | Meaning | Usage rule |
|---|---|---|
| `CONFIRMED_MATH` | Formulas, geometric relations, and invariants confirmed by mathematical definition, derivation, or numerical review | May be written into the specification body and acceptance anchors |
| `CONFIRMED_NORMAL_TRANSFORM_LIMITATION` | Normal transform limitation confirmed across the complete source chain (source fact confirmed; does not mean the implementation is correct) | The supported scope and evidence must be written together; it must not be extrapolated to support arbitrary non-uniform/negative-scale models |
| `SOURCE_REVIEW_REQUIRED` | Source evidence has not yet covered the complete chain (C/GLSL/call chain/state); no defect conclusion may be drawn | State the parts covered by source evidence, the uncovered scope, and the review criteria |
| `BUILD_REQUIRED` | The conclusion depends on actual configure/build/link or running tests for verification | Do not pre-judge failure; write clearly the build/test scenario and pass criteria |
| `NOT_VERIFIED` | The rule is settled or clues exist, but runtime/dynamic evidence has not yet been collected, so the actual value cannot yet be confirmed | List the items read and the runtime evidence gap; a settled rule must not be written as runtime-confirmed |
| `CONTRACT_REQUIRED` | Boundaries not yet settled by final decision and requiring agreement via the API contract/adapter layer | Product rules closed by final decision must no longer carry this status |
| `TARGET_UNIMPLEMENTED` | Target capability or backend slot not yet implemented | May be written only as target state or reference mathematical convention, never as an existing implementation |
| `ACCEPTED_LIMITATION` | Capability boundary or limitation explicitly accepted by the product scope | State the applicable premises; it must not be extrapolated to a general capability |
| `OUT_OF_CURRENT_CONTRACT` | Items explicitly excluded from the current contract scope (e.g., Distance/Atmospheric Grade) | No new parameters/public API/Uniform/feature promises; semantics to be defined later |

These nine labels are the math-model evidence vocabulary only. The API-level
mapping and canonical state words are owned by `docs/API_REFERENCE.md`: a
non-GL backend/adapter slot maps to `DEFERRED`, another absent target capability
maps to `UNIMPLEMENTED`, and `OUT_OF_CURRENT_CONTRACT` maps to `OUT_OF_CONTRACT`.
When a `TARGET_UNIMPLEMENTED` target field also appears in the API reference
`OUT_OF_CONTRACT` scope table (for example IBL), the API-level contract grouping
follows `docs/API_REFERENCE.md`; the math-model label records evidence status
only and does not define a second contract scope.

Applicable boundary of `CONFIRMED_NORMAL_TRANSFORM_LIMITATION`: only `M_3x3 = sR` is supported (`s>0`, `R` an orthogonal rotation, i.e., pure rotation with positive uniform scaling), and directions are correct; non-uniform scaling, single-axis negative scaling, multi-axis negative scaling, zero scaling, and singular matrices are currently unsupported, and before entering the current 3D GL path they must be checked at the submission boundary and explicitly rejected/error-diagnosed; incorrect normals must not be rendered silently. This limitation must not be extrapolated to support arbitrary non-uniform/negative-scale models, nor applied to 2D/2.5D.

---

## 1. Conceptual architecture

### 1.1 Layered structure

```mermaid
flowchart TB
  subgraph IN["Input layer"]
    P["World point P"]
    C["Camera description<br/>parameter block specific to each camera type"]
    V["Viewport W,H<br/>pixels per unit and clipping range"]
  end

  subgraph CORE["Shared math utility layer (provides algebra only, holds no View of its own)"]
    AX["Coordinate conventions and axis mapping"]
    VEC["Vectors: dot product, cross product, normalization"]
    MAT["Matrices: TRS, homogeneous, inverse, inverse-transpose"]
  end

  subgraph CAM["Four independent camera types (each with its own complete computation: parameters → conventions → own View → forward projection → inverse mapping → failure conditions)"]
    C2["CAM_2D / ZCSR_SPACE_2D_ORTHO<br/>Own View: 2D similarity<br/>Forward projection · Ground inverse mapping"]
    C25["CAM_2_5D / ZCSR_SPACE_2_5D_SHEAR<br/>Own View: height shear<br/>Forward projection · Known-height inverse mapping · Null space"]
    C3O["CAM_3D_ORTHO / ZCSR_SPACE_3D_ORTHO<br/>Own View: basis r',u',f + d<br/>Forward projection · Ray × plane inverse mapping"]
    C3P["CAM_3D_PERSP / ZCSR_SPACE_PERSPECTIVE<br/>Own View: yaw→pitch around eye<br/>Forward projection · Ray inverse mapping · near/far"]
  end

  subgraph ENV["Four closed envs (projection identity + S + P + L + internal effects (FX))"]
    E2["ENV_2D"]
    E25["ENV_2_5D"]
    E3O["ENV_3D_ORTHO"]
    E3P["ENV_3D_PERSPECTIVE"]
  end

  subgraph AD["Boundary adapters"]
    BR["2.5D bridge<br/>Only yaw=0, roll=0, pitch∈(0,90]<br/>Not a fifth camera, identities are not merged"]
  end

  subgraph CAR["Carrier layer"]
    C1["Path A CPU quad / sprite"]
    C2C["Light2D geo VS + deferred"]
    C3["Path A projected quad / gl_render3d"]
    C4["CPU point / billboard / gl_render3d"]
  end

  subgraph SH["Shared infrastructure and linear contract"]
    S["mesh / RHI / assets / render graph / linear D-Q"]
  end

  subgraph BE["Backend profile"]
    GL["GL 3.3 Core"]
    VK["Vulkan (`DEFERRED` contract slot)"]
    DX["DX12 (`DEFERRED` contract slot)"]
  end

  OUT["Screen pixels / clip / NDC / depth"]

  P --> AX
  C --> AX
  V --> AX
  AX --> VEC
  VEC --> MAT
  MAT -.->|"Algebra tools"| CAM
  C2 --> E2 --> C1
  C25 --> E25 --> C2C
  E25 --> C1
  C3O --> E3O --> C3
  C3P --> E3P --> C4
  C1 --> S
  C2C --> S
  C3 --> S
  C4 --> S
  S --> GL
  S -.-> VK
  S -.-> DX
  GL --> OUT
  VK -.-> OUT
  DX -.-> OUT
  C3O -.->|"Restricted parameter conversion"| BR
  BR -.-> C25
```

How to read the diagram:

- The input layer provides only world points, the parameters specific to each camera type, and viewport parameters; it does not determine the formulas.
- The shared math utility layer provides only axis mapping, vectors, and matrix algebra; **the View is not in the shared layer**; each camera type defines and consumes its own View within its own complete computation.
- The four camera types are each closed loops: each has its own parameters, coordinate conventions, own View, forward projection, inverse mapping, domain, invariants, and failure conditions. The View of 2D / 2.5D is a 2D similarity / height-shear view and does not go through 3D basis vectors; 3D orthographic / 3D perspective each construct their own basis and view space.
- Each camera type is bound one-to-one to its own closed env (projection identity + S + P + L + internal effects (FX)); envs are not cross-assembled.
- The carrier layer consumes the contract of the selected env and does not re-derive formulas.
- The backend layer changes only the carrier encoding and backend profile, not the algebraic structure of the formulas.
- Dashed lines denote only restricted adapters, unimplemented slots, or pure algebra-tool dependencies; they do not denote identity merging.

### 1.2 Space chain of a single vertex

```mermaid
flowchart LR
  L["Local coordinates<br/>local"] -->|"M model matrix"| W["World coordinates<br/>world"]
  W -->|"V camera matrix (the View specific to each camera type)"| V["Camera coordinates<br/>view"]
  V -->|"P_proj projection matrix"| CL["Clip coordinates<br/>clip"]
  CL -->|"÷ w perspective divide"| N["NDC"]
  N -->|"Viewport transform"| S["Screen pixels<br/>screen"]

  W -->|"CAM_2D: 2D similarity view"| SC["Screen pixels<br/>screen"]
  W -->|"CAM_2_5D: height-shear view"| SC
```

The two chains must not mix intermediate quantities:

- `CAM_2D` and `CAM_2_5D` map directly to screen pixels within their own complete computation, without going through clip, NDC, and the perspective divide.
- `CAM_3D_ORTHO` and `CAM_3D_PERSP` each go through their own View, Clip, NDC, and viewport transform; the Views and projections of the two are not shared.
- The projection of 3D orthographic is parallel, and `w` stays 1; the projection of 3D perspective is central, and `w` equals the view depth.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/01_coordinate_pipeline.svg">
  <img alt="Coordinate space pipeline" src="assets/camera/01_coordinate_pipeline.svg">
</picture>

- Screen pixels are not NDC, and clip coordinates are not screen pixels either. Any formula must first declare which space its output quantity belongs to.

### 1.3 Algebraic relations of the four projection identities

A strict algebraic inclusion relation holds between the four projection identities:

- 2D is the algebraic special case of 2.5D at `k = 0`.
- Isotropic 2.5D is the special case at `p_x = p_y`. The current `zcsr_camera_2_5d` has only a single-scalar `px_per_unit` isotropic implementation (`p_x = p_y = p`); the public API does not provide an independent vertical PPU.
- Anisotropic 2.5D with independently adjustable `p_x`, `p_y` is a mathematical extension, marked `TARGET_UNIMPLEMENTED`: when `p_y = p_x sin(theta)`, `k = cot(theta)`, `c_y = t_z − cot(theta) t_y`, it is algebraically exactly equal to 3D orthographic with `yaw = 0`, `roll = 0`. This equivalence is a conclusion of the mathematical extension, not of the current isotropic implementation.
- 3D perspective introduces `1 / depth` and `w` onto the algebra of 3D orthographic; it is not adding a scaling factor to 3D orthographic.

These are algebraic relations, not a license to merge types. The four camera types are still managed independently per projection identity; the reasons are in §6.2 and §6.4: their singular values, null spaces, depth semantics, and carrier requirements differ.

`2D` and `2.5D` connect algebraically at `k = 0`, but `k = 0` is the algebraic boundary of two explicit formulas, not the definition of the 2D identity, nor "a branch inside the same camera type". `3D ortho` and `3D perspective` are two independent camera types, not a runtime projection enum on one camera.

Therefore there are **four independent camera types and four closed envs**: `zcsr_camera_2d`, `zcsr_camera_2_5d`, `zcsr_camera_3d_ortho`, `zcsr_camera_3d_persp`, each owning a complete computation and its own View, implemented respectively in `include/zcsr/camera_2d.h` / `camera_2_5d.h` / `camera_3d_ortho.h` / `camera_3d_persp.h` and the corresponding `modules/camera_2d`, `camera_2_5d`, `camera_3d_ortho`, `camera_3d_persp` modules; the four do not share an internal base class, do not merge parameter blocks, and have no runtime projection branch. The forward projection, inverse mapping, and view elements of each type are implemented independently by the corresponding strong-typed camera module.

> Source boundary: the 2D/2.5D CPU forward and GLSL fragments come from per-camera-independent generation sources / tree-landed artifacts (see `docs/PROJECTION_SOURCE_CONTRACT.md`); no hand-written second copy of projection arithmetic exists. The four strong-typed camera modules `zcsr_camera_2d` / `zcsr_camera_2_5d` / `zcsr_camera_3d_ortho` / `zcsr_camera_3d_persp` own their camera capabilities.

### 1.4 Unified management or independent management per projection identity

A unified camera object (for example, one camera entity plus an orthographic/perspective component) is one way of management, not a formula. The math of orthographic and perspective still exists behind the same object.

Independent management per projection identity is another way: the four camera types are each defined, each holding its own View; carrier and env slots are selected by the Coordinator, and camera types do not choose their own carriers; mesh, RHI, assets, and the linear contract are shared.

Both ways incur maintenance cost; the difference is only where the cost sits:

- Unified management compresses the differences into one object and one set of state; a change may touch all backends at once.
- Independent management makes the differences explicit; a change is confined to one camera type, but stricter type and adapter boundaries are required.

ZCSR chooses to manage camera types independently per projection identity and share infrastructure. The criterion is not "fewer objects", but "when invariants conflict, whether a change is confined to one local part".

A unified management plane switches projection through an `OrthoProjection` or `PerspectiveProjection` component; the renderer then constructs the view and projection matrices. The orthographic and perspective math still exists behind the components.

ZCSR's differences lie at the type and formula layer: the ground metric of 2D, the height shear of 2.5D, the pitch compression of 3D orthographic, and the depth divide of 3D perspective are four sets of invariants that are not the same. Stuffing them into one camera with an id or one runtime projection enum hides invariant differences in state; independence per projection identity writes the differences into the definition, tests, and carrier contract of each camera type.

### 1.5 Formula ownership and single-implementation boundary

The formulas of the four projection identities are each implemented independently by the corresponding strong-typed camera module; no module copies a second hand-written formula:

- The 2D similarity formulas belong to `modules/camera_2d` (`zcsr_camera_2d`), and the 2.5D height shear formulas belong to `modules/camera_2_5d` (`zcsr_camera_2_5d`); both describe only the scalar mapping of `s_x`, `s_y` and do not go through 3D basis vectors, clip/NDC, or the perspective divide.
- The 3D orthographic formulas belong to `modules/camera_3d_ortho` (`zcsr_camera_3d_ortho`), and the 3D perspective formulas belong to `modules/camera_3d_persp` (`zcsr_camera_3d_persp`); these two may use matrices, homogeneous coordinates, and the perspective divide.
- The carrier (GL 2D/2.5D geometry, GL 3D path) consumes the camera's own View parameters or the neutral 3D binding `zcsr_linear_space_3d_binding`, and does not rebuild matrices on the fly via an environment selector or factory. CPU inverse mapping belongs to the above strong-typed camera modules; CPU forward is called by `camera_2d` / `camera_2_5d` to generate inline headers (`include/zcsr/generated/`). The GL 2D/2.5D carrier `modules/glrender/glrender_l2d_geo.c` has 6 programs (2D / 2.5D × flat color / texture / normal map); each program's VS embeds the generated GLSL macros of the corresponding camera: the 3 2D programs do not declare `u_k`, and the 3 2.5D programs declare `u_k`; `begin_2d` binds only 2D programs, and `begin_2_5d` binds only 2.5D programs, fed per camera through the View uniforms `u_cam / u_ppu / u_k / u_view`. Generation source / artifact ownership is in `docs/PROJECTION_SOURCE_CONTRACT.md`. Public entries: `zcsr_gl_l2d_geo_begin_2d(renderer, const zcsr_camera_2d*)` and `zcsr_gl_l2d_geo_begin_2_5d(renderer, const zcsr_camera_2_5d*)`; the carrier does not select an environment, does not call a factory, and does not hard-code shear constants.

> Source boundary: projection generation uses the `tools/gen_camera_projection.py` + `projection/*.proj.json` sources + tree-landed `include/zcsr/generated/*` artifacts; see `docs/PROJECTION_SOURCE_CONTRACT.md` for details.

### 1.6 Mathematical dependency order

The following sections unfold in this dependency order. When a preceding layer is not defined, a later layer cannot stand on its own.

1. Coordinate spaces and axis conventions: world, local, camera, screen; Z-up and Y-up.

2. Vectors: points, directions, length, normalization, dot product, cross product.

3. Matrices and homogeneous coordinates: translation, rotation, scaling, composition order, inverse.

4. Camera basis and View: `eye`, `target`, `up`, `right`, `forward`, `V = C^{-1}`; Euler angles, quaternions, and Orbit parameterization. Note that each camera type defines its own View within its own computation; this layer gives the 3D camera basis and general derivation, and the 2D/2.5D 2D Views are defined in §5.1 and §5.2.

5. The four projection identities: forward projection, inverse mapping, domain, and invariants of 2D, 2.5D, 3D orthographic, and 3D perspective.

6. Clipping and NDC: homogeneous clipping, perspective divide, viewport transform.

7. Depth and unprojection: depth precision, `unproject`, rays, plane intersection, mouse picking.

8. Normals and lighting geometry: inverse-transpose, non-uniform scaling, tangent space.

9. Acceptance: numerical anchors, extreme values, counterexamples, cross-path consistency.

This order is a dependency relation, not a section preference: the "2.5D null space" of layer 5 depends on the rank and null space of layer 3; the normal transform of layer 8 depends on the inverse and transpose of layer 3.

---

## 2. Coordinates and symbols

### 2.1 Two world coordinate systems

ZCSR uses two world conventions at the same time. Every formula must declare which one it uses.

**Z-up, used for 2.5D; 2D is the plane special case of this world convention where the height is always 0:**

- `X`: ground horizontal, eastward.
- `Y`: ground depth, southward.
- `Z`: height, upward.
- Ground: `z = 0`.
- Right-handed: `X × Y = Z`.
- 2D special case: `zcsr_camera_2d` takes only the `X`/`Y` plane; formulas hold no height term (recorded as plane `x/y` in §5.1) and do not use the ground/height semantics of `Z-up`.

**Y-up, used for 3D orthographic and 3D perspective:**

- `X`: horizontal, to the right.
- `Y`: height, upward.
- `Z`: depth; when `yaw = 0` the camera looks toward `-Z`.
- Ground: `y = 0`.
- Right-handed: `X × Y = Z`; because the camera looks toward `-Z`, `+Z` is behind the camera.

Formulas cannot be interchanged directly between the two coordinate systems. Height is `Z` in one system and `Y` in the other; ground depth is `Y` in one system and `Z` in the other. The formula form may be the same, but the geometric meaning differs.

### 2.2 Axis mapping and handedness

From Z-up to Y-up, if handedness must be preserved, use:

\[
T_{Z\to Y} =
\begin{bmatrix}
1 & 0 & 0 \\
0 & 0 & 1 \\
0 & -1 & 0
\end{bmatrix}
\]

\[
(x_z,\,y_z,\,z_z) \mapsto (x_z,\,z_z,\,-y_z)
\]

The determinant of this matrix is `+1`; it is a rotation, not a mirror.

If the permutation `(x, z, y)` is used, the matrix is:

\[
\begin{bmatrix}
1 & 0 & 0 \\
0 & 0 & 1 \\
0 & 1 & 0
\end{bmatrix}
\]

Its determinant is `-1`; it is a reflection. **The existing 2.5D bridge keeps this mapping**, but its role is strictly limited to a **restricted math-comparison bridge**: it is used only to align screen metrics under `yaw = 0`, `roll = 0`, `pitch ∈ (0°, 90°]`, and must not be treated as a general world-coordinate transform, nor may one assume that cross products, normals, or triangle winding order are preserved under this mapping. The handedness-preserving mapping `(x, z, −y)` (determinant `+1`) is provided only as an alternative note; the existing bridge does not use it.

**Relation to the §6 bridge:** the 2.5D ↔ 3D orthographic equivalence derivation in §6 literally takes `2.5D ground depth y_2 = 3D z_3`, `2.5D height z_2 = 3D y_3`, i.e., the coordinate relabeling `(x_2, y_2, z_2) ↔ (x_3, y_3, z_3) = (x_2, z_2, y_2)`, whose determinant is `−1`. This relabeling is used only to match screen metrics (the horizontal axis is both `x`, the vertical axis is both `y_2 / z_3`) and does not constitute rotation semantics; normals and cross-product results must not be carried across mappings directly. If the system requires a handedness-preserving rotation mapping `(x_2, y_2, z_2) → (x_2, z_2, −y_2)` (determinant `+1`), then `2.5D y_2` corresponds to `−3D z_3`, and the vertical-axis sign of the §6 `c_y` and `k` derivation no longer applies directly; it must be re-derived under this mapping, and the two mappings must not be mixed. The complete vertical-axis formulas, the general yaw formula, and numerical self-check are in §6.3. Axis mapping may occur only once, in the adapter.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/07_coordinate_conventions.svg">
  <img alt="Z-up and Y-up coordinate conventions and axis mapping" src="assets/camera/07_coordinate_conventions.svg">
</picture>

### 2.3 Line-by-line definition of symbols

**World and screen**

- `x, y, z`: the three components of a world point; the specific meaning depends on the current coordinate system.

- `s_x, s_y`: screen pixel coordinates; origin at top-left, `s_y` downward.

- `m_x, m_y`: mouse pixel coordinates.

- `v_x, v_y`: top-left pixel coordinates of the viewport used for mouse mapping.

- `v_w, v_h`: width and height, in pixels, of the viewport used for mouse mapping.

**Viewport and pixels per unit**

- `W`: viewport width in pixels (corresponding to the camera struct field `view_w`).

- `H`: viewport height in pixels (corresponding to the camera struct field `view_h`).

- `p`: pixels per world unit, PPU; by default it means the isotropic ratio. The current `zcsr_camera_2_5d` has only the single scalar `px_per_unit`.

- `p_x`: horizontal PPU. An anisotropic extension symbol; not provided by the current public API (`TARGET_UNIMPLEMENTED`).

- `p_y`: ground-depth PPU. An anisotropic extension symbol; not provided by the current public API (`TARGET_UNIMPLEMENTED`); no new public `p_y` field is added.

- `s`: pixels per unit of the 3D orthographic camera; under the visible vertical half-height definition, `s = H / (2 * S_v)` (`S_v = ortho_size`).

- `ortho_size`: the viewport size parameter of the 3D orthographic camera; its semantics must be declared first: visible vertical half-height `S_v` (`s=H/(2S_v)`, visible half-width `S_v·W/H`), horizontal half-width `S_h` (`s=W/(2S_h)`, visible half-height `S_h·H/W`), or independent extents (`half_width` / `half_height` given separately, `s_x` and `s_y` may differ); the three must not be mixed; complete formulas and acceptance are in §5.3. If a caller supplies the parameter as full height `h`, first convert `S_v = h/2`; then `s = H/h`, `halfWidth = (h/2)·W/H`. The current `ortho_size` of `zcsr_camera_3d_ortho` is the visible vertical half-height `S_v`, not the full-height definition, and must not be carried over directly as a full height.

**2D/2.5D camera parameters**

- `c_x`: world `x` coordinate of the camera center.

- `c_y`: world ground-depth coordinate of the camera center.

- `k`: height shear coefficient, the sole authoritative constant.

- `theta`: pitch angle; in 2.5D it denotes the virtual camera depression angle, in 3D it denotes pitch.

- `y_l`: ground-depth coordinate in 2.5D.

- `z_l`: height coordinate in 2.5D.

**3D camera parameters**

- `psi`: yaw angle.

- `phi`: roll angle.

- `alpha`: rotation angle about the `Z` axis.

- `e`: eye point, the position of the camera.

- `t`: target point, the position observed by the camera.

- `u_ref`: reference up direction.

- `t_x, t_y, t_z`: the three world components of the target point `t`.

- `e_x, e_y, e_z`: the three world components of the eye point `e`.

- `d`: distance from eye point to target point; when used as view depth, `d = −z_v = F · (P − e)`, with front points `z_v < 0`, `d > 0`. The context distinguishes the two uses; follow the declaration in the section where it appears.

- `pitch` / `yaw` / `roll` (Euler angles): each angle must declare which axis it rotates about, world axis or local axis, the application order, and the angle unit; the 3D camera basis in this section takes "yaw about the world `Y` first, then pitch about the camera `X`, roll about the view axis".

- `Delta`: displacement of the world point relative to the target point, `Delta = P - t`.

**General vectors and points**

- `a, b`: generic vectors in the dot-product and cross-product examples.

- `D`: direction vector, answering "which way to move"; in ray intersection it denotes the ray direction.

- `P`: world point, 3D position.

**Camera basis**

- `r`: screen right direction, a world unit vector.

- `u`: screen up direction, a world unit vector.

- `f`: view direction, from eye point to target point, a world unit vector.

- `r'`: right direction after roll.

- `u'`: up direction after roll.

- `C`: camera world matrix, from camera local coordinates to world coordinates.

**View space**

- `x_v`: view-space horizontal coordinate.

- `y_v`: view-space vertical coordinate.

- `z_v`: view-space depth; under the OpenGL convention, in front of the camera is negative.

- `z_t`: forward coordinate with the target point as origin, `z_t = Delta · f`.

- `depth`: view depth, `depth = -z_v`; in the target parameterization of 3D orthographic, `depth = d + z_t`.

- `x_1`: intermediate horizontal coordinate after yaw.

- `z_1`: intermediate depth coordinate after yaw.

**Perspective**

- `q`: focal-length ratio, `q = 1 / tan(fov_y / 2)`.

- `fov_y`: vertical field of view.

- `fov_x`: horizontal field of view, derived from `aspect` and `fov_y`.

- `aspect`: aspect ratio, `aspect = W / H`.

- `n`: near clip distance.

- `f_c`: far clip distance; `f_c` is used to avoid conflict with the view vector `f`.

**Projection matrix and linear mapping**

- `M`: model matrix, from local coordinates to world coordinates.

- `V`: View matrix, from world coordinates to camera coordinates.

- `P_{proj}`: projection matrix, from camera coordinates to clip coordinates.

- `p_{clip}`: homogeneous point in clip space.

- `p_{local}`: homogeneous point in local space.

- `A`: the `2x3` linear mapping matrix of 2.5D.

- `A_{3D}`: the `2x2` linear mapping of 3D orthographic on the ground.

- `A_{2.5D}`: the `2x2` linear mapping of 2.5D on the ground.

- `T_{Z\to Y}`: axis mapping matrix from Z-up to Y-up.

**Clipping, NDC, and depth**

- `x_c, y_c, z_c`: clip-space coordinates.

- `w_c`: clip-space homogeneous component.

- `x_ndc, y_ndc, z_ndc`: normalized device coordinates. `z_ndc = z_c / w_c` is called **NDC depth** (the synonym `ndc_z` has the same meaning); it is not a depth buffer value, nor a view-space linear distance; `depth = −z_v` denotes only the view depth.

- `d_buf` / `d_win`: depth buffer or window depth value, obtained from `z_ndc` through the clip depth range mapping: `d_win = d_near + (d_far − d_near) · (z_ndc − clip_depth_min) / (clip_depth_max − clip_depth_min)`. Under GL defaults `clip_depth_min = −1, clip_depth_max = +1, d_near = 0, d_far = 1`, this is `d_buf = (z_ndc + 1) / 2`; under the `[0,1]` depth convention with the default viewport depth range, it is `d_buf = z_ndc`. The specific values are declared by the backend profile; the two definitions must not be mixed.

**Rays and planes**

- `O`: ray origin.

- `N`: plane normal.

- `P_0`: a point on the plane.

- `lambda`: ray parameter.

- `P_{near}, P_{far}`: the near and far world points obtained by unprojecting the screen point.

- `a, b`: world unit offsets within the camera plane when unprojecting with an orthographic camera, `a = (s_x − W/2)/s`, `b = (H/2 − s_y)/s`.

- `e_1, e_2`: the two basis vectors on the ground plane.

---

## 3. Mathematical foundation layer

### 3.1 Points and directions

A 3D point represents a position:

\[
P = (x, y, z)
\]

A 3D direction represents a displacement or orientation:

\[
D = (x, y, z)
\]

Both can be written as three numbers, but the semantics differ. A position answers "where"; a direction answers "which way to move".

Homogeneous coordinates write the difference into the fourth component:

- Point: `(x, y, z, 1)`.
- Direction: `(x, y, z, 0)`.

When the translation matrix acts on a point, the translation takes effect; when it acts on a direction, the translation is canceled by `0`. This is not a syntactic trick; it is the algebraic structure of affine space.

### 3.2 Dot product

Definition:

\[
a \cdot b = a_xb_x + a_yb_y + a_zb_z
\]

Geometric meaning: when `b` is a unit vector, `a · b` is the signed projection length of `a` onto the `b` direction.

Numerical example:

\[
a = (3, 4, 0),\qquad b = (1, 0, 0)
\]

\[
a \cdot b = 3
\]

The result `3` means `a` moved 3 units in the `b` direction.

If the direction changes:

\[
b = (0.707,\,0,\,-0.707)
\]

\[
a \cdot b = 3 \times 0.707 + 0 + 0 = 2.121
\]

If `a = (3, 4, 5)` is used, then:

\[
a \cdot b = 3 \times 0.707 + 4 \times 0 + 5 \times (-0.707) = -1.414
\]

The negative sign means the projection falls in the opposite direction of `b`.

The three rows of the View matrix are three dot products:

\[
x_v = r \cdot (P - e)
\]

\[
y_v = u \cdot (P - e)
\]

\[
z_v = -f \cdot (P - e)
\]

The dot product is not a mysterious matrix operation; it measures the component along a direction.

### 3.3 Cross product

Definition:

\[
a \times b =
\begin{bmatrix}
a_yb_z - a_zb_y \\
a_zb_x - a_xb_z \\
a_xb_y - a_yb_x
\end{bmatrix}
\]

Geometric meaning: it yields a third direction perpendicular to both `a` and `b`.

Numerical example:

\[
a = (1, 0, 0),\qquad b = (0, 0, -1)
\]

\[
a \times b = (0, 1, 0)
\]

Swapping the order:

\[
b \times a = (0, -1, 0)
\]

The cross product is not commutative. Construction of the camera basis depends on order:

\[
r = normalize(f \times u_{ref})
\]

\[
u = r \times f
\]

If the order is reversed, the screen right or up direction flips. When `f` and `u_ref` are nearly parallel, the cross-product length tends to zero; one must then reject it or use another reference up direction; a near-zero vector must not be normalized.

### 3.4 Homogeneous coordinates and 4x4 matrices

A 3D affine transform is written as a 4x4 matrix:

\[
\begin{bmatrix}
x' \\ y' \\ z' \\ 1
\end{bmatrix}
=
\begin{bmatrix}
a_{00} & a_{01} & a_{02} & t_x \\
a_{10} & a_{11} & a_{12} & t_y \\
a_{20} & a_{21} & a_{22} & t_z \\
0 & 0 & 0 & 1
\end{bmatrix}
\begin{bmatrix}
x \\ y \\ z \\ 1
\end{bmatrix}
\]

The top-left `3x3` handles the linear part, the fourth column handles translation, and the last row `(0,0,0,1)` preserves the affine property.

Translation matrix:

\[
T(t) =
\begin{bmatrix}
1 & 0 & 0 & t_x \\
0 & 1 & 0 & t_y \\
0 & 0 & 1 & t_z \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

Scaling matrix:

\[
S(s) =
\begin{bmatrix}
s_x & 0 & 0 & 0 \\
0 & s_y & 0 & 0 \\
0 & 0 & s_z & 0 \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

Rotation about `Z`:

\[
R_z(\alpha) =
\begin{bmatrix}
\cos\alpha & -\sin\alpha & 0 & 0 \\
\sin\alpha & \cos\alpha & 0 & 0 \\
0 & 0 & 1 & 0 \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

Right-handed active rotations about `X` and about `Y` (column vectors, right-handed system):

\[
R_x(\alpha) =
\begin{bmatrix}
1 & 0 & 0 & 0 \\
0 & \cos\alpha & -\sin\alpha & 0 \\
0 & \sin\alpha & \cos\alpha & 0 \\
0 & 0 & 0 & 1
\end{bmatrix},
\qquad
R_y(\alpha) =
\begin{bmatrix}
\cos\alpha & 0 & \sin\alpha & 0 \\
0 & 1 & 0 & 0 \\
-\sin\alpha & 0 & \cos\alpha & 0 \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

Trigonometric identities give composition rules such as `R_x(α) R_x(β) = R_x(α + β)`; rotation matrices satisfy `R^{-1} = R^T`, `det(R) = 1`. `R_x, R_y, R_z` do not commute with each other; for example `R_x(α) R_y(β) ≠ R_y(β) R_x(α)` (unless the angles are 0 or special values).

Model composition order:

\[
M = T(t)\,R\,S(s)
\]

Scale first, then rotate, finally translate. `TR ≠ RT`, `TS ≠ ST`; if rotation about a non-origin axis is required, it must be written as `T(c) R T(−c)` or an equivalent form. Under non-uniform scaling, `R S` and `S R` also differ.

Inverse transform: the inverse of an affine matrix `M = [A  t; 0  1]` is `M^{-1} = [A^{-1}  −A^{-1}t; 0  1]`; this exists only when `A` is invertible. When `|s_x s_y s_z|` is very small or 0, the inverse does not exist or is numerically unreliable, and must be rejected. Negative scaling makes `det(M) < 0` and flips the triangle winding order (§11.1).

### 3.5 The columns of a matrix are the images of basis vectors

Each column of a linear transformation matrix is the image of a standard basis vector after the transform.

For example:

\[
M =
\begin{bmatrix}
2 & 0 \\
0 & 3
\end{bmatrix}
\]

The first column `(2,0)` is the image of `(1,0)`; the second column `(0,3)` is the image of `(0,1)`. So it scales `X` by two and `Y` by three.

This rule matters more than memorizing matrix elements. When you see a matrix, read its columns first, and you know where it sends the three basis vectors.

### 3.6 Matrix multiplication order

With column vectors, composition is written as:

\[
p_{clip} = P_{proj} V M p_{local}
\]

The rightmost acts first:

- `M`: local coordinates to world coordinates.
- `V`: world coordinates to camera coordinates.
- `P_{proj}`: camera coordinates to clip coordinates.

Matrix multiplication is generally not commutative:

\[
T S \neq S T
\]

Scaling first then translating, versus translating first then scaling, give different results. When you see a string of matrices, first ask what the rightmost matrix handles, then what the leftmost matrix handles.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/08_transform_chain.svg">
  <img alt="TRS transform chain and left/right multiplication conventions" src="assets/camera/08_transform_chain.svg">
</picture>

---

## 4. Camera Basis and View Matrix

### 4.1 The Three Inputs

The camera pose is determined by three quantities:

- `e`: eye point, the position where the camera sits.
- `t`: target point, the position the camera looks at.
- `u_ref`: reference up vector, telling the camera which side roughly points up.

The precondition is that `u_ref` is not parallel to the line-of-sight direction. When parallel, the camera roll is undetermined, and the pose must be rejected or a different reference direction supplied.

### 4.2 Constructing the Basis Vectors

\[
f = normalize(t - e)
\]

\[
r = normalize(f \times u_{ref})
\]

\[
u = r \times f
\]

`f` points from the eye point to the target point. `r` is perpendicular to both `f` and `u_ref`. `u` is obtained by the cross product of `r` and `f`, so the three are pairwise orthogonal.

Correctness conditions:

- `|r| = |u| = |f| = 1`.
- `r · u = 0`.
- `r · f = 0`.
- `u · f = 0`.

These conditions are not decoration. If any one fails, the view-space coordinates obtained by dot products are not an orthogonal decomposition.

**LookAt Y-up right-handed convention and degeneracy handling.** Let `F = normalize(t − e)` and the reference up vector `U_ref`; under the right-handed Y-up convention the orthonormalization order is:

\[
F = \frac{t-e}{\lVert t-e\rVert},\qquad
R = \frac{F \times U_{ref}}{\lVert F \times U_{ref}\rVert},\qquad
U = R \times F
\]

`CameraToWorld` (camera-local to world), expressed with column vectors, is:

\[
C =
\begin{bmatrix} R & U & -F & e \\ 0 & 0 & 0 & 1 \end{bmatrix},
\qquad
V = C^{-1} =
\begin{bmatrix} R^T & -R\cdot e \\ U^T & -U\cdot e \\ -F^T & F\cdot e \\ 0 & 1 \end{bmatrix}
\]

where `R×U = −F`, and the camera looks along local `−Z`. The degeneracy criterion must distinguish two basis constructions:

- **LookAt-style construction (`R = normalize(F × U_ref)`)**: the degeneracy conditions are `t = e` (`|t−e|` is zero or non-finite), the length of `F × U_ref` tending to zero (`F` parallel or anti-parallel to `U_ref`, e.g. looking straight down with `U_ref=(0,1,0)`), or a non-finite result; the roll is then non-unique, so the pose must be rejected or the caller must supply a non-collinear `U_ref`; one must not use a normalized zero vector or silently fall back to an arbitrary basis.
- **Closed-form Euler basis construction (the current implementation of the four cameras in this tree)**: `R/U/F` are rebuilt analytically from the stored yaw/pitch(/roll), without going through `F × U_ref`. Under this construction the vertical pose (`F ∥ ±Y`, pitch = ±90) remains valid: `R` is determined by the retained yaw, and `U = R × F` remains orthonormal and finite (see 771, 780-783). Its equivalent degeneracy criterion is the rebuilt-basis degeneracy fallback: non-finite, length² deviating from 1 by more than ±2e-3, pairwise dot product > 1e-3, or the basis cross product `F × R` tending to zero (`|F × R|² < 1e-12`); `out_view` is written only if all checks pass, and on failure `out_view` is left untouched; this guard is not a complete orthonormality check.

The basis vectors of the current four cameras are all rebuilt from the stored yaw/pitch(/roll) inside their own `view_make`; the GL 3D carrier only consumes the view/projection of the neutral binding `zcsr_linear_space_3d_binding`, does not rebuild a basis on the fly from eye/target/up, and does not hold a second copy of the camera basis definition.

**3D perspective camera LookAt final rule (FINAL RULE; fixed Y-up, yaw/pitch only).** The world Up is fixed to `(0,1,0)`, and local `−Z` faces forward; only yaw/pitch are provided, **Roll and arbitrary Up are not provided**, and no new Up/Roll/Quaternion/Slerp public API is added. Let `D = Target − Eye`, `F = D/|D|`, `h = sqrt(Fx^2 + Fz^2)`, and threshold `eps = 1e-4`:

- `|D|^2 <= 1e-12`: LookAt fails, the previous valid state is kept, no NaN is produced, and a clear error is reported (no silent success).
- `h > 1e-4`: `yaw = atan2(−Fx, −Fz)`; `pitch = atan2(−Fy, h)` (positive downward, range `[−π/2, π/2]`).
- `h <= 1e-4` (`F ∥ ±Y`, including nearly vertical): the previous valid yaw is retained; if it is the first vertical pose, `yaw = 0`; `pitch = atan2(−Fy, h)` (when `h≈0`, the sign of `π/2` is determined by `−Fy`).

**R/U/F reconstruction formulas (`CONFIRMED_MATH`):** under the current camera angle convention, `F = (−sin yaw·cos pitch, −sin pitch, −cos yaw·cos pitch)`, `R = (cos yaw, 0, −sin yaw)`, `U = R × F = (−sin yaw·sin pitch, cos pitch, −cos yaw·sin pitch)`; satisfying `|R|=|U|=|F|=1`, `R·U=U·F=R·F=0`, and `R×U = −F`. Because the vertical pose retains the previous valid yaw, `R` is still given by that yaw and `U = R × F` remains orthonormal and finite, so recovering from vertical causes no jump or NaN.

**3D perspective camera LookAt implementation contract.** `zcsr_camera_3d_persp_look_at` returns a `bool` according to the rules above: it first rejects non-finite Eye/Target; on `|D|^2 <= 1e-12` it fails and keeps all fields of the previous valid state, writing no NaN; when `h > 1e-4`, `yaw=atan2(−Fx,−Fz)`, `pitch=atan2(−Fy,h)`; when `h <= 1e-4` it keeps the previous valid yaw (the first vertical pose retains the initialized yaw=0) and sets `pitch=atan2(−Fy,h)`. `zcsr_camera_3d_persp_project` maps both axes by `H/2`, with the screen `y` downward sign taken as minus; `zcsr_camera_3d_persp_screen_to_ground` / `screen_to_plane` are the corresponding inverse mapping and picking. Off-axis anchor: W=1920, H=1080, fov_y=60°, view-space point `(1,1,−10)`, canonical expected screen coordinate `(1053.53, 446.47)` (tolerance 0.02, see §5.4).

**3D perspective camera LookAt acceptance table (`CONFIRMED_MATH`):**

| Case | Input pose | Expected |
|---|---|---|
| Normal | `D` non-zero, `h > 1e-4`, non-vertical | yaw/pitch conform to the final formulas; R/U/F unit, pairwise orthogonal, `R×U=−F`, finite, no NaN, reproducible; after CPU LookAt, `project(Target)` lies at screen center with positive depth |
| `+Y` parallel | `F=+Y`, `h=0` | keep the previous valid yaw (0 on first occurrence), `pitch=atan2(−1,0)=−π/2`; basis remains orthonormal and finite, no NaN |
| `−Y` parallel | `F=−Y`, `h=0` | keep the previous valid yaw (0 on first occurrence), `pitch=atan2(+1,0)=+π/2`; basis remains orthonormal and finite, no NaN |
| near `±Y` | `h` close to `1e-4` but greater than the threshold | yaw/pitch and basis continuous, orthonormal and finite, reproducible; no jump |
| First vertical | supply `F∥±Y` directly with no initialized/previous valid yaw | `yaw=0`, pitch is the corresponding `±π/2`; no NaN produced |
| `Eye=Target` | `|D|^2 <= 1e-12` | returns failure/clear error, keeps the pre-call yaw/pitch and basis state, no NaN |
| Recovering from vertical | first vertical, then a non-vertical target | keep the yaw from the vertical pose; after recovery, recompute yaw/pitch per `h>1e-4`; angles and basis continuous, reproducible |
| Basis vector invariants | all valid cases above | `|R|=|U|=|F|=1`, `R·U=U·F=R·F=0`, all components finite, no NaN, repeated runs on the same input give identical results |
| CPU LookAt consistent with projection | the valid cases above | using the yaw/pitch written back by LookAt, call `zcsr_camera_3d_persp_project` to project Target; screen position consistent with forward direction/depth; no off-axis or sign mismatch |

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/02_camera_basis.svg">
  <img alt="Construction and handedness relation of the camera basis vectors" src="assets/camera/02_camera_basis.svg">
</picture>

### 4.3 Camera World Matrix

The matrix `C` from camera-local coordinates to world coordinates has as its columns the images of the camera's three local axes:

\[
C =
\begin{bmatrix}
r_x & u_x & -f_x & e_x \\
r_y & u_y & -f_y & e_y \\
r_z & u_z & -f_z & e_z \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

The camera looks along local `-Z`, so the third column is `-f`, not `+f`.

### 4.4 The View Matrix Is the Inverse of the Camera World Matrix

The upper-left `3x3` block of `C` consists of three orthogonal unit vectors and is an orthogonal matrix. The inverse of an orthogonal matrix equals its transpose. Thus:

\[
V = C^{-1} =
\begin{bmatrix}
r_x & r_y & r_z & -r \cdot e \\
u_x & u_y & u_z & -u \cdot e \\
-f_x & -f_y & -f_z & f \cdot e \\
0 & 0 & 0 & 1
\end{bmatrix}
\]

Expanding the last step term by term:

\[
-r \cdot e = -(r_xe_x + r_ye_y + r_ze_z)
\]

\[
-u \cdot e = -(u_xe_x + u_ye_y + u_ze_z)
\]

The third row is the transpose of `-f`, so the translation term is `+f · e`.

This is the complete derivation of "the View is the inverse of the camera world transform".

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/03_view_matrix.svg">
  <img alt="The View matrix and the three-dot-product form" src="assets/camera/03_view_matrix.svg">
</picture>

### 4.5 Three-Dot-Product Form

Equivalent formulation:

\[
x_v = r \cdot (P - e)
\]

\[
y_v = u \cdot (P - e)
\]

\[
z_v = -f \cdot (P - e)
\]

`z_v` is negated because the camera looks along `-Z`. In OpenGL view space, points in front of the camera satisfy `z_v < 0`, and the view depth is:

\[
depth = -z_v
\]

Do not treat `z_v` itself as depth. The sign of `z_v` carries the front/behind information; only after negation is it a positive distance.

### 4.6 Numerical Check

Take:

\[
e = (1, 1, 1)
\]

\[
P = (3, 4, -3)
\]

\[
r = (1, 0, 0),\qquad u = (0, 1, 0),\qquad f = (0, 0, -1)
\]

Displacement:

\[
P - e = (2, 3, -4)
\]

Three dot products:

\[
x_v = 2
\]

\[
y_v = 3
\]

\[
z_v = -f \cdot (P - e) = -4
\]

\[
depth = 4
\]

`z_v = -4 < 0`: the point is in front of the camera.

For `P = (3, 4, 5)`:

\[
P - e = (2, 3, 4)
\]

\[
f \cdot (P - e) = -4
\]

\[
z_v = -f \cdot (P - e) = +4
\]

`z_v = +4 > 0`: the point is behind the camera. This sign must not be guessed by intuition; it must be computed per `z_v = -f \cdot (P - e)`.

Two additional orientation intuitions:

- The eye point position is determined by `e = t − d f`; in this file, when `yaw = 0`, `f = (0, −sinθ, −cosθ)`, hence `e = (t_x, t_y + d sinθ, t_z + d cosθ)`, and `e = (0, 7.071, 7.071)` is the value on this side for `t = 0, d = 10, θ = 45°`. When the camera is placed on the target's `−Z` side, the sign of `e_z` flips; do not take the specific numbers on one side as a general conclusion.
- **Euler angles have four elements**: which axis to rotate about, world-fixed or body-local axes, application order, and angle unit. If any element is undeclared, `yaw = 30°` alone cannot reproduce the same pose. Quaternions may be used for large free rotations, continuous interpolation, and avoiding gimbal lock; quaternions do not resolve coordinate-system convention issues, nor can they replace the check of `R/U/F` basis correctness. The 3D orthographic and 3D perspective implementations each use an explicit yaw/pitch(/roll) order; the orders and axes differ between them (§5.3 and §5.4) and must not be interchanged.
- **Orbit parameterization**: an editor/inspection camera stores `target`, `distance`, and `yaw/pitch` (or a quaternion) → derive the line-of-sight direction `f` → `e = t − d f` → construct its own View from `r/u/f`. It describes "observing around the target point", not another projection identity; the target parameterization of `CAM_3D_ORTHO` is of this form.

### 4.7 Rotation Representations: Euler Angles and Quaternions

**The four elements of Euler angles.** A set of Euler angles uniquely determines a pose only after all four of the following are declared: the sequence of axes rotated about, whether each step is about a world-fixed axis or the body-local axis, the matrix application order, and the angle unit. If any element is missing, the same set of angle values cannot reproduce the same pose; the angle unit and parameter shape of any external interface are governed by a separate API contract, and trigonometric functions in the math formulas assume their arguments are in radians.

The explicit Euler convention for this engine's 3D cameras:

- `CAM_3D_ORTHO`: `yaw ψ` is about `+Y`; positive `pitch θ` means the eye point is above the target looking down; `roll φ` is about the line-of-sight axis; the basis vectors are constructed by the explicit component form in §5.3. The rolled basis `r', u'` is the 2D rotation of `r, u` in the plane perpendicular to the line of sight.
- `CAM_3D_PERSP`: first `yaw ψ`, then `pitch θ`, no roll; the view-space components are given by the explicit formulas in §5.4. If expressed with standard right-handed active rotation matrices `R_x(θ)`, `R_y(ψ)` (§3.4), this View rotation is written `R_x(θ) · R_y(−ψ)`; the sign of the `yaw` term is opposite to that of `R_y(+ψ)`, and the §5.4 component form governs the implementation.

**Euler angle failure conditions.** Under the yaw→pitch sequence, at `pitch = ±90°` yaw and roll degenerate into the same degree of freedom (gimbal lock), and the rank of the angular-velocity mapping drops at that point; continuous interpolation cannot use Euler angles there. Note: gimbal lock is a degeneracy at the interpolation/kinematics level and **does not mean** that `view_make` rejects the vertical pose — the closed-form Euler basis still gives a finite, orthonormal R/U/F at pitch = ±90 (see 763, 771), and the fixed GL orthographic light camera is built at pitch=90. `view_make` rejects only when the angles are non-finite, fov is out of range, or the rebuilt basis is degenerate (non-finite / length² deviating from 1 by more than ±2e-3 / dot product > 1e-3 / `F × R` tending to zero); on failure it does not write `out_view`; the guard is a degeneracy fallback, not a complete orthonormality check.

**Quaternions belong to the math layer only.** The quaternion definitions in this section describe mathematical properties of rotation representations; quaternion C types, functions, structs, enums, and interpolation APIs are `TARGET_UNIMPLEMENTED`, and conversion rules between them and the existing yaw/pitch/roll API are governed by a separate API contract. The implementation-side Euler convention is governed by §5.3, §5.4, and the component forms of each camera type; external angle units and interface shape are governed by a separate API contract and must not be derived from this section.

**Quaternion.** A unit quaternion `q = (w, x, y, z)` represents a rotation by angle `α` about the unit axis `u`:

\[
q = \left(\cos\frac{\alpha}{2},\; u\sin\frac{\alpha}{2}\right)
\]

The active rotation of a vector `v` (column vector, right-handed system) is `v' = q \, (0, v) \, q^{-1}`, where `q^{-1} = (w, −x, −y, −z)` (unit quaternion). Equivalent rotation matrix:

\[
R(q) =
\begin{bmatrix}
1-2(y^2+z^2) & 2(xy-wz) & 2(xz+wy) \\
2(xy+wz) & 1-2(x^2+z^2) & 2(yz-wx) \\
2(xz-wy) & 2(yz+wx) & 1-2(x^2+y^2)
\end{bmatrix}
\]

Quaternion multiplication (Hamilton):

\[
q_1 q_2 = \left(w_1w_2 - \mathbf v_1 \cdot \mathbf v_2,\;
w_1\mathbf v_2 + w_2\mathbf v_1 + \mathbf v_1 \times \mathbf v_2\right)
\]

Composition rule: apply `q_1` first, then `q_2`; the result is `q = q_2 q_1`, corresponding to matrix `R(q) = R(q_2) R(q_1)`. Quaternions satisfy that `q` and `−q` represent the same rotation (double cover); `|q| = 1` is a precondition of use; if `|q|` is near 0 or non-finite, reject, and normalize before use. The component order is unified as `q = (w, x, y, z)` (scalar first); if other docs or implementations in this repo use a different component order, it must be explicitly declared and converted in the interface contract, and must not be mixed directly.

**Slerp and near-coincident degeneracy handling.** For unit quaternions `q_0, q_1`, first compute `dot = q_0·q_1 = w_0w_1 + x_0x_1 + y_0y_1 + z_0z_1`. Because of the double cover, if `dot < 0`, first take `q_1 ← −q_1`, `dot ← −dot`, so interpolation takes the short path. If `dot` is close to 1 (e.g. `1 − dot < 10^{-4}`), use normalized linear interpolation nlerp:

\[
\operatorname{nlerp}(q_0,q_1;t)=\frac{(1-t)q_0+t q_1}{\lVert(1-t)q_0+t q_1\rVert},\quad t\in[0,1]
\]

Otherwise let `θ = arccos(clamp(dot, −1, 1))`:

\[
\operatorname{slerp}(q_0,q_1;t)=
\frac{\sin((1-t)\theta)}{\sin\theta}q_0+
\frac{\sin(t\theta)}{\sin\theta}q_1
\]

The Slerp result still needs a norm and non-finite check; when `θ` is near 0, one must not divide by the tending-to-zero `sinθ`.

Quaternions remove only the gimbal lock and interpolation problems of the Euler sequence; they do not change the coordinate system, axis mapping, or each camera type's own View definition; after obtaining the matrix from the quaternion, execution still follows the forward projection and inverse mapping flow of the corresponding camera type.

---

## 5. The Four Projection Identities

This section gives, per projection identity, an **independent and complete computation procedure**. Each camera type fixed consists of: parameters → coordinate conventions → own View → forward projection → inverse mapping → domain, invariants and failure conditions. The four share only algebraic relations (§6.1); they do not share a View, nor do they share a single projection implementation.

### 5.1 2D Similarity (`ZCSR_SPACE_2D_ORTHO` / `ZCSR_LINEAR_ENV_2D`)

**Own View:** the 2D similarity view `(c_x, c_y, p)`; no basis vectors, no matrix stack, no depth term.

**Implementation entry points (`include/zcsr/camera_2d.h` / `modules/camera_2d`):** `zcsr_camera_2d_world_to_px` forward projection, `zcsr_camera_2d_world_to_px_size` world length to pixel length, `zcsr_camera_2d_px_to_world` screen inverse transform, `zcsr_camera_2d_view_make` constructs `zcsr_camera_2d_view`; camera fields are `center_x`, `center_y`, `px_per_unit`, `view_w`, `view_h`.

**Coordinate system:** planar world axes `x/y` (2D uses no height term; there is no Z-up ground); screen origin at top-left; screen `y` points down; increasing world `+Y` corresponds to increasing screen `py` (same downward direction).

Forward projection:

\[
s_x = \frac{W}{2} + p\,(x - c_x)
\]

\[
s_y = \frac{H}{2} + p\,(y - c_y)
\]

Inverse mapping:

\[
x = c_x + \frac{s_x - W/2}{p}
\]

\[
y = c_y + \frac{s_y - H/2}{p}
\]

Properties:

- Horizontal and vertical share the same `p`.
- Preserves angles.
- Preserves length ratios.
- Parallel lines remain parallel.
- No depth term, no perspective divide.

The null space is zero-dimensional. The mapping is bijective with a unique inverse. Failure conditions are only `p <= 0`, viewport `W <= 0` or `H <= 0`, or a non-finite result.

**Size projection:** `zcsr_camera_2d_world_to_px_size(L) = L · p` (a scalar world length with `L >= 0`, independent of axis). Returns `0` when the camera is invalid, `L < 0`, `L` is non-finite, or the product is non-finite (a fail-closed posture consistent with `world_to_px`). Note that a legal zero-length input likewise yields `0.0f`, so the returned `0` by itself cannot distinguish failure; callers that need to distinguish the two should validate the camera through the bool entry point and treat non-positive derived sizes as non-drawable.

### 5.2 2.5D Height Shear (`ZCSR_SPACE_2_5D_SHEAR` / `ZCSR_LINEAR_ENV_2_5D`)

**Own View:** the height-shear view `(u, v) = (x − c_x, y − c_y − k z)`; no 3D basis vectors, no perspective divide, no clip/NDC.

**Implementation entry points (`include/zcsr/camera_2_5d.h` / `modules/camera_2_5d`):** `zcsr_camera_2_5d_world_to_px` forward projection, `zcsr_camera_2_5d_world_to_px_size` world length to pixel length, `zcsr_camera_2_5d_px_to_world_at_z` inverse mapping with known height, `zcsr_camera_2_5d_px_to_world_ground` ground inverse mapping, `zcsr_camera_2_5d_view_make` constructs `zcsr_camera_2_5d_view`; camera fields are `center_x`, `center_y`, `px_per_unit`, `height_shear`, `view_w`, `view_h`; the pitch angle is stored via `zcsr_camera_2_5d_set_pitch_deg` as `k = cot(theta)`.

**Coordinate system:** Z-up; ground `z = 0`; `y` is the ground depth; `z` is height; screen `y` points down. In the formulas of this subsection, `y` is ground depth and `z` is height; the switch to Y-up (`y` is height, `z` is ground depth) occurs only in §5.3.

**Implementation boundary:** the current `zcsr_camera_2_5d` has only an isotropic implementation with a single scalar `px_per_unit` (`p_x = p_y = p`); an independent vertical PPU `p_y` is a mathematical extension marked `TARGET_UNIMPLEMENTED`, and no `p_y` public API field or entry point is added. The anisotropic forms and the matrices/inverse expressions containing `p_x / p_y` below are used only for the algebraic comparison and bridge derivation in §6 and do not represent an existing implementation; the current implementation always substitutes `p_x = p_y = p = px_per_unit`.

General anisotropic form (mathematical extension, `TARGET_UNIMPLEMENTED`):

\[
s_x = \frac{W}{2} + p_x\,(x - c_x)
\]

\[
s_y = \frac{H}{2} + p_y\left[(y - c_y) - k\,z\right]
\]

The isotropic form is the special case `p_x = p_y = p`:

\[
s_x = \frac{W}{2} + p\,(x - c_x)
\]

\[
s_y = \frac{H}{2} + p\left[(y - c_y) - k\,z\right]
\]

**Size projection:** `zcsr_camera_2_5d_world_to_px_size(L) = L · p`, where `L >= 0` is a scalar world length in a screen-parallel plane (X / ground Y); it uses isotropic `p` and contains no height-shear `k` factor (the pixel length in the height `z` direction is determined by the `v` term of `world_to_px` as `p·k`). Returns `0` when the camera is invalid, `L < 0`, `L` is non-finite, or the product is non-finite (a fail-closed posture consistent with `world_to_px`). Note that a legal zero-length input likewise yields `0.0f`, so the returned `0` by itself cannot distinguish failure; callers that need to distinguish the two should validate the camera through the bool entry point and treat non-positive derived sizes as non-drawable.

Height shear coefficient:

\[
k = \cot\theta
\]

The external pitch is in degrees (`set_pitch_deg`); internally it is converted to radians for computation; `k = cosθ/sinθ = cotθ` is the ratio of two homogeneous quantities, world height / depth, and is dimensionless; `θ = 90°` is set explicitly by the setter to `k = 0` (and `ground_sin = 1` at the same time), without assuming that the floating-point `cot(π/2)` is exactly zero.

`theta = 90°` gives `k = 0`; `theta = 63.4°` gives `k = 0.5`; `theta = 45°` gives `k = 1`. The mathematical domain is `θ ∈ (0°, 90°]` (ensuring `k` is finite); `zcsr_camera_2_5d_set_pitch_deg` directly rejects non-finite pitch, or finite input falling outside `(0°, 90°]` (`pitch <= 0` or `pitch > 90`); the state remains unchanged, and there is no convenience clamp. This engine's product domain is `k ≥ 0`; non-finite or `< 0` `k` must be rejected. The code defines no explicit `k_max` constant; if an upper bound on the shear is desired, its numerical basis (the corresponding lower pitch bound and the range of finite `k`) must first be derived; a threshold must not be introduced out of thin air.

Matrix form:

\[
\begin{bmatrix}
s_x \\ s_y
\end{bmatrix}
=
\begin{bmatrix}
p_x & 0 & 0 \\
0 & p_y & -p_y k
\end{bmatrix}
\begin{bmatrix}
x \\ y \\ z
\end{bmatrix}
+
\begin{bmatrix}
W/2 - p_x c_x \\
H/2 - p_y c_y
\end{bmatrix}
\]

**Null space derivation:**

Solve `A v = 0`:

First row:

\[
p_x x = 0 \Longrightarrow x = 0
\]

Second row:

\[
p_y y - p_y k z = 0 \Longrightarrow y = k z
\]

Take `z = 1`:

\[
\ker A = span\{(0,\,k,\,1)\}
\]

This vector is the viewing direction. The matrix rank is 2 and the nullity is `3 - 2 = 1`.

Corollary: the preimage of a point on screen is a ray, not a point. A single pixel cannot determine `x`, `y`, `z` simultaneously. The inverse mapping must first fix the height, or intersect with a plane.

**Inverse mapping, with `z` known (anisotropic extension notation; the current implementation substitutes `p_x = p_y = p`):**

\[
x = c_x + \frac{s_x - W/2}{p_x}
\]

\[
y = c_y + \frac{s_y - H/2}{p_y} + k\,z
\]

The `k z` subtracted by the forward projection must be added back by the inverse mapping.

**Ground inverse mapping, `z = 0` (same as above; the current implementation substitutes `p_x = p_y = p`):**

\[
x = c_x + \frac{s_x - W/2}{p_x}
\]

\[
y = c_y + \frac{s_y - H/2}{p_y}
\]

Properties:

- Affine mapping, linear in `(x, y, z)`.
- No perspective divide.
- Parallel lines remain parallel.
- On the ground `z = 0`, angles and length ratios are preserved.
- Height changes only the screen vertical position, not the horizontal position.

Limits:

- 2.5D does not simulate the true `sin(theta)` ground compression; this is product semantics, not a geometric error.
- The algebraic relation between 2.5D and 3D orthographic is in §6; a single scalar PPU cannot match the ground scale of both projection identities simultaneously.

### 5.3 3D Orthographic (`ZCSR_SPACE_3D_ORTHO` / `ZCSR_LINEAR_ENV_3D_ORTHO`)

**Own View:** the View of `zcsr_camera_3d_ortho` (`zcsr_camera_3d_ortho_view`) is constructed from `target`, `yaw/pitch/roll`, `distance` via `zcsr_camera_3d_ortho_view_make`, yielding the rolled basis `r', u', f` (world vectors, with the target point as origin) and the eye point `e = t − d f`; it does not share a global View matrix, nor does it store a matrix stack.

**Implementation entry points (`include/zcsr/camera_3d_ortho.h` / `modules/camera_3d_ortho`):** `zcsr_camera_3d_ortho_project` forward projection and outputs the forward distance in the eye plane, `zcsr_camera_3d_ortho_screen_to_ground` ground inverse mapping, `zcsr_camera_3d_ortho_screen_to_plane` ray-plane inverse mapping, `zcsr_camera_3d_ortho_view_make` constructs `zcsr_camera_3d_ortho_view`; camera fields are `target_x/y/z`, `yaw_deg`, `pitch_deg`, `roll_deg`, `distance`, `ortho_size`, `view_w`, `view_h`.

**Coordinate system:** Y-up; ground `y = 0`; `z` is ground depth; `y` is height; screen `y` points down.

Basis vectors, first without roll:

\[
r = (\cos\psi,\,0,\,-\sin\psi)
\]

\[
f = (-\sin\psi\cos\theta,\,-\sin\theta,\,-\cos\psi\cos\theta)
\]

\[
u = r \times f
\]

Expanding the cross product:

\[
u = (-\sin\psi\sin\theta,\,\cos\theta,\,-\cos\psi\sin\theta)
\]

Check: when `psi = 0` and `theta = 0`, `u = (0, 1, 0)`, and the screen up direction is the world `+Y`.

Roll:

\[
r' = r\cos\phi + u\sin\phi
\]

\[
u' = -r\sin\phi + u\cos\phi
\]

This is a 2D rotation about the viewing axis, using `r` and `u` as the basis.

Eye point:

\[
e = t - d f
\]

Displacement of the world point relative to the target point:

\[
\Delta = P - t
\]

View-space coordinates:

\[
x_v = \Delta \cdot r'
\]

\[
y_v = \Delta \cdot u'
\]

\[
z_t = \Delta \cdot f
\]

Here `z_t` is the forward coordinate with the target point as origin. Depth:

\[
depth = d + z_t
\]

`depth <= 0` means the point is behind the eye plane and is rejected. `depth` is used only for culling and sorting, not as a perspective denominator.

**The three semantics of `ortho_size` and the aspect formula.** `ortho_size` is not a unified quantity across APIs; its semantics must be declared first, and the three semantics must not be mixed:

| Semantics | Given parameters | Pixels per unit | Visible half-width / half-height | Notes |
|---|---|---|---|---|
| Vertical half-height `S_v` | `ortho_size = S_v` | `s = H/(2S_v)`, the same `s` is reused horizontally | `half_width = S_v·W/H`, `half_height = S_v` | Deriving `s` horizontally from `H` alone is the correct result; the aspect ratio has already been canceled by `W/2` and `half_width`, it is not a missing aspect multiply |
| Horizontal half-width `S_h` | `ortho_size = S_h` | `s = W/(2S_h)`, the same `s` is reused vertically | `half_width = S_h`, `half_height = S_h·H/W` | The vertical value follows from the aspect ratio; a vertical mismatch would occur only if `s = H/(2S_h)` were misused |
| Independent range | Separate `half_width` and `half_height` (or view-space `[l,r]×[b,t]`) | `s_x = W/(r-l)`, `s_y = H/(t-b)`, the two may differ | `half_width=(r-l)/2`, `half_height=(t-b)/2` | Aspect ratio is not enforced; pixels are isotropic only when `s_x = s_y`; when anisotropic, the respective scales must be used in upload and picking |

Unified form: `s_x = (W/2)/half_width`, `s_y = (H/2)/half_height`. Under the vertical half-height definition `half_width = S_v·W/H`, hence `s_x = (W/2)/(S_v·W/H) = H/(2S_v) = s_y`; this is the algebraic reason that "using H alone" holds. Under the horizontal half-width definition `half_height = S_h·H/W`, hence `s_y = W/(2S_h)`. The current `zcsr_camera_3d_ortho` uses the vertical half-height definition: `ortho_size = S_v`, `scale s = H/(2·ortho_size)`, screen mapping `px = W/2 + x_v·s`, `py = H/2 − y_v·s`; reusing the same `s` horizontally is the correct formula under this definition. `view_make` rejects when `ortho_size <= 0`, `distance < 0`, or viewport `W <= 0` / `H <= 0` (the viewport is integer pixels; there is no non-finite viewport-parameter branch); `distance = 0` is legal (`e = t`; R/U/F are still constructed from independent Euler angles and do not fail); it is not an unconditional rejection of `distance <= 0`. In addition, `view_make` validates the eye point / reconstructed basis degeneracy fallback: non-finite, length² deviating from 1 by more than ±2e-3, pairwise dot product > 1e-3, or basis cross product `|F×R|² < 1e-12`; if any condition fails, it returns false and does not write `out_view`; this guard is a degeneracy fallback, not a complete orthonormal check; closed-form Euler vertical pitch = ±90 remains legal. The orthographic `project` / `world_to_px` performs only screen mapping and camera forward depth (rejecting points behind the eye plane when `depth <= 0`), and does not perform near/far clipping; its success does not mean the point falls within the rendering depth range of the binding layer; near/far belong to the rendering frustum constraints of the binding layer. If a caller supplies the parameter as full height `h`, first convert `S_v = h/2`, in which case `s = H/h`; the two definitions differ by a factor of 2 and must not be mixed.

**Multi-aspect acceptance anchors (`CONFIRMED_MATH`, vertical half-height definition).** Take `S_v = 5`, `H = 1080`, then `ppu = 1080/(2×5) = 108`; with `W = 1920` likewise `ppu = 108`; for `3440×1440` with the same `S_v = 5`, `ppu = 1440/(2×5) = 144`. The visible world range is as follows (half-width = `S_v·W/H`, half-height = 5, full width = `10·W/H`, full height = 10):

| Aspect ratio | Viewport W×H | ppu | Visible half-width | Visible half-height | Visible full width | Visible full height |
|---|---|---|---|---|---|---|
| 1:1 | 1080×1080 | 108 | 5.0000 | 5 | 10.0000 | 10 |
| 4:3 | 1440×1080 | 108 | 6.6667 | 5 | 13.3333 | 10 |
| 16:9 | 1920×1080 | 108 | 8.8889 | 5 | 17.7778 | 10 |
| 21:9 | 2520×1080 | 108 | 11.6667 | 5 | 23.3333 | 10 |
| 5:4 (non-standard example) | 1350×1080 | 108 | 6.2500 | 5 | 12.5000 | 10 |
| 43:18 (3440×1440, non-standard) | 3440×1440 | 144 | 11.9444 | 5 | 23.8889 | 10 |

The four boundaries of the orthographic box in view space are fully determined by the viewport and `ortho_size` (this module uses the vertical half-height definition):

\[
l = -\text{halfWidth},\quad r = +\text{halfWidth},\quad
b = -\text{ortho\_size},\quad t = +\text{ortho\_size}
\]

where `halfWidth = ortho_size · W / H`. `l, r, b, t` are the camera view-space coordinate boundaries; a negative `z_v` denotes in front of the camera.

**near/far and orthographic matrix ownership (camera module vs binding layer):** `zcsr_camera_3d_ortho` itself **does not hold** `near` / `far` fields (see `include/zcsr/camera_3d_ortho.h`); the near clip `n > 0` and far clip `f_c > n` are supplied by the binding layer when binding through `zcsr_linear_space_bind_3d_ortho(camera, near_z, far_z, out)`. The orthographic projection matrix `P_ortho` is generated by `ortho_projection` in the binding layer `modules/linear_space/linear_binding.c` and enters the neutral 3D binding via `include/zcsr/linear_space/runtime_binding.h`; the camera module owns only its own basis vectors, View, and forward/inverse mapping, and does not generate a clipping matrix. If the caller supplies a full height `h`, first convert `ortho_size = h / 2` before using this group of formulas.

Screen mapping:

\[
s_x = \frac{W}{2} + x_v s
\]

\[
s_y = \frac{H}{2} - y_v s
\]

The vertical axis uses a minus sign. `y_v` is positive upward, while screen `y` is positive downward; if the sign were reversed, the image would be mirrored top-to-bottom.

**Orthographic projection matrix (a product of the binding layer, equivalent to the screen mapping above, for use by the matrix pipeline):** this matrix is generated by the binding-layer `ortho_projection`; the camera module does not hold `n / f_c`, nor does it output a clipping matrix. Under the convention of right-handed camera space, camera looking toward `−Z`, `n > 0`, `f_c > n`, and visible `z_v ∈ [−f_c, −n]`, take the orthographic box `[l, r] × [b, t] × [−f_c, −n]`:

\[
P_{ortho} =
\begin{bmatrix}
\dfrac{2}{r-l} & 0 & 0 & -\dfrac{r+l}{r-l} \\[4pt]
0 & \dfrac{2}{t-b} & 0 & -\dfrac{t+b}{t-b} \\[4pt]
0 & 0 & -\dfrac{2}{f_c-n} & -\dfrac{f_c+n}{f_c-n} \\[4pt]
0 & 0 & 0 & 1
\end{bmatrix}
\]

The fourth row keeps `w_clip = 1`, so there is no perspective divide; the third row maps `z_v = −n` to `z_ndc = −1` and `z_v = −f_c` to `z_ndc = +1`. Orthographic does not lack depth; `z_ndc` is simply linear in `depth` (§7.2).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/09_ortho_box_and_ortho_size.svg">
  <img alt="Orthographic box boundaries, ortho_size definition, and pixels per unit" src="assets/camera/09_ortho_box_and_ortho_size.svg">
</picture>

For the comparison of projection lines, frusta, and near/far between orthographic and perspective projection, see figure 04 in §5.4 (its left panel is the orthographic box and `ortho_size` definition of this section; the right panel is perspective).

**Ground 2x2 mapping:**

Take the ground basis vectors `e_1 = (1,0,0)` and `e_2 = (0,0,1)`. The image of a direction on screen:

\[
v \longmapsto \left( s\,(r' \cdot v),\; -s\,(u' \cdot v) \right)
\]

When `psi = 0`, `phi = 0`:

`e_1`: `r · e_1 = 1`, `u · e_1 = 0`, image is `(s, 0)`.

`e_2`: `r · e_2 = 0`, `u · e_2 = -sin(theta)`, image is `(0, s sin(theta))`.

Therefore:

\[
A_{3D} =
\begin{bmatrix}
s & 0 \\
0 & s\sin\theta
\end{bmatrix}
\]

The two singular values are `s` and `s sin(theta)`, respectively. This is the foundation for all subsequent bridge conclusions.

Geometric intuition: the camera's screen-up vector `u = (−sinψ sinθ, cosθ, −cosψ sinθ)` has a `sinθ` component in the horizontal plane and a `cosθ` component along the height axis. Therefore moving 1 unit along the ground depth projects onto the screen-up direction `u` only as `sinθ`; the horizontal `r` is unaffected by pitch and remains 1. The larger the pitch angle (the closer to top-down), the closer `sinθ` is to 1 and the weaker the ground compression; as `θ → 0`, the ground-depth direction degenerates in rank, the orthographic bridge does not hold, and it must be rejected.

Domain and failure conditions: reject `depth <= 0`; reject `ortho_size <= 0`, viewport `W <= 0` or `H <= 0`, or a non-finite result; reject inverse mapping when `|N·D|` tends to zero or `λ < 0`.

**Inverse mapping: ray-plane intersection.**

All rays of an orthographic camera share the same direction:

\[
D = f
\]

The origin varies with the pixel: let `a = (s_x − W/2)/s`, `b = (H/2 − s_y)/s`; both are world-unit offsets within the camera plane (not pixel offsets without sign adjustment):

\[
O = e + r' a + u' b
\]

The plane is defined by a point `P_0` and a normal `N`. Intersection parameter:

\[
\lambda = \frac{N \cdot (P_0 - O)}{N \cdot D}
\]

Rejection conditions:

- `|N · D|` tends to zero: the ray is parallel to the plane.
- `lambda < 0`: the intersection is in the reverse direction of the ray.
- Non-finite result.

### 5.4 3D Perspective (`ZCSR_SPACE_PERSPECTIVE` / `ZCSR_LINEAR_ENV_3D_PERSPECTIVE`)

**Own View:** yaw→pitch rotation about `eye` (no roll); `x_v, y_v, z_v` are obtained directly from `Δ = P − e`; `depth = −z_v`. Unlike 3D orthographic, there is no `target` normalized basis here, and no `distance`.

**Implementation entry points (`include/zcsr/camera_3d_persp.h` / `modules/camera_3d_persp`):** `zcsr_camera_3d_persp_look_at` writes back yaw/pitch from a target point, `zcsr_camera_3d_persp_project` perspective forward projection, `zcsr_camera_3d_persp_screen_to_ground` / `screen_to_plane` ray inverse mapping, `zcsr_camera_3d_persp_billboard` screen-aligned quad estimation, `zcsr_camera_3d_persp_view_make` constructs `zcsr_camera_3d_persp_view`; camera fields are `eye_x/y/z`, `yaw_deg`, `pitch_deg`, `fov_y_deg`, `near_z`, `far_z`, `view_w`, `view_h`. `view_make` failure conditions: when the eye point / reconstructed basis is degenerate (non-finite, length² deviating from 1 by more than ±2e-3, pairwise dot product > 1e-3, or basis cross product `|F×R|² < 1e-12`), it returns false and does not write `out_view`; this guard is a degeneracy fallback, not a complete orthonormal check; closed-form Euler vertical pitch = ±90 remains legal.

**Coordinate system:** Y-up; ground `y = 0`; the camera looks toward `-Z` when `yaw = 0`; screen `y` points down.

World to view space: first yaw about `Y`, then pitch about `X`:

\[
x_1 = \Delta_x\cos\psi - \Delta_z\sin\psi
\]

\[
z_1 = \Delta_x\sin\psi + \Delta_z\cos\psi
\]

\[
x_v = x_1
\]

\[
y_v = \Delta_y\cos\theta - z_1\sin\theta
\]

\[
z_v = \Delta_y\sin\theta + z_1\cos\theta
\]

The camera looks toward `-Z`, so:

\[
depth = -z_v
\]

Focal-length scale:

\[
q = \frac{1}{\tan(\mathrm{fov\_y}/2)}
\]

Screen mapping:

\[
s_x = \frac{W}{2} + \frac{q\,x_v}{depth}\cdot\frac{H}{2}
\]

\[
s_y = \frac{H}{2} - \frac{q\,y_v}{depth}\cdot\frac{H}{2}
\]

Both rows use `H/2`, not `W/2` and `H/2`.

**Implementation contract (`CONFIRMED_MATH` baseline):** `include/zcsr/camera_3d_persp.h` declares the screen as `y-down, origin top-left`; `world_to_view` keeps yaw about `+Y`, pitch about X, `depth = −z_v`; `zcsr_camera_3d_persp_look_at` returns `bool`, and implements: failure when `|D|^2 <= 1e-12` retains the old fields; `h > 1e-4` recomputes yaw/pitch; `h <= 1e-4` retains the previous valid yaw (0 for the first time vertical). `zcsr_camera_3d_persp_project` maps both horizontal and vertical by `H/2`, vertically `H/2 − (q·y_v/depth)·H/2`; `screen_to_ground` / `screen_to_plane` / `billboard` are the corresponding unprojection and screen-size estimation.

**Off-axis acceptance criterion:** take `eye=(0,0,0)`, `R=(1,0,0)`, `U=(0,1,0)`, `F=(0,0,−1)`, viewport `W=1920, H=1080`, `fov_y=60°`, view-space point `P_view=(1,1,−10)`. Per the definition of this section (both axes use `H/2`, screen top-left origin, `y` downward with a minus sign), `q = 1/tan30° = 1.7320508`, `depth = 10`; the canonical expectation is `x = 960 + (q·1/10)·540 ≈ 1053.53`, `y = 540 − (q·1/10)·540 ≈ 446.47`; if a bottom-left origin were used instead (`y` upward), the same projection would give `y ≈ 633.53`. This set of values, with acceptance tolerance 0.02, serves as the `CAM_3D_PERSP` forward-projection acceptance anchor.

Derivation:

The horizontal half-angle satisfies:

\[
\tan(\mathrm{fov\_x}/2) = aspect \cdot \tan(\mathrm{fov\_y}/2)
\]

The number of pixels per unit tangent horizontally:

\[
\frac{W/2}{\tan(\mathrm{fov\_x}/2)}
=
\frac{W/2}{aspect \cdot \tan(\mathrm{fov\_y}/2)}
=
\frac{W/2}{(W/H)\tan(\mathrm{fov\_y}/2)}
=
\frac{H/2}{\tan(\mathrm{fov\_y}/2)}
=
q \cdot \frac{H}{2}
\]

The horizontal and vertical pixel radii are the same number. Using `W/2` as the horizontal coefficient stretches the image horizontally by a factor of `W/H`.

Projection matrix:

\[
P_{proj} =
\begin{bmatrix}
\dfrac{q}{aspect} & 0 & 0 & 0 \\
0 & q & 0 & 0 \\
0 & 0 & -\dfrac{f_c+n}{f_c-n} & -\dfrac{2f_cn}{f_c-n} \\
0 & 0 & -1 & 0
\end{bmatrix}
\]

The fourth row gives:

\[
w_{clip} = -z_v = depth
\]

The perspective divide is division by depth. The `z_ndc = clip.z / clip.w` obtained by division is **NDC depth** (`ndc_z`), not the view depth `depth = −z_v`, nor a depth-buffer value; before writing to the depth buffer it must still be mapped according to the backend profile's `clip_depth_min/max` and the viewport depth range (§7.2, §12).

Depth clipping:

- Near plane `z_v = -n`, `z_ndc = -1`.
- Far plane `z_v = -f_c`, `z_ndc = +1`.
- Reject when `depth <= n` or `depth > f_c`.

The above half-open interval `near < depth ≤ far` is an intentional contract (near plane excluded, far included) and must not be changed to a two-sided inclusive interval. The three layers are separated: parameter legality `0 < near < far`, `0° < fov_y < 180°` (validated by `view_make` / `set_clip`); forward-projection visible depth (`project` rejects according to the half-open interval); inverse-mapping ray intersection (`screen_to_plane` does not re-check near/far).

Properties:

- Preserves cross ratios.
- Parallel lines generally do not remain parallel; lines parallel to the viewing direction meet at a vanishing point.
- Does not preserve length ratios.
- Screen size varies with depth; the ratio is `1 / depth`.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/04_orthographic_vs_perspective.svg">
  <img alt="Comparison of orthographic and perspective projection" src="assets/camera/04_orthographic_vs_perspective.svg">
</picture>

**Inverse mapping and picking:**

Convert mouse pixel to NDC (OpenGL NDC `y` upward):

\[
x_{ndc} = 2\frac{m_x - v_x}{v_w} - 1
\]

\[
y_{ndc} = 1 - 2\frac{m_y - v_y}{v_h}
\]

If the backend uses a `y`-down NDC (e.g. the common Vulkan convention; GL, D3D12, Metal NDC y is upward), the second expression becomes:

\[
y_{ndc} = 2\frac{m_y - v_y}{v_h} - 1
\]

This is part of the backend profile and must not be mixed within the same projection pipeline.

Invert-transform the near and far NDC points and perform homogeneous division to obtain the world near point and far point.

Perspective ray:

\[
O = e
\]

\[
D = normalize(P_{far} - e)
\]

---

## 6. Relations Among Projection Identities and Bridging

### 6.1 Algebraic Inclusion Relations

- 2D: the algebraic special case of `2.5D` at `k = 0` and `p_x = p_y` (it does not constitute the same camera type or the same parameter branch).
- Isotropic 2.5D: `p_x = p_y`, the implementation form of the current single scalar `px_per_unit` for `zcsr_camera_2_5d`.
- Anisotropic 2.5D (mathematical extension, `TARGET_UNIMPLEMENTED`): `p_y = p_x sin(theta)`, `k = cot(theta)`, `c_y = t_z − cot(theta) t_y`.
- 3D orthographic: under `yaw = 0`, `roll = 0`, `pitch = theta`, algebraically equivalent to the anisotropic 2.5D above. This equivalence is a mathematical-extension conclusion, not a conclusion of the current isotropic implementation; it uses the coordinate relabeling `(x, y, z)_2.5 ↔ (x, z, y)_3D` described in §2.2 (det = −1, screen measure identical), not a handedness-preserving rotational mapping.
- 3D perspective: introduces `1 / depth` and `w` on top of the algebra of 3D orthographic.

These relations explain "why the four projection identities can share math tools"; they are not used to merge camera types or share a View. The domain, singular values, null space, View semantics, and carrier requirements of the four projection identities remain different.

### 6.2 Impossibility of a Single-Scalar PPU

Place the 3D orthographic at `psi = 0`, `phi = 0`. On the ground `y = 0`, the ground depth is `z`. The target is `t = (t_x, t_y, t_z)`.

The vertical coordinate of 3D orthographic:

\[
s_y^{3D} =
\frac{H}{2} + s\left[(z - t_z)\sin\theta - (y - t_y)\cos\theta\right]
\]

On the ground `y = 0`:

\[
s_y^{3D} =
\frac{H}{2} + s\left[(z - t_z)\sin\theta + t_y\cos\theta\right]
\]

For the same point, 2.5D uses ground depth `y_l = z` and height `z_l = 0`:

\[
s_y^{2.5D} =
\frac{H}{2} + p\left[(z - c_y) - k \cdot 0\right]
=
\frac{H}{2} + p\left[(z - c_y)\right]
\]

For the two to be equal for all `z`, the coefficient of `z` must be equal:

\[
p = s\sin\theta
\]

The constant term gives:

\[
-p c_y = -s\sin\theta\,t_z + s\cos\theta\,t_y
\]

\[
c_y = t_z - \cot\theta\,t_y
\]

The height term, for nonzero `y`:

\[
-p k = -s\cos\theta
\]

Substituting `p = s sin(theta)`:

\[
k = \frac{s\cos\theta}{s\sin\theta} = \cot\theta
\]

Along the vertical axis, the solution is unique:

\[
p = s\sin\theta,\qquad k = \cot\theta,\qquad c_y = t_z - \cot\theta\,t_y
\]

But the horizontal axis requires:

\[
p = s
\]

because 2.5D's `s_x = W/2 + p(x - c_x)`, while 3D orthographic's `s_x = W/2 + s(x - t_x)`.

Thus one must simultaneously satisfy:

\[
p = s
\]

\[
p = s\sin\theta
\]

There is no solution except `sin(theta) = 1`.

Expressed via singular values:

\[
A_{3D} = diag(s,\; s\sin\theta)
\]

\[
A_{2.5D} = diag(p,\; p)
\]

The two sets of singular values must be term-by-term identical:

\[
p = s,\qquad p = s\sin\theta
\]

So a single scalar PPU cannot match a tilted 3D orthographic exactly. Any single-scalar "multiply by a coefficient" fix can align only one axis; the other axis errs by `1 / sin(theta)`. This is not a code error but the capability boundary of the current single-scalar `px_per_unit` (isotropic) 2.5D camera.

### 6.3 Anisotropic Bridge (Mathematical Extension, `TARGET_UNIMPLEMENTED`)

Under the mathematical-extension assumption of "adding a longitudinal PPU to 2.5D, allowing `p_x != p_y`" (the current API has no such capability; no new `p_y` field is added), when `yaw = 0`, `roll = 0`, `pitch = theta`, it can be bridged exactly in algebra as:

\[
p_x = s
\]

\[
p_y = s\sin\theta
\]

\[
k = \cot\theta
\]

\[
c_y = t_z - \cot\theta\,t_y
\]

where `t_z` is the ground-depth target of the 3D scene, and `t_y` is the height target of the 3D scene.

Substituting into the 2.5D formula:

\[
s_y =
\frac{H}{2} + s\sin\theta\left[(z - t_z + \cot\theta\,t_y) - \cot\theta\,y\right]
\]

Expanding:

\[
s_y =
\frac{H}{2} + s\left[(z - t_z)\sin\theta - (y - t_y)\cos\theta\right]
\]

Term-by-term identical to 3D orthographic. Horizontally:

\[
s_x = \frac{W}{2} + s(x - t_x)
\]

Also identical to 3D orthographic.

So under the anisotropic mathematical-extension assumption, this bridge is exact with zero error; the cost is one extra float of longitudinal PPU in 2.5D, and the ground is no longer isotropic. This capability is not yet implemented (`TARGET_UNIMPLEMENTED`). The current isotropic implementation takes Scheme B (`p = s·sin(theta)`, `k = cot(theta)`): the depth and height terms are term-by-term identical to 3D orthographic, while the horizontal axis is compressed by `sin(theta)`; the bridge allows only the restricted slice `yaw = 0`, `roll = 0`, `theta ∈ (0°, 90°]`, and cannot claim agreement with 3D orthographic in all directions or under arbitrary pose.

**Vertical-axis formulas, the general yaw form, and the numerical self-check for the two axis mappings.** Let the 2.5D world point be `(x_2, y_2, z_2)`, target `t_2 = (t_x, t_y, t_z)` (`y_2` ground depth, `z_2` height), and the 3D orthographic world point be `(x_3, y_3, z_3)`, target `t_3`. For 3D orthographic under `roll = 0`, general `yaw = ψ`, `pitch = θ`:

\[
r=(\cos\psi,0,-\sin\psi),\qquad
f=(-\sin\psi\cos\theta,-\sin\theta,-\cos\psi\cos\theta)
\]

\[
u=r\times f=(-\sin\psi\sin\theta,\ \cos\theta,\ -\cos\psi\sin\theta)
\]

Let the view-space vertical coordinate be `y_v = u · (P_3 − t_3)` (`u` is orthogonal to `f`, `u · f = 0`, so the constant term depends only on the target); the screen vertical coordinate is `s_y^{3D} = H/2 − s y_v`. Expanding gives the general form:

\[
y_v=-\sin\psi\sin\theta\,(x_3-t_{x3})+\cos\theta\,(y_3-t_{y3})-\cos\psi\sin\theta\,(z_3-t_{z3})
\]

\[
s_y^{3D}=\frac{H}{2}+s\left[\sin\psi\sin\theta\,(x_3-t_{x3})-\cos\theta\,(y_3-t_{y3})+\cos\psi\sin\theta\,(z_3-t_{z3})\right]
\]

* **Existing mapping M1 (restricted mathematical comparison bridge):** `(x_3,y_3,z_3)=(x_2,z_2,y_2)`, `t_3=(t_x,t_z,t_y)`. Substituting into the general form:

\[
s_y^{3D}=\frac{H}{2}+s\left[\sin\psi\sin\theta\,(x_2-t_x)-\cos\theta\,(z_2-t_z)+\cos\psi\sin\theta\,(y_2-t_y)\right]
\]

  At `ψ = 0` it reduces to `s_y = H/2 + s[(y_2−t_y)\sin\theta − (z_2−t_z)\cos\theta]`, term-by-term identical to 2.5D's `s_y = H/2 + p_y[(y_2−c_y)−k z_2]`, corresponding to `p_y = s\sin\theta`, `k = \cot\theta`, `c_y = t_y − \cot\theta\,t_z` (written in 2.5D target coordinates; equivalent to the 3D target form `c_y = t_{z3} − \cot\theta\,t_{y3}` above in §6.3, since `t_{y3}=t_z`, `t_{z3}=t_y`).

* **Handedness-preserving alternative mapping M2:** `(x_3,y_3,z_3)=(x_2,z_2,−y_2)`, `t_3=(t_x,t_z,−t_y)`. Substituting into the general form:

\[
s_y^{3D}=\frac{H}{2}+s\left[\sin\psi\sin\theta\,(x_2-t_x)-\cos\theta\,(z_2-t_z)-\cos\psi\sin\theta\,(y_2-t_y)\right]
\]

  At `ψ = 0` it reduces to `s_y = H/2 − s[(y_2−t_y)\sin\theta + (z_2−t_z)\cos\theta]`. If forced into height-shear form, it requires `p_y = −s\sin\theta`, `k = −\cot\theta`, `c_y = t_y + \cot\theta\,t_z`, which fall outside the 2.5D product domain `p_y > 0, k ≥ 0`; it therefore serves only as an alternative mathematical explanation and does not enter the existing bridge.

**General yaw degeneracy condition:** the 2.5D height shear contains only `y_2`, `z_2`, not `x_2`. The general form shows that the coefficient by which the horizontal `x_2` enters `s_y` is `s\sin\psi\sin\theta`; for it to vanish for arbitrary `x_2`, one must have `sinψ sinθ = 0`. Since `θ ∈ (0°, 90°]`, only `ψ = 0°` or `180°` remain; `ψ = 180°` flips the sign of the ground-depth coefficient `cosψ`, and the bridge parameters with positive-sign `p_y` cannot be reused. Therefore the existing M1 restricted bridge allows only `ψ = 0°` (together with `roll = 0`, `θ ∈ (0°, 90°]`); any yaw with `sinψ ≠ 0` lets the horizontal axis enter the vertical axis, which the 2.5D height shear cannot absorb, and the adapter must reject rather than project silently.

**Numerical self-check.** Take `s = 108`, `θ = 45°`, 2.5D target `t_2 = (0, 2, 3)`, 2.5D point `P_2 = (0, 5, 7)`, i.e. `Δy_2 = 3`, `Δz_2 = 4`, `\sin45° = \cos45° = 0.70710678`:

| Mapping | 3D target `t_3` | 3D point `P_3` | 3D view vertical coordinate `y_v` | Screen vertical offset `s_y − H/2` |
|---|---|---|---|---|
| M1 existing mapping `(x,z,y)` | `(0, 3, 2)` | `(0, 7, 5)` | `0.70710678` | `−s y_v ≈ −76.37 px` |
| M2 handedness-preserving mapping `(x,z,−y)` | `(0, 3, −2)` | `(0, 7, −5)` | `4.94974747` | `−s y_v ≈ −534.57 px` |

Rechecking with the bridge parameters under M1: `p_y = 108*0.70710678 = 76.367532`, `k = 1`, `c_y = t_y − cotθ t_z = 2 − 3 = −1`, `s_y − H/2 = 76.367532*[(5 − (−1)) − 1*7] = −76.367532 px`, consistent with the table above. The M2 `−534.57 px` is not a numerical error; it results from the handedness-preserving mapping pairing the 2.5D height axis with 3D `−y`, which flips the vertical-axis term and superposes the ground-depth term; it proves the two mappings cannot share the same set of bridge parameters.

### 6.4 Product Conventions and Trade-offs

If the product requires the 2.5D ground to remain isotropic `p_x = p_y = p`, then only one commitment can be chosen:

- Preserve horizontal and height: `p = s`, `k = cos(theta)`. Horizontal correct, height correct, ground depth uncompressed; depth differs from 3D orthographic by `1 / sin(theta)`.
- Preserve depth and height: `p = s sin(theta)`, `k = cot(theta)`. Depth correct, height correct; horizontal compressed to `sin(theta)`.
- Mix `p = s`, `k = cot(theta)`: horizontal correct; both depth and height are large by `1 / sin(theta)`. This is the only inconsistent combination.

The product may choose one of these, but cannot claim they equal 3D orthographic exactly in all directions. Exact agreement across directions requires anisotropic PPU (mathematical extension, `TARGET_UNIMPLEMENTED`); otherwise one must accept compression in some direction.

**Trade-off between schemes and the positioning of the "one-line fix":** there is no fix that changes only a single coefficient to coincide exactly with 3D orthographic in all directions; a single scalar `p` can align only some directions. The current implementation takes Scheme B (`p = s sin(theta)`, `k = cot(theta)`), which aligns depth and height and compresses the horizontal axis by `sin(theta)`. If the product switches to Scheme A (`p = s`, `k = cos(theta)`), both `p` and `k` must be changed together; one cannot touch only one of them. Scheme A is a legitimate product choice and is retained in this section. Exact coincidence across directions requires anisotropic PPU (`TARGET_UNIMPLEMENTED`). Whether coincidence is exact is a product-contract question (see `CAMERA_ARCHITECTURE.md` §4.2), not a matter of adding one coefficient to the code.

### 6.5 Module Boundary of the Bridge

The 2.5D bridge is a restricted adapter, not a fifth camera type, and not part of the 3D orthographic type.

Constraints:

- Accept only `yaw = 0`, `roll = 0`, `pitch in (0, 90]`.
- Nonzero yaw or roll must be rejected; projection must not be silent.
- The axis mapping, signs, and `c_y` conversion are allowed to occur once only, inside the adapter.
- The adapter outputs 2.5D parameters; it does not change the 2.5D formulas themselves.
- The 3D orthographic module still owns its basis vectors, depth, and inverse mapping; the 2.5D module still owns its null space and ground semantics.

---

## 7. Clipping, NDC, and Depth

### 7.1 Clipping Before the Divide

The homogeneous clipping criterion is:

\[
-w_c \le x_c \le w_c
\]

\[
-w_c \le y_c \le w_c
\]

\[
-w_c \le z_c \le w_c
\]

Clipping must be completed before the perspective divide.

Counterexample:

Take a point in camera space, `z_v = +1`, located behind the eye; `x_v = 0.5`.

After perspective projection:

\[
w_c = -z_v = -1
\]

\[
x_c = 0.5q
\]

If the divide is done first:

\[
x_{ndc} = \frac{0.5q}{-1} = -0.5q
\]

It falls inside `[-1, 1]` and is wrongly judged visible.

If clipping is done first:

\[
x_c = 0.5q > 0 > w_c = -1
\]

It is clipped out directly, correctly.

Dividing by a negative number flips the sign. Sign information is lost after the divide, so the order cannot be reversed. Primitives crossing a camera plane (primitives whose `w_c` changes sign) especially must not lose the homogeneous `w` before the divide.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/05_clip_and_ndc.svg">
  <img alt="Clip to NDC: clip first, then perspective divide" src="assets/camera/05_clip_and_ndc.svg">
</picture>

### 7.2 Depth Nonlinearity

Under the OpenGL default depth range `[-1, 1]`:

\[
z_{ndc} =
\frac{f_c+n}{f_c-n}
-
\frac{2f_cn}{(f_c-n)\,depth}
\]

It contains `1 / depth`, so it is nonuniform.

Take `n = 0.1`, `f_c = 1000`:

- `depth = 1`: `z_ndc = 0.80018`.
- `depth = 2`: `z_ndc = 0.90019`.
- `depth = 500`: `z_ndc = 0.99980`.
- `depth = 501`: `z_ndc = 0.99980`.

Within the first meter, `z_ndc` changes by about `0.1000`; one meter beyond five hundred meters, the precise difference in `z_ndc` is about `7.985e-7` (about `8.0e-7`), a ratio of about `1.2e5` times.

Mapping `z_ndc` (NDC depth, `ndc_z`) to a depth-buffer value must be computed according to the backend profile's clip depth range and viewport depth range; one must not default to the single GL `[-1,1] → [0,1]` mapping:

\[
d_{win} = d_{near} + (d_{far}-d_{near})\cdot
\frac{z_{ndc}-\text{clip\_depth\_min}}{\text{clip\_depth\_max}-\text{clip\_depth\_min}}
\]

With GL defaults `clip_depth_min=-1`, `clip_depth_max=+1`, and default viewport depth range `d_near=0, d_far=1`:

\[
d_{buf} = \frac{z_{ndc}+1}{2}
\]

If the backend uses a `[0,1]` clip depth (the common reference convention for Vulkan/D3D12/Metal) and the viewport depth range is still `[0,1]`, then `d_buf = z_ndc`. `z_ndc` is the post-divide NDC quantity, and `d_buf` is the stored depth-buffer value; neither is view depth `depth = −z_v`.

**Depth fields of `env_3d_ortho` / `env_3d_perspective` (field semantics; backend adaptation is a reference convention).** The CPU oracle of both 3D envs computes `clip = projection · view · world`, then writes `clip.z / clip.w` to `out_screen->depth`; this quantity is the NDC depth `ndc_z`, not `view_depth = −z_v`, nor the depth-buffer value `d_buf`. `zcsr_linear_env_3d_ortho` and `zcsr_linear_env_3d_perspective` uniformly return `ndc_z` (under the declared clip-depth convention), do not change with backend switching, and are not directly used as GL/Vulkan/D3D12/Metal depth-buffer values. The backend adaptation layer maps that `ndc_z` to the target depth range, the clear/compare, and the projection-matrix Z row according to the profile; the GL rule is Clip `[-1,1]`, Depth Range `[0,1]`, and other backends are `DEFERRED` reference slots (the coordinator enum retains `ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED`). The naming `ndc_z = clip.z / clip.w` must not be referred to as `view_depth` or `depth_buffer`.

The step size of 24-bit normalized depth is `2^-24 ≈ 5.96e-8`. The difference in `d_buf` is `Δz_ndc / 2 ≈ 3.99e-7`, corresponding to about 6.7 codes, or about 7 24-bit depth codes after rounding. The 7 codes are counts after the `d_buf ∈ [0,1]` mapping, with step size `2^-24`; the 24-bit LSB of `z_ndc ∈ [-1,1]` is `2^-23`, and the same `Δz_ndc` still corresponds to about 6.7 codes; the step sizes of the two scales must not be mixed. Depth storage format, depth range, whether the buffer is floating point, and whether reverse-Z is used all change the actual quantization; the above is an acceptance anchor under declared assumptions. This is the quantization form of z-fighting.

The orthographic projection's `z_ndc` is linear in `depth`, so it does not have this nonlinearity. Orthographic also has depth, but the depth-precision distribution differs between orthographic and perspective.

Orthographic explicit form (`depth = −z_v`, `z_ndc ∈ [−1, 1]`, i.e. the GL default clip depth range):

\[
z_{ndc}^{ortho} = \frac{2\,depth - (f_c + n)}{f_c - n}
\]

Under a `[0,1]` viewport depth range, `d_buf = (z_ndc + 1) / 2 = (depth − n) / (f_c − n)`; under a `[0,1]` clip-depth convention, the projection Z row is rewritten per the corresponding profile, and `d_buf = z_ndc^{ortho}`. The second formula below is the result of the GL `[-1,1]` clip range plus the default viewport depth range:

\[
d_{buf}^{ortho} = \frac{depth - n}{f_c - n}
\]

`depth = n` maps to `z_ndc = −1` (or `0` under the `[0,1]` convention), `depth = f_c` maps to `+1` (or `1`); `d_buf` is linearly equidistant in `depth`.<br>
Both must be used under `n > 0`, `f_c > n`; `depth <= n` or `depth > f_c` are rejected.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/10_depth_distribution.svg">
  <img alt="Depth distribution: perspective nonlinearity and orthographic linearity" src="assets/camera/10_depth_distribution.svg">
</picture>

**Causes of Z-fighting (nonlinearity is only one of the main causes):**

- `near` too small or `far` too large, `f_c / n` ratio too large; usable depth codes in the distance are squeezed;
- Depth buffer bit depth limited, or a depth format with coarser quantization used;
- Two surfaces geometrically too close or coplanar (the same plane drawn repeatedly, offset insufficient);
- Model/camera scale mismatched to floating-point precision (large world coordinates, tiny models);
- Improper depth compare mode and draw state (transparent objects writing depth, the same depth written twice and the compare function disallowing equality).

**Mitigation directions:** push `near` out to where the scene truly needs it, do not set `far` far beyond the visible range, reduce the `f_c / n` ratio, avoid fully coplanar surfaces (use explicit offset rather than an arbitrary `epsilon`). `reverse-Z` or floating-point depth buffer requires a **whole set** of coordinated changes to projection matrix, depth clear value, depth compare function, and clip range; it is not changing one constant. Whether to adopt it belongs to the backend profile (§12).

**ClipControl interaction:** when switching `GL_NEGATIVE_ONE_TO_ONE` / `GL_ZERO_TO_ONE` (or an equivalent backend depth range), the following three places must match simultaneously; one cannot change only the shader:

1. The projection-matrix Z row and depth range (NDC `[-1,1]` ↔ `[0,1]`);
2. The depth formula and NDC depth assumption used by CPU-side unproject / picking;
3. Depth test, clear value, depth compare function.

If any one place still computes under the old range, it manifests as reversed occlusion or picking offset.

### 7.3 NDC Y Direction

OpenGL, Direct3D 12, and Metal have NDC `y` pointing up (screen pixel `y` requested pointing down); pixel-to-NDC must flip:

\[
y_{ndc} = 1 - 2\frac{m_y - v_y}{v_h}
\]

Vulkan's NDC `y` points down; use:

\[
y_{ndc} = 2\frac{m_y - v_y}{v_h} - 1
\]

Both forms may hold, but must be bound to the current backend's NDC convention. Plugging left-top-origin mouse coordinates directly into a `y`-up formula flips the image top-to-bottom. The Vulkan / D3D12 / Metal entries are public-API mathematical reference conventions with status `DEFERRED` (adapter slot, no adapter code here); on integration, the target platform API specification prevails. The viewport origin direction is another independent field (see §12.1).

### 7.4 Second Camera: Shadow Projection

Shadow mapping needs a camera that "views the scene from the light source"; it is not a fifth projection identity but a shadow sub-stage of the current env:

1. Construct the light view (light source position/direction and reference up);
2. Construct the light projection: Tier 0 directional lights use orthographic projection; point/spot lights have other schemes (this repo does not project point/spot at Tier 0);
3. Vertex transform `lightProjection · lightView · model`;
4. Render the depth to the shadow map;
5. Transform the main camera fragment into light space and compare against the shadow map depth.

bias, depth precision, shadow map resolution, and projection range are independent problems; one must not use one to mask an error in another. The shadow projection matrix belongs to that env's `S` (`S_3O` / `S_3P` each implemented, not borrowed across envs); 2D / 2.5D shadows do not follow this path.

---

## 8. Unprojection and Picking

**General unprojection chain (applies to 3D camera types):** pixel → NDC → clip → `P_proj^{-1}` → homogeneous divide → `V^{-1}` (or the camera's own inverse View) → world near point / far point → construct ray.

Let the mouse pixel be `(m_x, m_y)`, with the upper-left corner of its viewport `(v_x, v_y)` and size `(v_w, v_h)`. NDC coordinates:

\[
x_{ndc} = 2\frac{m_x - v_x}{v_w} - 1
\]

\[
y_{ndc} =
\begin{cases}
1 - 2\dfrac{m_y - v_y}{v_h}, & \text{NDC } y \text{ up (OpenGL)} \\[6pt]
2\dfrac{m_y - v_y}{v_h} - 1, & \text{NDC } y \text{ down (Vulkan)}
\end{cases}
\]

Depth endpoints: unprojection uses **NDC depth** `ndc_z` (i.e. `z_ndc = clip.z / clip.w`, not view depth `depth = −z_v`, nor the depth-buffer value `d_buf`). `ndc_z ∈ {−1, +1}` (GL default `NEGATIVE_ONE_TO_ONE`) or `{0, 1}` (`ZERO_TO_ONE` and the common reference conventions of VK/D3D12); take the near and far endpoints to obtain `P_near` and `P_far`, respectively. For each endpoint:

\[
p_{clip} = (x_{ndc},\, y_{ndc},\, z_{ndc},\, 1)^T
\]

Here the fourth component being `1` is only a choice of homogeneous scale (homogeneous points differing by any nonzero multiple are equivalent); it does not mean the real `w_c` of clip space is 1. Then:

\[
p_{view,h} = P_{proj}^{-1}\,p_{clip},\qquad
p_{view} = \frac{p_{view,h}}{w_h}
\]

\[
p_{world} = V^{-1}\,p_{view}
\]

Conditions for validity and rejection: `|w_h| <= ε` or non-finite rejected; `P_proj` must be invertible (`n > 0`, `f_c > n`, `fov_y ∈ (0°, 180°)`); when `V` is an orthonormal basis, `V^{-1}` is an affine matrix. **The homogeneous divide after `P^{-1}` must not be skipped:** in perspective unprojection, `w_h` is determined by the `P^{-1}` result; the first three components of `p_{view,h}` must not be treated directly as view coordinates. For orthographic projection, `w_clip = 1` and the homogeneous divide degenerates to identity. `CAM_2D` and `CAM_2_5D` do not use the clip/NDC chain; they are unprojected directly from pixels by their own inverse mapping formulas (§5.1, §5.2).

The screen pixel is first converted to NDC, then transformed back to the world by the inverse of the projection matrix. `CAM_3D_PERSP`:

\[
O = e
\]

\[
D = normalize(P_{far} - e)
\]

All rays originate from the eye point; the direction varies with the pixel.

`CAM_3D_ORTHO`:

\[
O = P_{near}
\]

\[
D = f
\]

All rays share the same direction; the origin varies with the pixel.

**Coordinate levels and high DPI:** mouse coordinates, window coordinates, logical size, and framebuffer pixel size are quantities at different levels; under high DPI, logical size ≠ framebuffer size. Pixel-to-NDC may use only the size at the level corresponding to NDC, and it must be stated at which level the Y flip occurs (flip only once in the unified flow). The pixel inverse mapping of `CAM_2D` and `CAM_2_5D` is based on viewport pixels and likewise must not be mixed with logical units.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/06_picking_rays.svg">
  <img alt="Screen picking rays: perspective and orthographic" src="assets/camera/06_picking_rays.svg">
</picture>

Ray-plane intersection:

\[
\lambda = \frac{N \cdot (P_0 - O)}{N \cdot D}
\]

\[
X = O + \lambda D
\]

Rejection conditions:

- `|N · D|` tends to zero: the ray is parallel to the plane.
- `lambda < 0`: the intersection point lies in the opposite direction of the ray.
- Result non-finite.

For the ground plane (Z-up camera): `P_0 = (0, 0, groundZ)`, `N = (0, 0, 1)`; for the ground of a Y-up 3D camera: `P_0 = (0, groundY, 0)`, `N = (0, 1, 0)`. The plane normal must be normalized first; otherwise the scale of `λ` changes with normal length (the intersection position does not change, but threshold judgment is distorted). The ray direction `D` must be normalized before `λ` is a world distance.

The 2.5D null space and picking are the same thing: one point on screen corresponds to one ray. Without a plane or height constraint, there is no unique world point.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/12_unproject_and_plane.svg">
  <img alt="Unprojection chain, ray-plane intersection" src="assets/camera/12_unproject_and_plane.svg">
</picture>

---

## 9. Normals and Lighting Geometry

Positions are transformed using the model matrix:

\[
P' = M P
\]

Directions are transformed using the linear part of the model matrix:

\[
D' = mat3(M) D
\]

Normals cannot be transformed directly with `mat3(M)`. Normals live in the dual space; the correct transform is the inverse-transpose:

\[
N' = transpose(inverse(mat3(M))) N
\]

Proof:

Let the tangent vector `t` and normal `n` satisfy `n · t = 0`. The position is transformed by `M`, and the tangent vector becomes `t' = M t`. We require `n'` to satisfy `n' · t' = 0`.

Take:

\[
n' = (M^{-1})^T n
\]

Then:

\[
n' \cdot t' =
((M^{-1})^T n) \cdot (M t) =
n^T M^{-1} M t =
n^T t = 0
\]

Holds.

**Numerical example (normal matrix and tangent-vector perpendicularity).** Take

\[
M = diag(2, 1, 1),\qquad T = (1, 1, 0),\qquad N = (1, -1, 0)
\]

The original tangent vector and normal satisfy `N·T = 1×1 + (−1)×1 = 0`. The tangent vector transforms as `T' = M T = (2, 1, 0)`; the correct normal via the inverse-transpose:

\[
(M^{-1})^T = diag(0.5, 1, 1),\qquad N' = (0.5, -1, 0)
\]

Check perpendicularity: `N'·T' = 0.5×2 + (−1)×1 = 1 − 1 = 0`, staying perpendicular (`|N'| = √1.25 ≈ 1.1180`, normalized before lighting to `(0.4472, −0.8944, 0)`). The wrong approach multiplies directly by `mat3(M)`:

\[
M N = (2, -1, 0),\qquad (M N)·T' = 2×2 + (−1)×1 = 3 \neq 0
\]

No longer perpendicular to the transformed tangent vector; it distorts the lighting direction. Geometric check: the original line direction `(1,1,0)` under `(x,y) → (2x,y)` becomes direction `(2,1,0)`, corresponding to normal `(1,−2,0) ∥ (0.5,−1,0)`, consistent with the formula above.

Nonuniform scaling changes normal direction; positions, directions, and normals use three transform rules and cannot share one matrix.

Simplification condition: when there is only rotation `R` and uniform scale `s`, `M = sR`, then `(M^{-1})^T = (1/s) R`, and after normalization `n' = R n`; only the rotation part is needed. As long as nonuniform scale or shear is present, `(M^{-1})^T` must be used and normalization done before lighting. `(M^{-1})^T` acts only on `mat3(M)` (the linear part), not translation. Validity conditions: `mat3(M)` invertible (`det ≠ 0`) and the result finite; reject when singular.

**Winding order, back-face culling, and negative scaling (mathematical rules).** For a triangle whose model-space front face is defined counterclockwise (CCW), after the affine transform of positions `x' = M x` (linear part `A = mat3(M)`), its screen signed area is multiplied by `det(A)`: `det(A) > 0` preserves winding order; `det(A) < 0` (negative scaling on any axis, or mirroring) flips winding order. Negative-scale models must therefore be handled as a set together with pipeline state:

- For multi-level parent-child transforms, the `det` takes the world-matrix determinant (the product of the `det` at each level); one cannot judge by the local matrix, nor look only at some scale component.
- The normal is computed as `n' = (A^{-1})^T n` and normalized before lighting; when `det(A) < 0`, if the normal is generated by the triangle's geometric cross product, it must be computed using the flipped winding order; otherwise the geometric normal points to the inner side of the face.
- The tangent-space handedness is encoded by `B = cross(N, T) · w` (`tangents.w`); when mirroring or negative scaling flips the basis handedness, `tangents.w` must be flipped synchronously (equivalent to flipping the bitangent sign); otherwise the normal map / two-sided lighting changes sign along the flipped axis direction. Tangent handedness, normal matrix, winding order, `front_face`, and `cull_face` must be checked together; checking only one cannot determine whether a negative-scale model is correct.

**Final ruling on 3D GL scaling support (FINAL RULE; the current 3D GL path supports only `M_3x3 = sR`).** Final rule: the current 3D GL path supports only `M_3x3 = sR` (`s > 0`, `R` an orthonormal rotation), i.e. **pure rotation and positive uniform scale**; nonuniform scale, single-/multi-axis negative scale, and zero scale are currently unsupported. Assets/instances may store a broader transform, but before entering the current 3D GL path, **the submission boundary must check and explicitly reject / report a diagnostic**; it must not silently render wrong normals or wrong winding order. If a general matrix is supported in the future, both the normal inverse-transpose `(M^{-1})^T` and `det < 0` winding-order handling must be implemented and tested separately; one must not do only one of them.

The 3D forward shader transforms the normal as `v_normal = mat3(u_model) * a_normal` (`glrender_3d.c`), with no `u_normal_matrix`, no inverse-transpose, and no det-branch compensation; the main/shadow passes fix `GL_CCW` and `BACK/FRONT` culling, and the draw chain has no det determination, no det-based `glFrontFace` switching, and no index flip; hence the supported range is only `M_3x3=sR` (s>0). **Submission-boundary validation contract (relative tolerance 1e-5):** the public validators `zcsr_gl_3d_validate_scale` and `zcsr_gl_3d_validate_model_matrix` judge according to the following accept / reject sets:

- Accept: Identity, 90° Z rotation, 180° Z rotation (`diag(-1,-1,1)` as an orthonormal rotation), positive uniform scale (e.g. `diag(2,2,2)`), and other matrices satisfying `M_3x3=sR` (`s>0`).
- Reject: nonuniform `diag(2,1,1)`, single-axis negative scale `diag(-1,1,1)`, zero / singular `diag(1,1,0)`, shear, NaN/Inf; the raw Scale API rejects negative / nonuniform / zero scale (including `(-1,-1,1)`).

`zcsr_gl_3d_draw_mesh/_tinted/_material` returns `bool`: an illegal matrix returns `false` and outputs a diagnostic; `zcsr_gl_3d_scene_add`/`add_ex`/`add_lod` rejects non-sR matrices and returns `-1`, logging; scene/main/shadow draw skips illegal instances and returns the actual drawn count. The accept / reject sets above are enforced at the submission boundary: legal sR draws, `diag(2,1,1)` is rejected, legal objects in the same batch continue to draw, and directly drawing an illegal matrix returns `false`.

2D/2.5D **do not inherit the 3D scaling restriction** and keep their own rules (2D sprite negative scaling goes through UV mirroring, not the same path as 3D geometric winding order). `tangents.w` is required only by paths that truly use tangent space (e.g. tangent-space normal map / two-sided handedness); no shared four-env `Tangent.w` rule is added. The current 3D Tier 0 has no tangent-space normal map path, and no global requirement is added for placeholder fields.

**Future general-matrix support and the current rejection rule (must not be mixed).** The current final rule forbids general matrices from entering the 3D GL path and must reject explicitly at the submission boundary. When general matrices are supported in the future, the following strategies are available for contract choice; the same draw must not use A and B together (two flips cancel each other), but whichever is chosen, the normal must still be computed and normalized by `(A^{-1})^T`, and tangent handedness and winding order handled together; strategies A/B solve only "which faces are culled / which faces are front faces" and do not fix normal transform errors:

| Strategy (future general matrix) | Approach | Prerequisite implementation requirement |
|---|---|---|
| A: switch `glFrontFace` by `det(A)` | For draws with `det(A)<0`, temporarily switch `CCW` to `CW`, and restore after drawing; `cull_face` stays `BACK` (the shadow pass `FRONT` keeps relative semantics) | Implement both the normal inverse-transpose and winding-order switch, and test them separately |
| B: flip index winding order | For meshes with `det(A)<0`, swap index order or use pre-flipped index buffers | Implement both the normal inverse-transpose and index flip, and test them separately; must not be enabled together with A |
| C (rule effective on the current path): reject non-`sR` transforms | Before submission/draw, verify `mat3(M) ≈ sR` (`s>0`) and `det>0`, nonsingular; reject nonuniform/negative/zero scale explicitly with a diagnostic | Current final rule; need support only for pure rotation and positive uniform scale |

**Submission-boundary validation sets (`CONFIRMED_MATH`):** the matrix-layer `diag(2,1,1)`, `diag(-1,1,1)`, `diag(0,1,1)`, `diag(1,1,0)`, shear-containing matrices, and NaN/Inf are rejected at the submission boundary with a diagnostic; the 180° Z rotation `diag(-1,-1,1)`, pure rotation `R`, and positive uniform scale `M=sR` (`s>0`) pass (the raw negative-scale Scale API `(-1,-1,1)` is still rejected); legal sR draws, and illegal objects in the same batch are skipped while legal objects continue drawing. The winding-order reference expectations for future general matrices are W-01 through W-07:

| ID | Test scenario | Expected result |
|---|---|---|
| W-01 | `det(A) > 0` (rotation / positive scale), default `CCW` front face, `BACK` culling | Front face visible, back face culled, winding order unchanged |
| W-02 | `det(A) < 0` (e.g. `scale=(−1,1,1)`), strategy A switches `glFrontFace` | Visible face set identical to the unmirrored reference; the switch applies only to that draw and is restored |
| W-03 | `det(A) < 0`, strategy B flips index winding order | Visible face set equivalent to W-02; pipeline front-face state unchanged |
| W-04 | The same mirrored draw enables both strategies A and B | Forbidden / rejected (two flips cancel; cannot be a legal configuration) |
| W-05 | Parent-child nesting: parent `det<0`, child `det<0` | World `det = det_parent·det_child > 0`; no front-face switch; overall visible faces correct |
| W-06 | Mirrored object participates in the directional-light shadow pass (`cull_face=FRONT`, inherits CCW) | Visible faces / projection of the main pass and shadow pass agree; no light leak or self-shadow error caused by switching only one pass |
| W-07 | Normals and tangents of mirrored / nonuniform-scaled objects | Lighting normal satisfies `(A^{-1})^T` and is normalized, perpendicular to `T'`; geometric normal follows the flipped winding order; `tangents.w` handedness flipped synchronously |

**Current limitation and final rule listed separately.** The GL shader chain is `v_normal = mat3(u_model) * a_normal`, with no `u_normal_matrix`, no inverse-transpose, and no det/winding compensation (`CONFIRMED_NORMAL_TRANSFORM_LIMITATION`: correct only for rotation / positive uniform scale direction); the submission boundary provides `sR` validation and rejection diagnostics: the submission/draw boundary calls `zcsr_gl_3d_validate_model_matrix`; `zcsr_gl_3d_validate_scale` is used only by the test path (does not enter scene registration or the draw submission boundary). `zcsr_gl_3d_draw_mesh/_tinted/_material` returns `bool`; nonuniform, negative, zero, shear, and singular matrices do not enter drawing. Assets/instances themselves may still store a broader transform; before entering the 3D GL path they must pass validation; 2D/2.5D rules are independent and do not inherit this restriction; `tangents.w` is required only by true tangent-space paths, and no shared four-env rule is added.

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/camera/dark/11_normal_matrix.svg">
  <img alt="Normal matrix: nonuniform scaling and inverse-transpose" src="assets/camera/11_normal_matrix.svg">
</picture>

---

## 10. Acceptance Values

The following values can be used directly as test expected values; they are the numerical anchors of the formulas.

Take:

\[
W = 1920,\qquad H = 1080
\]

\[
ortho\_size = 5,\qquad \theta = 45^\circ,\qquad fov_y = 60^\circ
\]

3D orthographic scale:

\[
s = \frac{1080}{2 \times 5} = 108
\]

3D orthographic ground 2x2:

\[
A_{3D} = diag(108,\; 76.3675)
\]

Because:

\[
108 \times \sin 45^\circ = 76.3675
\]

3D orthographic basis, take `psi = 0`, `phi = 0`:

\[
f = (0,\,-0.70711,\,-0.70711)
\]

\[
u = (0,\,0.70711,\,-0.70711)
\]

\[
r = (1,\,0,\,0)
\]

Eye point, take the target as the origin and `distance = 10`:

\[
e = (0,\,7.0711,\,7.0711)
\]

Anisotropic bridge (mathematical extension, `TARGET_UNIMPLEMENTED`) numerical recheck:

\[
p_x = 108
\]

\[
p_y = 76.3675
\]

\[
k = 1
\]

\[
c_y = t_z - t_y
\]

Perspective focal length scale:

\[
q = \frac{1}{\tan 30^\circ} = 1.73205
\]

Take `x_v = 1`, `depth = 1`:

Correct horizontal screen coordinate:

\[
s_x = \frac{1920}{2} + 1.73205 \times 1 \times \frac{1080}{2}
= 960 + 935.31
= 1895.31
\]

Misuse of `W/2` as the horizontal coefficient:

\[
s_x = 960 + 1.73205 \times 1 \times 960
= 2622.77
\]

Ratio of the horizontal offsets of the two results:

\[
\frac{2622.77 - 960}{1895.31 - 960}
=
\frac{1662.77}{935.31}
=
1.7778
=
\frac{W}{H}
\]

That is, misusing `W/2` magnifies the horizontal offset by a factor of `W/H`.

Depth, take `n = 0.1`, `f_c = 1000`:

- `depth = 1`: `z_ndc = 0.80018`.
- `depth = 2`: `z_ndc = 0.90019`.
- `depth = 500`: `z_ndc = 0.99980`.
- `depth = 501`: `z_ndc = 0.99980`.

Normal, take `M = diag(2,1,1)`, `n = (1,1,0)/sqrt(2)`:

- Correct: `(0.4472, 0.8944, 0)`.
- Wrong: `(0.8944, 0.4472, 0)`.

### 10.1 Acceptance Groups and CPU/GPU Consistency

Acceptance is divided into at least six groups; each group derives independent expectations from the geometric definition rather than restating the code formulas:

1. **Camera pose**: `target`, `distance`, `yaw/pitch/roll` → orthogonality and unit length of basis `r', u', f` and eye point `e = t − d f`.
2. **3D orthographic**: screen position and depth for the origin target, the `R/U/F` unit-axis points, and the asymmetric point `(1,2,3)`.
3. **3D perspective**: the same three points + `near/far` planes, `w_clip = depth`; both horizontal and vertical directions are scaled by `H/2`.
4. **Depth occlusion**: `z_ndc` anchors for `n=0.1, f_c=1000` and depth-buffer mapping; orthographic linear, perspective nonlinear.
5. **Picking**: perspective rays share the eye point; orthographic rays are parallel; ray intersection with the ground / height plane and rejection conditions.
6. **CPU/GPU consistency**: the same world point goes through CPU projection and GPU `PVM` separately; compare the center point as well as the `R/U/F` unit-axis offsets and `near/far` depth, not only the center point. Before comparison, the following must be unified: matrix column/row vector convention, basis vectors, clip-depth range, viewport origin, pixel scaling, and NDC Y direction.

---

## 11. Formula Attribution and Check Conditions

Any camera or projection formula satisfies the following attribution conditions; a later condition depends on the definition of the earlier one.

The three attributions must be made clear first: which coordinate space this quantity belongs to; what input this transform turns into what output; and which coordinate convention the signs in the formula come from. If any of the three cannot be made clear, the formula is not accepted.

Mathematically correct, correctly implemented, and contract-compliant are three distinct criteria:

- Mathematically correct: within the declared coordinates and domain, the derivation of the formula holds.
- Correctly implemented: CPU and GPU signs, units, matrix storage, and multiplication and division order match the formula.
- Contract-compliant: the projection space the formula belongs to, depth semantics, sorting strategy, and clipping needs match the current carrier.

A formula can be mathematically correct but implemented wrongly; it can also match the formula in implementation but be non-contract-compliant. The three must be judged separately.

1. **Space attribution**: whether it belongs to local, world, view, clip, NDC, or screen. Input and output must be spaces of the same name.

2. **Coordinate convention**: Z-up or Y-up; right-handed or left-handed; screen `y` up or down; NDC `y` up or down; column vector or row vector (multiplication order used as a set); `ortho_size` is half-height or full-height. Without declaration, it does not enter review.

3. **Algebraic type**: linear, affine, parallel projection, central projection, or homogeneous divide. The type determines what it preserves and what it does not preserve.

4. **Domain and null space**: whether nonzero length is required, whether non-parallelism is required, whether `depth > near` is required, and whether the inverse mapping needs extra constraints. The null-space dimension determines whether the inverse solution is unique.

5. **Invariants**: angle, length ratio, parallelism, cross ratio, ground metric. What the formula claims to preserve must match the declared invariants.

6. **Independent numerical check**: use known points, unit vectors, extreme angles, boundary values, and counterexamples. Point types include at least the origin, unit-axis points, and the asymmetric point `(1,2,3)`; forward projection and inverse mapping are checked separately. Forward correctness does not imply inverse correctness; inverse correctness does not imply domain correctness.

7. **Contract conformance**: mathematical correctness does not imply conformance to the carrier needs of the current projection space. Depth, sorting, clipping, coordinate axes, and backend profile must match item by item.

The formula record states: under which coordinate convention, for which inputs, which invariants are preserved, and what the failure conditions are.

### 11.1 Common Failure Modes

- Coordinate system undeclared: mixing up the Z-up height `Z` with the Y-up height `Y`.

- View and Projection confused: writing the camera transform and projection transform as one matrix, or treating `depth` as the perspective denominator.

- Clip, NDC, Screen mixed: performing the perspective divide before clipping, or treating NDC as pixels.

- Aspect ratio mixed: perspective uses `W/2` horizontally and `H/2` vertically, causing horizontal stretch by `W/H`.

- Screen `y` sign wrong: view-space `y` is up, screen `y` is down; the vertical axis must use a minus sign.

- Inverse mapping missing constraints: a 2.5D single pixel corresponds to a ray; solving for a unique world point without a given height or plane.

- Normal multiplied directly by the model matrix: after non-uniform scaling the normal direction is wrong; the inverse-transpose must be used.

- Single-scalar PPU bridge: treating 2.5D and tilted 3D orthographic as if they could be made exactly equal by one coefficient.

- Backend differences hidden in formulas: writing NDC `y` direction, clip depth range, and matrix storage order as formula branches rather than carrier profile.

- Back-face culling / winding flipped by negative scaling: a negative model-matrix determinant (negative scaling on some axis) flips triangle winding, causing half-side disappearance or inside-out inversion; check the index order, the `mat3(M)` determinant, and the front-face setting (default `GL_CCW` is front face).

- Depth test state missing: depth not cleared every frame, clear value / compare function inconsistent with the projection depth range, or depth test used to replace transparent sorting; transparent objects need independent sorting and depth-write strategy.

- Depth range switch changing only one place: when ClipControl is changed to `[0,1]`, only the projection matrix is changed, without synchronizing CPU unproject / picking and the depth test, clear, and compare function.

The common point of these failure modes is: the formula itself may hold under some convention, but the space, axis, sign, or carrier does not match.

---

## 12. Backend Extension: GL, Vulkan, DX12

Backend extension is divided into three layers and must not be mixed into one layer.

**Layer 1: Mathematical definition.**

The four projection identities each have one definition of their formula algebra structure. The definitions of `p_x`, `p_y`, `k`, `s`, `q`, and `depth` do not change with the backend. The sole definition of the formulas belongs to this document; implementations are held independently by the corresponding strong-typed camera module, and the carrier consumes it through the camera's own View uniform or neutral binding, without copying a second hand-written formula. 2D/2.5D formulas belong to `modules/camera_2d` and `modules/camera_2_5d`; 3D orthographic and 3D perspective formulas belong to `modules/camera_3d_ortho` and `modules/camera_3d_persp`; the current projection generation source / checked-in artifacts are documented in `docs/PROJECTION_SOURCE_CONTRACT.md`.

**Layer 2: Carrier encoding.**

This layer must have one copy per backend, and deliberate divergence is allowed:

- Clip depth range: OpenGL / GLES default to `[-1, 1]`; the mathematical reference convention for Vulkan / D3D12 / Metal is `[0, 1]` (`DEFERRED` adapter slot).
- NDC `y` direction: OpenGL up; D3D12 up; Metal up; Vulkan down (reference convention; on integration, the target platform API specification prevails).
- Matrix storage: GLSL column-major; HLSL commonly row-major; the writing order of `M * v` and `mul(M, v)` differs.
- Reverse-Z: whether reverse-Z is used, and the mapping of near and far planes.
- Shader language, uniform layout, texture coordinate origin.

At the same time, three related issues must be distinguished; implementation correctness must not be judged on only one of them:

| Issue | What it refers to | Basis for judgment |
|---|---|---|
| Mathematical multiplication convention | Column vector `M v` (left multiplication) or row vector `v M` | Formula derivation and matrix writing order |
| Memory storage order | Column-major or row-major, array index `m[col*4+row]` | Header file / backend profile |
| API / shader interpretation | How GLSL/HLSL interprets the uploaded matrix, the semantics of `M * v` and `mul(M, v)` | Backend and shader language |

The three are related but not the same thing: a correct in-memory matrix layout does not imply a correct mathematical multiplication convention, and vice versa. When the clip depth range is switched, the projection matrix Z row, CPU unproject / picking, and the depth test / clear / compare function must be consistent in all three places (§7.2).

These differences are carrier contracts, not formula differences. They should be fully described by backend profile parameters; if a difference changes an invariant (for example, the clip range changes the semantics of the depth test), it must be declared explicitly in the profile and must not be hidden in the formula.

**Layer 3: Pipeline implementation.**

Each backend implements its own pipeline, resource binding, synchronization, and render pass. The pipeline implementation does not own the formula; it only consumes the formula output. The Coordinator records implementation status per env × backend: the four envs on the GL carrier are `ZCSR_LINEAR_BACKEND_IMPLEMENTED`, and each Vulkan / D3D12 / Metal cell is `ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED`.

Criteria:

- A difference that can be fully described by "backend profile parameters" belongs to the carrier layer.
- A difference that changes the invariants preserved by the formula belongs to the mathematical layer; the definition must be changed first, then all carriers.
- Hand-writing an independent formula copy for one backend mixes the mathematical layer and the carrier layer and increases drift risk. The correct approach is: formula definitions belong to the mathematical layer, the CPU forward projection and GL projection fragments are generated synchronously by the per-camera independent generation source, and carrier encoding then diverges per backend.

Vulkan and DX12 do not need "another set of projection formulas". They need another set of clip ranges, NDC direction, matrix layout, and pipeline state. The formulas themselves remain the four projection identities defined in this document.

For the dependency graph of the four environments × backends and the backend switch boundary, see `docs/CAMERA_ARCHITECTURE.md` §8.

### 12.1 Backend Profile Field Specification (reference fields; GL depth rules follow the FINAL RULE below; non-GL backends are `DEFERRED` adapter slots)

**Attribution.** The backend profile describes only carrier encoding differences and does not reopen the formulas of the four projection identities. The fields in this section are a reference field specification and do not indicate that the code tree already has a profile struct; `zcsr_env_3d_config` and the neutral binding `zcsr_linear_space_3d_binding` currently do not have these fields. Writing into this section means only that the rule is settled or a reference convention exists; it does not mean any backend has implemented profile reading / adaptation. Vulkan / D3D12 / Metal are all `DEFERRED` adapter slots and do not represent existing backend implementations. The profile does not enter the env's S/P/L formulas; it is consumed only at the carrier boundary.

**GL depth state final rule (FINAL RULE):** Normal-Z is adopted; Reverse-Z is not supported; Clip Depth `[-1,1]`, Depth Range `[0,1]`, Clear Depth `= 1.0`, Depth Func `GL_LESS`, Depth Write `GL_TRUE`, Depth Test enabled. When the GL context supports `glClipControl`, initialization sets `GL_LOWER_LEFT` + `GL_NEGATIVE_ONE_TO_ONE`; when unsupported, use the traditional OpenGL convention (default `GL_LOWER_LEFT` and NDC `[-1,1]`) and must not call a nonexistent entry point. **Both the initialization stage and the Render Pass entry must explicitly reset the depth state, without depending on other modules.**

**Implementation contract (desktop OpenGL 3.3 Core + `ARB_clip_control`; Android/GLES branch):** `include/zcsr/gl_render.h` provides `zcsr_gl_depth_clip_control_available()`; `zcsr_gl_depth_baseline_apply()` in `glrender_core.c` explicitly resets the above baseline during core initialization, `zcsr_gl_3d_begin()`, and `zcsr_gl_3d_begin_shadow()` (desktop uses `glDepthRange`/`glClearDepth`, the Android/GLES branch uses `glDepthRangef`/`glClearDepthf`; `GL_LOWER_LEFT` + `GL_NEGATIVE_ONE_TO_ONE` is called only on core 4.5 or `ARB_clip_control` with `glClipControl` resolved). Enum constants: `GL_LOWER_LEFT=0x8CA1`, `GL_UPPER_LEFT=0x8CA2`, corresponding respectively to `LOWER_LEFT` / `UPPER_LEFT` of `GL_CLIP_ORIGIN`; `GL_CLIP_DEPTH_MODE` takes `GL_NEGATIVE_ONE_TO_ONE=0x935E`.

**GL depth state baseline** (Context Created / Engine Initialized / Render Pass Entry / Render Pass Exit / Next Frame Entry): `GL_DEPTH_RANGE` is `[0.000000, 1.000000]`, `GL_DEPTH_CLEAR_VALUE=1.000000`, `GL_DEPTH_FUNC=0x0201 (GL_LESS)`, `GL_DEPTH_WRITEMASK=1`, `GL_CLIP_ORIGIN=0x8CA1 (LOWER_LEFT)`, `GL_CLIP_DEPTH_MODE=0x935E (NEGATIVE_ONE_TO_ONE)`; `GL_DEPTH_TEST` is enabled in the first three stages and disabled at Render Pass Exit and Next Frame Entry (`zcsr_gl_3d_end` turns depth off, and the next pass entry resets it via baseline). The Android/GLES branch uses `glDepthRangef`/`glClearDepthf` and targets the same baseline state.

| Field | Semantics | Constraints and related relationships |
|---|---|---|
| `clip_depth_min` / `clip_depth_max` | Legal endpoints of NDC depth `ndc_z = clip.z/clip.w` after the perspective divide | Current GL final rule is `[-1,1]` (Normal-Z; when `glClipControl` is supported, initialization sets `GL_NEGATIVE_ONE_TO_ONE`; target `GL_CLIP_DEPTH_MODE=0x935E (NEGATIVE_ONE_TO_ONE)`, `GL_CLIP_ORIGIN=0x8CA1 (LOWER_LEFT)`); linked with the projection matrix Z row, CPU unproject/picking, and depth test/clear/compare function |
| `ndc_y_sign` | NDC Y-axis positive direction: `+1` up, `−1` down | Used as a set with `viewport_y_sign` and the pixel-to-NDC Y flip formula; a different-layer convention from the screen-pixel top-left origin / `y` down; GL up, Vulkan down, D3D12/Metal up (the latter a reference convention) |
| `viewport_origin` | Viewport/framebuffer origin reference (`bottom_left` / `top_left`) | Declared separately from `viewport_y_sign`; GL bottom-left, Vulkan/D3D12/Metal top-left (reference convention) |
| `viewport_y_sign` | Viewport Y-axis positive direction and pixel conversion direction | Can be combined independently with `ndc_y_sign`; texture coordinates and UI flipping may occur at only one layer; under high DPI, logical size and framebuffer pixel size are layered |
| `viewport_width_height` | Viewport pixel width/height and framebuffer size | Bound to the screen mapping `W/2, H/2`, picking NDC conversion, and depth/color attachment size; the current GL 3D viewport is given by `screen_w/screen_h` and carrier state and must be explicit in the contract; logical size and physical pixel size must not be mixed |
| `depth_range_min` / `depth_range_max` | Interval mapping NDC depth to depth buffer / window depth (GL `glDepthRange` / Vulkan `minDepth..maxDepth` / D3D `MinZ..MaxZ`) | Current GL final rule is `[0,1]` (Normal-Z); initialization and pass entry are explicitly reset by `zcsr_gl_depth_baseline_apply()`; target `GL_DEPTH_RANGE=[0.000000, 1.000000]`; mapping `d_win = min + (max−min)·(ndc_z−clip_min)/(clip_max−clip_min)` |
| `reverse_z` | Whether reverse-Z is adopted (near plane → 1, far plane → 0, or equivalent linear depth) | Current final rule: **Reverse-Z is not supported** (fixed Normal-Z); it must be consistent as a whole set with the projection matrix Z row, `depth_clear_value`, `depth_compare_op`, `depth_format`, shadow comparison and bias signs; changing only one constant is forbidden; Reverse-Z Shadow is `TARGET_UNIMPLEMENTED` |
| `depth_clear_value` | Per-frame depth clear written value | Current GL final rule `= 1.0`, set explicitly at initialization and pass entry; target `GL_DEPTH_CLEAR_VALUE=1.000000` |
| `depth_compare_op` | Depth compare predicate (neutral enum: `LESS / LEQUAL / GREATER / GEQUAL / EQUAL / NEVER / ALWAYS`) | Current GL final rule `GL_LESS`; both `zcsr_gl_depth_baseline_apply()` and the main/shadow pass set `GL_LESS`; target `GL_DEPTH_FUNC=0x0201 (GL_LESS)` |
| `depth_format` (Attachment Format) | Depth attachment format (bit width, fixed-point/floating-point, whether it contains stencil) | Determines quantization and Z-fighting behavior; declares only the format, does not change the mathematical formula; GL desktop `GL_DEPTH_COMPONENT24`, Android `GL_DEPTH_COMPONENT16` |
| `vector_convention` | Vector writing convention: column vector `M·v` or row vector `v·M` | Reviewed separately from `matrix_storage_order` and `multiplication_order`; **storage layout ≠ vector convention ≠ multiplication order**: row-major storage ≠ row-vector convention, and column-major storage does not automatically prove a column-vector formula |
| `matrix_storage_order` (Storage Order) | Memory layout: column-major `m[col*4+row]` or row-major | Declared separately from `vector_convention` and shader/API interpretation; none can be inferred from another; GLSL column-major |
| `multiplication_order` | Matrix multiplication/combination order: e.g. column-vector chain `P·V·M·v` or row-vector chain `v·M·V·P`, and the left/right order of matrix multiplication | Independent of storage layout and vector convention; CPU math, uploaded matrix, and shader expressions must use the same convention |
| `front_face_winding` | Front-face winding (CCW / CW) | Checked together with the model-matrix determinant, negative-scaling strategy, normal matrix, and tangent handedness; the GL 3D main pass is statically set to `GL_CCW`, and the shadow pass inherits `GL_CCW` |
| `culling_mode` | Back-face culling switch and culled face (neutral enum such as `none` / `back` / `front` / `front_and_back`) | Declared separately from `front_face_winding`: winding defines the front face, culling mode decides which face is culled; the GL 3D main pass is statically `GL_CULL_FACE + GL_BACK`, the shadow pass `GL_CULL_FACE + GL_FRONT`; other state changes remain subject to runtime recording constraints |
| `negative_viewport_height` | Whether a negative-height viewport is allowed/relied on to complete the Y flip | A carrier capability difference; before integrating a new backend it must be checked against the target API specification; it must not be a default hidden assumption |

**GL depth state baseline table:**

| State item | Target value | Notes |
|---|---|---|
| `GL_DEPTH_RANGE` | `[0.000000, 1.000000]` | Reset at initialization and each pass entry |
| `GL_DEPTH_CLEAR_VALUE` | `1.000000` | Normal-Z clear depth |
| `GL_DEPTH_FUNC` | `0x0201 (GL_LESS)` | Main and shadow pass |
| `GL_DEPTH_WRITEMASK` | `1 (GL_TRUE)` | Depth write enabled |
| `GL_DEPTH_TEST` | Enabled at Context Created / Engine Initialized / Render Pass Entry; disabled at Render Pass Exit / Next Frame Entry | `zcsr_gl_3d_end` turns depth off; the next pass entry resets it via baseline |
| `GL_CLIP_ORIGIN` / `GL_CLIP_DEPTH_MODE` | `GL_CLIP_ORIGIN=0x8CA1 (LOWER_LEFT)`, `GL_CLIP_DEPTH_MODE=0x935E (NEGATIVE_ONE_TO_ONE)` | Only when `ARB_clip_control` / `glClipControl` is resolved |

**Reference backend table (GL rules and reference conventions in separate columns; the non-GL rows record only common mathematical conventions of public APIs, and are `DEFERRED` adapter slots at the API level; the coordinator status enum remains `ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED`):**

| Backend | clip depth (`ndc_z`) | NDC Y direction | Viewport origin / common storage | Local state |
|---|---|---|---|---|
| OpenGL 3.3 Core / GLES 3.2 | Final rule `[-1,1]` (Normal-Z; when `glClipControl` is supported, initialization sets `GL_NEGATIVE_ONE_TO_ONE`; `GL_CLIP_DEPTH_MODE=0x935E`) | Up | Bottom-left / GLSL column-major, column vector `M·v`; `matrix_storage_order=column`, `multiplication_order=P·V·M` | Final rule: Depth Range `[0,1]`, Clear Depth `1.0`, Depth Func `GL_LESS`, Depth Write `GL_TRUE`, Depth Test enabled, Reverse-Z not supported; initialization and pass entry are explicitly reset by `zcsr_gl_depth_baseline_apply()`. State targets: `GL_DEPTH_FUNC=0x0201`, `GL_DEPTH_WRITEMASK=1`, `GL_DEPTH_RANGE=[0,1]`, `GL_DEPTH_CLEAR_VALUE=1.0`; main/shadow pass set `GL_LESS`, `GL_CCW`, culling direction, depth format desktop `GL_DEPTH_COMPONENT24` / Android `GL_DEPTH_COMPONENT16`; profile struct not established |
| Vulkan | `[0,1]` | **Down** (flipped relative to GL/D3D12/Metal) | Top-left / must be explicitly adapted according to shader and upload layout | `DEFERRED` (no adapter code in this tree) |
| Direct3D 12 | `[0,1]` | Up | Top-left / HLSL commonly row-major storage, not equal to row-vector formula | `DEFERRED` (no adapter code in this tree) |
| Metal | `[0,1]` | Up | Top-left / matrix and uniform layout must be explicitly adapted | `DEFERRED` (no adapter code in this tree) |

**Mandatory consistency rules:**

1. The current GL depth rule is fixed to Normal-Z; Reverse-Z is not supported; the projection matrix Z row, `depth_clear_value=1.0`, `depth_compare_op=GL_LESS`, `depth_range_min/max=[0,1]`, `depth_format`, shadow comparison and bias signs must be consistent as a whole set. Reverse-Z serves only as a reference consistency requirement for a future profile: when enabled, the whole set of fields such as clear, compare, and bias signs must be switched synchronously; changing only one constant is forbidden; the current status is `TARGET_UNIMPLEMENTED` (Reverse-Z Shadow), not supported.
2. When switching `clip_depth_min/max` (e.g. GL `NEGATIVE_ONE_TO_ONE` ↔ `ZERO_TO_ONE`), the projection matrix, CPU unprojection/picking, and depth test/clear/compare function match in all three places simultaneously (§7.2).
3. `vector_convention`, `matrix_storage_order`, `multiplication_order`, and API/shader interpretation are reviewed separately: correct in-memory layout does not imply correct multiplication order or vector convention, and vice versa.
4. Backend differences not explicitly declared in the profile (texture coordinate origin, uniform layout, shader language/entry, negative viewport height) must not be silently inherited by assumption from GL; missing means fail-closed.
5. The above content for Vulkan / D3D12 / Metal is only a mathematical reference convention; status is all `DEFERRED` (adapter slot, no adapter code in this tree).

### 12.2 Shadow, PBR, Exposure and Grade Parameter Attribution Specification

**General attribution rule.** Shadow, material/palette, lighting, and internal effects (FX) are attributed by the closed env boundary; the carrier only consumes the env contract and does not own a second copy of the S/P/L formulas. The color pipeline keeps six stages: ① texture decoding (display/sRGB/linear decoded only once as declared) → ② linear material and linear lighting (including shadow visibility) → ③ linear HDR accumulation → ④ exposure/output processing → ⑤ Grade / output LUT → ⑥ final encoding (once at present/readback). Stage attribution and parameter slots are as follows; mappings not appearing in the source must not be inferred from abbreviations such as `S_3O` / `S_3P` / `P_3O` / `P_3P`.

**Directional light shadow and `light_view_projection` API boundary (FINAL RULE).** Providing `light_view_projection` by the caller is the final allowed API boundary; automatic directional light Bounds are **not promised**, and no automatic fitting parameters or public APIs are added. Caller responsibility: provide the view × orthographic projection matrix observed from the light source for the current directional light; the orthographic box covers the frustum/receiver range to be projected and reasonable near/far planes; keep the multiplication order of `lightProjection·lightView·model` consistent with the backend profile; keep the depth range consistent with the shadow comparison/bias convention; and update or refit when the scene visible range changes. The `shadow.light_view_projection` of the neutral binding `zcsr_linear_space_3d_binding` is provided by the caller; the binding has no automatic directional light bounds fitting parameter field.

**Shadow Bias final semantics (currently only Constant Window-depth Bias is supported):**

| Parameter | Definition / formula | Unit and scope | Current status and contract |
|---|---|---|---|
| Constant Window-depth Bias (currently the only supported item) | `b ∈ [0,1]` and finite; Normal-Z: `z_ref = clamp(z_receiver − b, 0, 1)`; unoccluded condition `z_ref <= z_shadow`. Positive value reduces self-shadowing; too large causes Peter Panning; negative/out-of-range is handled as an API error | Window depth domain `[0,1]` scalar constant offset, not a world length, Normal Bias, or Slope Bias | The `glrender_3d.c` shader uses `sc=(light_clip.xyz/w)*0.5+0.5`, `z_ref=clamp(sc.z-u_shadow_bias,0,1)`, and 4 diagonal taps with `texture(...).r >= z_ref` (equivalent to `z_ref<=z_shadow`); the public validator `zcsr_gl_3d_validate_shadow_bias()` checks `isfinite && 0<=b<=1` (0 is legal) before any GL state change in `zcsr_gl_3d_begin()`/`zcsr_gl_3d_begin_shadow()`; invalid returns `false` + `ZCSR_LOG_ERROR`, no clamp, no fallback to default, no change to the previous valid state; the `>0 ? :0.0015` fallback is not retained. The shader has only one layer of `u_shadow_bias` depth offset; the 4 diagonal `sc.xy ± u_shadow_texel` are PCF sample position offsets, not a second depth bias layer. The CPU oracle `linear_env_common.c` uses `surface_depth=(ndc_z+1)*0.5`, `sample < surface_depth − bias` (strictly less than, no clamp), an independent CPU path |
| Normal Bias (normal offset) | At the receiver, lift the sample position along the surface normal: `P' = P + b_N · N` (`N` is the unit normal, `b_N` is a world length), then transform to light space for comparison | World length (e.g. meters/world units), independent of shadow map resolution | `TARGET_UNIMPLEMENTED`: no normal-offset implementation found in 3D Tier 0 or the CPU oracle; the Light2D 2D mask 5-tap is another path, not a normal offset |
| Slope Scale Bias (slope-scaled offset) | Scale by the slope of depth relative to shadow-map coordinates: `slope = max(|∂d/∂x|, |∂d/∂y|)`, `bias_slope = slope_scale · slope` (may be clamped per contract); combined with the constant term as `bias_total = b_c + bias_slope` | Per-texel window/NDC depth change; unit follows the depth-space definition | `TARGET_UNIMPLEMENTED`: no `dFdx/dFdy` or slope formula implementation found in 3D GL or the CPU oracle |
| Reverse-Z Shadow | Whole-set handling of shadow comparison and bias signs under reverse-Z | Reverse-Z depth domain | `TARGET_UNIMPLEMENTED`: Reverse-Z is currently not supported (Normal-Z fixed); Reverse-Z Shadow comparison/bias is not implemented; its compare predicate/sign must not be inferred from ordinary Z |

**Constant Bias vs Normal Bias comparison (must not be mixed):**

| Dimension | Constant Window-depth Bias | Normal Bias |
|---|---|---|
| Mechanism | Constant translation on the depth comparison scalar term: `z_ref=clamp(z_receiver−b,0,1)` | Moves the sampled world position along the surface normal at the receiver, then projects to light space |
| Unit | Window depth domain `[0,1]` scalar constant, not a world length | World length (e.g. meters/world units) |
| Dependent data | Light projection depth, depth comparison expression, compare function/depth state | Valid unit normal and correct normal transform matrix |
| Resolution/slope relation | No explicit relation to shadow map resolution or surface slope | Independent of shadow map resolution, but depends on normal quality and surface scale |
| Current status | Implemented: clamp, comparison direction `z_ref<=z_shadow`, and rejection of invalid API values; the CPU oracle remains strictly `<` with no clamp (independent CPU path) | `TARGET_UNIMPLEMENTED` |

**Current scope of the three bias categories:** currently only Constant Window-depth Bias is supported; Normal Bias, Slope-scale Bias, and Reverse-Z Shadow are all `TARGET_UNIMPLEMENTED`. Negative/out-of-range bias belongs to the API error boundary; the GL API validates before `zcsr_gl_3d_begin`/`begin_shadow` and returns `false` + error log, without silently falling back to the default (the CPU oracle remains strictly `<` with no clamp).

**Other shadow parameters (not mixedly called bias):**

| Parameter | Semantics | Current status |
|---|---|---|
| depth-buffer neighborhood/texel offset (compare / texel-step offset) | PCF/filter kernel sampling step, not a geometric or depth bias | 3D GL `u_shadow_texel = 1/size`, 4 diagonal taps (no center tap); CPU oracle square kernel radius |
| shadow map resolution | Shadow map width/height (pixels) | 3D directional light `shadow_map_size`; defaults to 1024 when 0 |
| PCF kernel | Shadow comparison sampling kernel and weights; only directional light samples shadows, point/spot do not project | 3D GL 4 diagonal taps (no center tap, weight 0.25 each); CPU oracle radius clamped 0..3 |
| directional bounds | Directional light orthographic projection box left/right/up/down/near/far range | Provided by the caller via `light_view_projection`; automatic directional light Bounds are not promised, no automatic fitting field |

**3D Tier 0 capability table (implemented and unimplemented capabilities in separate columns):**

| Capability | Current status | Evidence / boundary |
|---|---|---|
| Scalar base color / tint, explicit directional/point/spot lights, directional light single shadow map, instance sorting/LOD/AABB culling, transparent per-instance depth sorting | Implemented | Existing paths in `glrender_3d.h` / `glrender_3d.c` / `glrender_3d_scene.c` |
| PBR-lite direct light with scalar metallic / roughness | Implemented | `zcsr_gl_3d_mesh_desc` in `gl_render3d.h` provides `pbr`, `metallic`, `roughness` scalars; `pbr=false` uses the Lambert path, `pbr=true` adds GGX direct light; `roughness <= 0` falls to 0.5, metallic/roughness are clamped to `[0,1]` in the shader; the `u_pbr` switch controls GGX direct light |
| Emissive (3D forward) | `TARGET_UNIMPLEMENTED` | The 3D shader has no `u_emissive`; final `lit = base*(ambient + light_sum)`; the G3 emissive of Path B Light2D belongs to another path |
| IBL / environment map | `TARGET_UNIMPLEMENTED` | The 3D shader has only the constant `u_ambient` and albedo sampling, no irradiance/environment sampler |
| Metallic map / Roughness map | `TARGET_UNIMPLEMENTED` | mesh_desc has only one albedo `texture`; no `u_metallic_tex` / `u_roughness_tex` |
| AO map | `TARGET_UNIMPLEMENTED` | The 3D shader has no AO sampling; `u_ambient` is a constant |
| Tangent-space normal map | `TARGET_UNIMPLEMENTED` (3D Tier 0 forward path) | The 3D GL forward path has no tangent-space normal map (normal passed directly as a vertex attribute only), no tangent/bitangent attribute and normal sampler; see the limitation note in §9. The Light2D geo normal map entry `zcsr_gl_l2d_geo_nmap_face` belongs to the 2D/2.5D G-buffer path, outside the 3D scope of this table; see `RENDER2D_CONTRACT.md` §5 |
| Distance / Atmospheric Grade | `OUT_OF_CURRENT_CONTRACT` | Final ruling: not included in the current contract; no new parameters / public C API / Uniform / capability commitment; the current 3D FS has no fog/atmosphere uniform; `grade_amount/grade_color` are constant palette linear blending, not a distance atmosphere term; semantics to be defined in the future |
| Scalar exposure | Implemented | 3D GL takes the value from `zcsr_linear_space_3d_binding.palette.exposure` (non-finite or ≤0 falls back to 1.0) as a linear multiplication; the Light2D scene lighting parameter defaults to 1.0 |
| Constant palette grade | Implemented; consumed by the neutral binding | 3D GL reads `grade_amount` / `grade_color` from `zcsr_linear_space_3d_binding.palette`, doing per-frame constant linear blending on albedo/tint before lighting; the parameter belongs to the P slot of the selected closed environment; the carrier does not choose an environment on its own |
| Tonemap shoulder | `TARGET_UNIMPLEMENTED` (3D Tier 0) | The current 3D does only linear exposure and writes a linear frame; the `x/(x+1)` shoulder is only in the Light2D deferred path |
| 1D per-channel LUT / final encode | Implemented | `zcsr_color_pipeline` provides a 1D LUT (not a 3D LUT), applied once at present/readback |
| G-buffer field completeness | Implemented | 3D is a forward path; the view/projection/camera position fields of the neutral binding `zcsr_linear_space_3d_binding` are all consumed in the begin/upload chain; the Light2D G-buffer four slots (albedo/position/normal/emissive) all have read/write |

**PBR / material / palette parameter attribution.** `metallic` and `roughness` are scalars in the ratio domain `[0,1]`, participating in the direct-light BRDF in linear space; `roughness` is clamped to a valid lower bound in the shader to avoid division by zero; they belong to the material/P slot and are not borrowed across envs. `emission` (self-emission) is a linear HDR color and belongs to the material/output target slot; the 3D Tier 0 currently has no input channel (`TARGET_UNIMPLEMENTED`), and the G3 emissive of Path B Light2D is not equal to supported 3D. Metallic map, roughness map, AO map, IBL, tangent-space normal map (all referring to the 3D Tier 0 forward path) are all `TARGET_UNIMPLEMENTED` target fields.

**Exposure and grade / LUT attribution table.**

| Parameter | Stage / attribution | Unit and color-space boundary | Current status and contract |
|---|---|---|---|
| `exposure` | Linear scaling after linear HDR and before tonemap/encode; env/output parameter | Positive scalar multiplication factor (EV conversion must be specified outside the field), applied only to linear HDR, not in the display domain | 3D GL takes the value from `zcsr_linear_space_3d_binding.palette.exposure` (non-finite or ≤0 falls back to 1.0); the Light2D scene lighting parameter defaults to 1.0 |
| `grade_amount` / `grade_color` | Currently per-frame constant linear blending | `grade_amount` ratio `[0,1]` or 0..1 clamped; `grade_color` linear RGB; must not be mixed with the 1D output LUT as the same concept | 3D GL reads `grade_amount` / `grade_color` from `zcsr_linear_space_3d_binding.palette` (applied to pre-lighting albedo/tint); the carrier consumes it per the closed-environment P slot carried by the binding |
| grade distance/atmosphere term | Not included in the current contract | No distance unit, attenuation function, or parameter defined | `OUT_OF_CURRENT_CONTRACT`: final ruling adds no parameters / public C API / Uniform / capability commitment; semantics to be defined in the future; no implementation evidence in the current source |
| `LUT` / final encode | Shared output layer, applied once at present/readback | 1D per-channel LUT (not a 3D LUT), mapping linear working space to display encoding; encoded once per frame | The existing `zcsr_color_pipeline` provides a 1D LUT; the Light2D and 3D paths share the linear working space; 3D Tier 0 has no tonemap shoulder (`TARGET_UNIMPLEMENTED`) |

---

## 13. References

- `docs/CAMERA_ARCHITECTURE.md`: module ownership of the four independent camera types, closed env bundle, carrier attribution, and extension contract.

- `docs/SPACE_CONTRACT.md`: classification of projection space, `pipeline_needs`, and the carriers provided by the current repository.

- `docs/PROJECTION_SOURCE_CONTRACT.md`: 2D/2.5D projection formula attribution, generation source (`tools/gen_camera_projection.py` + `projection/*.proj.json`), checked-in artifacts, and CPU/GL consumers.

- `docs/LIGHT2D_MATH_MODEL.md`: coordinates, projection, material, and lighting baseline of the 2.5D Light2D path.

- `docs/LINEAR_SPACE_ARCHITECTURE.md`: overall architecture of linear space, color, and the 3D baseline.

- `docs/RENDER2D_CONTRACT.md`: 2D/2.5D rendering contract and camera module boundaries.

---

## 14. Figure Index

All schematic diagrams in this document are stored as SVG in two themes: the light versions under `docs/assets/camera/` and the dark versions under `docs/assets/camera/dark/`. Each in-text figure is a `<picture>` element: the `prefers-color-scheme: dark` source selects the dark file, and the fallback image is the light file. The two sets differ only in color values; geometry, labels, and formulas are identical. The coordinate conventions, value-range premises, and formulas annotated in the figures follow the corresponding sections of the main text.

Only core symbols carry color; every other stroke, fill, formula, and warning uses ink or the gray scale, with state differences expressed by solid/hollow and solid/dashed strokes, weight, and text labels. The color key is the same in both themes and in all twelve figures:

| Color (light / dark) | Symbol type | Colored symbols |
|---|---|---|
| Red `#dc2626` / `#f85149` | X axis, X-aligned extents, camera right basis | `X`, `+X`, `x`, `R`, `l` |
| Green `#15803d` / `#3fb950` | Y axis, Y-aligned extents, camera up basis | `Y`, `+Y`, `y`, `U`, `t` |
| Blue `#2563eb` / `#58a6ff` | Z axis and forward basis | `Z`, `+Z`, `−Z`, `z`, `F` |
| Pink `#bf3989` / `#f778ba` | World-space points, directions, and the eye point | `O`, `e`, `eye`, `P`, `P₀`, `P_near`, `P_far`, `N`, `D`, `target`, `up_ref`, `p_world` |
| Purple `#8250df` / `#bc8cff` | Space-transition matrices, inverses, and transposes | `M`, `M_local`, `V`, `P_proj`, `P_ortho`, `P⁻¹`, `V⁻¹`, `C⁻¹`, `(M⁻¹)ᵀ`, `mat3(M)` |
| Orange `#bc4c00` / `#f0883e` | View, clip/homogeneous, NDC, depth, and screen quantities | `x_v`, `y_v`, `z_v`, `x_ndc`, `y_ndc`, `z_ndc`, `w`, `w_c`, `w_clip`, `w_h`, `p_clip`, `depth`, `view_depth`, `z_buf`, `s_x`, `s_y` |

The five mermaid flowcharts use the host renderer's default theme and carry no color directives, so they follow the viewer's light or dark mode.

| Figure | File (light / dark) | Content | Main-text location |
|---|---|---|---|
| 01 | `assets/camera/01_coordinate_pipeline.svg`<br>`assets/camera/dark/01_coordinate_pipeline.svg` | Coordinate space pipeline (M/V/P, clipping before ÷w, 2D/2.5D direct mapping note) | §1.2 |
| 02 | `assets/camera/02_camera_basis.svg`<br>`assets/camera/dark/02_camera_basis.svg` | Camera basis `R/U/F`, orthonormal unit conditions, and handedness `R×U=−F` | §4.2 |
| 03 | `assets/camera/03_view_matrix.svg`<br>`assets/camera/dark/03_view_matrix.svg` | View matrix and three-point product, `−Z` forward premise | §4.4 |
| 04 | `assets/camera/04_orthographic_vs_perspective.svg`<br>`assets/camera/dark/04_orthographic_vs_perspective.svg` | Orthographic vs perspective comparison: left column orthographic box/ortho_size see §5.3, right column perspective frustum and depth see §5.4 | §5.3 / §5.4 |
| 05 | `assets/camera/05_clip_and_ndc.svg`<br>`assets/camera/dark/05_clip_and_ndc.svg` | Clip → perspective divide → NDC, homogeneous w criterion and depth range; GL depth final rule (Normal-Z, Clip `[-1,1]`, Depth Range `[0,1]`, Clear Depth `1.0`, Depth Func `GL_LESS`, Reverse-Z not supported) | §7.1 / §12.1 |
| 06 | `assets/camera/06_picking_rays.svg`<br>`assets/camera/dark/06_picking_rays.svg` | Picking rays: perspective rays share the eye point / orthographic rays are parallel | §8 |
| 07 | `assets/camera/07_coordinate_conventions.svg`<br>`assets/camera/dark/07_coordinate_conventions.svg` | Z-up and Y-up conventions, restricted axis-mapping bridge, numerical self-check, and brief note on the `ortho_size` definition | §2.2 / §6.3 |
| 08 | `assets/camera/08_transform_chain.svg`<br>`assets/camera/dark/08_transform_chain.svg` | TRS transform chain, left/right multiplication, and memory layout/API interpretation as three separate things; 3D GL supports only `M_3x3=sR`; the submit boundary provides sR validation and rejects non-uniform/negative/zero/sheared/singular matrices; assets/instances may save a wider transform but it must be validated before entering; 2D/2.5D rules are independent, `tangents.w` is required only by the real tangent-space path | §3.6 / §9 |
| 09 | `assets/camera/09_ortho_box_and_ortho_size.svg`<br>`assets/camera/dark/09_ortho_box_and_ortho_size.svg` | Six orthographic-box boundaries, the three `ortho_size` semantics / half-height / full-height definition, and the orthographic matrix | §5.3 |
| 10 | `assets/camera/10_depth_distribution.svg`<br>`assets/camera/dark/10_depth_distribution.svg` | Perspective depth nonlinearity, orthographic linearity, Z-fighting cause and mitigation; GL depth final rule (`GL_LESS`, baseline explicit reset) | §7.2 / §12.1 |
| 11 | `assets/camera/11_normal_matrix.svg`<br>`assets/camera/dark/11_normal_matrix.svg` | Normal inverse-transpose derivation, numerical example, and limitation `CONFIRMED_NORMAL_TRANSFORM_LIMITATION` supported range (pure rotation / uniform positive scaling correct; non-uniform / single-axis negative / multi-axis negative / singular or zero scaling unsupported); the submit boundary provides sR validation and rejects illegal matrices | §9 |
| 12 | `assets/camera/12_unproject_and_plane.svg`<br>`assets/camera/dark/12_unproject_and_plane.svg` | Unproject chain, ray-plane intersection, rejection conditions; GL interval rule: Clip `[-1,1]`, Depth Range `[0,1]`, Clear Depth `1.0` | §8 / §12.1 |
