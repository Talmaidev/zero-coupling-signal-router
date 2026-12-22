# Camera and Projection Architecture

## 0. Tech Stack Overview Diagram

This document is the **module ownership and carrier boundary** documentation for the camera / projection layer. Mathematical definitions, coordinate conventions, derivations, and acceptance values belong to `CAMERA_MATH_MODEL.md`; the projection space registry and fail-closed semantics belong to `SPACE_CONTRACT.md`; the S/P/L algebra of the closed environments belongs to `LINEAR_SPACE_ARCHITECTURE.md`. When the three conflict, each is decided on its own main axis, not on wording.

The four camera types (2D, 2.5D, 3D orthographic, 3D perspective) are split by **projection identity**: each camera type is an independent type with its own complete computation (parameters -> coordinate convention -> own View -> forward projection -> inverse mapping and constraints -> failure conditions). They do not share one camera distinguished by id or flag, nor do they share one View with patches. An `env` is a matched bundle: **projection identity + shadow S + palette P + lighting L + internal FX**; the four `ENV_*` are four closed environments that cannot be cross-assembled.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  subgraph L0["L0 Product profile (selected once at build/startup; no in-frame switching)"]
    PP["Coordinator selects 1 closed env + 1 backend slot<br/>ENV_2D | ENV_2_5D | ENV_3D_ORTHO | ENV_3D_PERSPECTIVE<br/>Backend slots GL | VK | DX12 | Metal"]
  end

  subgraph L1["L1 Four independent strong-typed cameras (each with its own complete computation + own View)"]
    C2["CAM_2D · zcsr_camera_2d<br/>ZCSR_SPACE_2D_ORTHO / ZCSR_LINEAR_ENV_2D<br/>2D similarity · plane x/y · no height term<br/>Own View: center + p 2D similarity mapping<br/>Forward · ground inverse · failure conditions"]
    C25["CAM_2_5D · zcsr_camera_2_5d<br/>ZCSR_SPACE_2_5D_SHEAR / ZCSR_LINEAR_ENV_2_5D<br/>Height-shear affine · Z-up ground z=0<br/>Own View: height-shear view (u, v=y-cy-kz)<br/>Forward · known-height/ground inverse · null-space constraint"]
    C3O["CAM_3D_ORTHO · zcsr_camera_3d_ortho<br/>ZCSR_SPACE_3D_ORTHO / ZCSR_LINEAR_ENV_3D_ORTHO<br/>Parallel projection · Y-up ground y=0<br/>Own View: basis r',u',f + eye/scale<br/>Forward · ray×plane inverse · rejects depth<=0"]
    C3P["CAM_3D_PERSP · zcsr_camera_3d_persp<br/>ZCSR_SPACE_PERSPECTIVE / ZCSR_LINEAR_ENV_3D_PERSPECTIVE<br/>Central projection · Y-up ground y=0<br/>Own View: R/U/F basis + eye + q/half_h<br/>Forward · ray inverse · near/far clip"]
  end

  subgraph L2["L2 Four closed envs (env = projection identity + S + P + L + internal FX)"]
    E2["ENV_2D<br/>Projection identity · S_2D · P_2D · L_2D · FX_2D"]
    E25["ENV_2_5D<br/>Projection identity · S_2.5D · P_2.5D · L_2.5D · FX_2.5D"]
    E3O["ENV_3D_ORTHO<br/>Projection identity · S_3O · P_3O · L_3O · FX_3O"]
    E3P["ENV_3D_PERSPECTIVE<br/>Projection identity · S_3P · P_3P · L_3P · FX_3P"]
  end

  subgraph L2B["L2B Neutral 3D runtime binding (backend-neutral)"]
    BIND["zcsr_linear_space_3d_binding<br/>env_id/env · view/projection · camera_position · viewport<br/>shadow(S) · palette(P) · lights(L)"]
  end

  subgraph L3["L3 Carriers (consume the selected contract; do not own a second copy of formulas)"]
    PA["Path A CPU projection quad / sprite"]
    L2G["zcsr_light2d geo VS + deferred (2D k=0 / 2.5D k=height_shear)"]
    G3["GL 3D carrier glrender_3d / glrender_3d_scene<br/>Consumes the binding view/proj/S/P/L/palette/lights directly"]
  end

  subgraph L4["L4 Shared infrastructure and linear contract (backend-neutral)"]
    CORE["Scene/ECS · Render Graph · assets/mesh/glTF<br/>Linear workspace D/Q · linear compose/tonemap<br/>Vector/matrix/PCF utilities"]
  end

  subgraph L5["L5 Backend profile (one carrier encoding per API; no second projection formula)"]
    GL["GL 3.3 Core / GLES 3.2<br/>clip Z -1..1 · NDC Y up · column-major"]
    VK["Vulkan (reserved slot, TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y down"]
    DX["DX12 (reserved slot, TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y up · HLSL"]
    MTL["Metal (reserved slot, TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y up"]
  end

  AD["2.5D bridge adapter<br/>Restricted yaw=0, roll=0, pitch∈(0,90]<br/>The adapter is not a fifth camera; it does not merge projection identities"]

  PP -->|"zcsr_linear_space_select"| E2
  PP -->|"zcsr_linear_space_select"| E25
  PP -->|"zcsr_linear_space_select"| E3O
  PP -->|"zcsr_linear_space_select"| E3P
  E2 -->|"1:1"| C2
  E25 -->|"1:1"| C25
  E3O -->|"1:1"| C3O
  E3P -->|"1:1"| C3P
  E2 --> PA
  E25 --> L2G
  E25 --> PA
  C3O --> BIND
  C3P --> BIND
  E3O --> BIND
  E3P --> BIND
  BIND --> G3
  PA --> CORE
  L2G --> CORE
  G3 --> CORE
  CORE --> GL
  CORE -.-> VK
  CORE -.-> DX
  CORE -.-> MTL
  C3O -.->|"restricted parameter conversion"| AD
  AD -.->|"outputs 2.5D parameters"| C25
  classDef reserved stroke-dasharray: 5 5
  class VK,DX,MTL,AD reserved
```

Reading rules:

- **L0 selects only; it produces no formulas.** `zcsr_linear_space_select` selects one closed env and one backend slot per call; the env is not switched within a frame, and the backend is not switched per map or per mode. An unknown env, unknown backend, or unimplemented slot returns `false` and writes no output; there is no rename or disguised fallback.
- **L1 is four parallel strong-typed camera types.** Each node internally contains its own parameters, coordinate convention, own View, forward projection, inverse mapping, and failure conditions; there is no "one camera + projection id" and no "one shared View".
- **L1 to L2 is a one-to-one strong binding.** Each camera type feeds only its own env; an env cannot swap only the projection slot while keeping another S/P/L.
- **L3 consumes the contract only.** A carrier must not hold a second copy of view/projection/S/P/L formulas: 2D/2.5D carriers consume only the camera View uniform; 3D carriers consume only the view/projection/S/P/L/palette/lights provided by the neutral 3D binding, and do not rebuild a second view/proj from eye/target/up, nor independently define a second S/P/L.
- **L4 is consumed read-only.** The shared layer provides the linear workspace, D/Q, linear compose, vector/matrix, and PCF utilities; it carries no env selection and does not define a projection for any camera type.
- **L5 re-encodes only the carrier.** The backend profile describes encoding differences such as the clip depth range, NDC Y direction, matrix layout, and reverse-Z; it does not reopen projection formulas.
- **Dashed lines mean "restricted adapter" or "reserved, unconnected slot"**; they do not mean identity merge. The 2.5D bridge only converts 3D orthographic parameters to 2.5D parameters under the yaw=0, roll=0 condition; it changes neither side's formula and is not a new camera type.

## 1. Scope and Terminology

### 1.1 Projection Identities and Camera Types

Every projection identity has a unique strong-typed enum name, a unique matched env name, and an independent camera type. The four strong-typed camera types `zcsr_camera_2d`, `zcsr_camera_2_5d`, `zcsr_camera_3d_ortho`, `zcsr_camera_3d_persp` live in separate public headers and modules, each owning its complete computation and own View. No compatibility shell, shared base class, or parameter-block branch exists. The 2D/2.5D CPU forward and GLSL fragments are produced by each camera's independent generation source into in-tree products (see `docs/PROJECTION_SOURCE_CONTRACT.md`); there is no hand-written second projection arithmetic, and the two identities are not merged into one shared parameter block or one `u_k` branch.

| Projection identity | space id (`zcsr_space_id`) | name string | env id (`zcsr_linear_env_id`) | strong-typed camera (sole implementation) |
|---|---|---|---|---|
| 2D orthographic similarity | `ZCSR_SPACE_2D_ORTHO` | `"2d_ortho"` | `ZCSR_LINEAR_ENV_2D` | `zcsr_camera_2d` |
| 2.5D height shear | `ZCSR_SPACE_2_5D_SHEAR` | `"2_5d_shear"` | `ZCSR_LINEAR_ENV_2_5D` | `zcsr_camera_2_5d` |
| 3D orthographic | `ZCSR_SPACE_3D_ORTHO` | `"3d_ortho"` | `ZCSR_LINEAR_ENV_3D_ORTHO` | `zcsr_camera_3d_ortho` |
| 3D perspective | `ZCSR_SPACE_PERSPECTIVE` | `"perspective"` | `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` | `zcsr_camera_3d_persp` |

- The four strong-typed cameras are implemented in `include/zcsr/camera_2d.h`, `camera_2_5d.h`, `camera_3d_ortho.h`, `camera_3d_persp.h` and the corresponding `modules/camera_2d`, `camera_2_5d`, `camera_3d_ortho`, `camera_3d_persp`; they share no internal base class or parameter-block branch.
- The documented abbreviation of `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` is `ENV_3D_PERSPECTIVE` / `ENV_3D_PERSP`; `ZCSR_SPACE_PERSPECTIVE` is the existing enum name in `zcsr_space_id`. The two are not the same enum and must not be interchanged.
- 2D and 2.5D meet algebraically at `k = 0` (2D is the algebraic special case of 2.5D at `k = 0`), but **an algebraic special case is not an identity merge, nor a branch definition of the same camera type**: 2D has its own complete computation, and 2.5D has its own complete computation.
- 3D orthographic and 3D perspective are two independent camera types, not a runtime projection enum on one camera.

### 1.2 Target Definition vs. Code Status

Status labels: `CONFIRMED_MATH` (math/derivation confirmed), `CONFIRMED_NORMAL_TRANSFORM_LIMITATION` (normal-transform limitation confirmed for the complete source chain; does not mean the implementation is correct), `TARGET_UNIMPLEMENTED` (target capability or backend not implemented), `ACCEPTED_LIMITATION` (product-accepted capability boundary), `OUT_OF_CURRENT_CONTRACT` (explicitly excluded from the current contract, e.g. Distance/Atmospheric Grade). A settled rule is distinct from implementation status: reserved slots that are not wired up are not labeled implemented.

- The four camera types each run an independent complete computation and hold their own View; module boundaries are not merged into a common base struct or a common rotation API.
- The four `ENV_*` pure-C modules and `zcsr_linear_env_id` already exist. 2D / 2.5D bind the lighting pass through the zcsr_light2d minimal input contract; the two 3D envs hand view/projection/S/P/L to the GL 3D carrier through the neutral 3D binding.
- zcsr_light2d does not select an environment internally, does not call a render environment factory, and does not receive a whole render environment object: render environment selection is done by the external Coordinator and passed in as the minimal `zcsr_light2d_env_input`. The mapping helper `zcsr_light2d_env_kind_from_linear_env` is declared in `include/zcsr/linear_space/light2d_bridge.h`; `light2d.h` does not include any `linear_space` header. Unbound or mismatched camera type fails closed at lighting begin, with no LEGACY fallback.
- The GL 3D linear pipeline is the only implemented 3D carrier: it consumes the neutral 3D binding's view/projection/S/P/L/palette/lights; when the binding is illegal, `zcsr_gl_3d_begin` rejects before any GL state is modified. Vulkan / DX12 / Metal adapters are reserved slots; there is no adapter code in the tree.

## 2. Ownership Map

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart LR
  subgraph CAM["Four independent strong-typed cameras (each owns its complete computation and own View)"]
    C2["CAM_2D · zcsr_camera_2d<br/>Independent module/View; 2D similarity formula"]
    C25["CAM_2_5D · zcsr_camera_2_5d<br/>Independent module/View; height-shear formula"]
    C3O["CAM_3D_ORTHO · zcsr_camera_3d_ortho<br/>Independent module/View; parallel projection formula"]
    C3P["CAM_3D_PERSP · zcsr_camera_3d_persp<br/>Independent module/View; central projection formula"]
  end

  subgraph ENV["Four closed env bundles (1:1)"]
    E2["ENV_2D"]
    E25["ENV_2_5D"]
    E3O["ENV_3D_ORTHO"]
    E3P["ENV_3D_PERSPECTIVE"]
  end

  subgraph CAR["Carriers"]
    PA["Path A CPU quad / sprite"]
    L2G["zcsr_light2d geo VS + deferred"]
    BIND["Neutral 3D binding"]
    G3["glrender_3d / glrender_3d_scene"]
  end

  C2 --> E2 --> PA
  C25 --> E25 --> L2G
  E25 --> PA
  C3O --> E3O --> BIND
  C3P --> E3P --> BIND
  BIND --> G3
```

Ownership rules:

- `CAM_2D` owns the complete 2D similarity computation and its own 2D View; it does not read 3D parameters and performs no perspective division.
- `CAM_2_5D` owns the complete height-shear computation and its own shear View; it does not read 3D basis vectors and performs no perspective division.
- `CAM_3D_ORTHO` owns the 3D orthographic basis vectors, View, parallel projection, and ray inverse; it does not share `CAM_3D_PERSP`'s camera pose or projection matrix.
- `CAM_3D_PERSP` owns the 3D perspective View, central projection, perspective division, near/far clip, and ray inverse; it is the only camera type in this engine with perspective division and depth-dependent pixels per unit.
- `zcsr_glrender` consumes records; it does not select a camera or re-derive projection formulas.
- `height_shear` (`k = cot(theta)`) is held only by `zcsr_camera_2_5d`; no module may define a second shear constant.

### 2.1 Zero-Coupling Definition and Dependency Trade-offs

- Zero-coupling = not depending on another module's internal implementation, and not being reverse-linked by an env / camera to the GL carrier; not calling another module's static / internal functions and not including another module's internal header; orchestration goes through the host over stable boundaries. **It does not mean there is no interface contract.** A public strong-typed ABI / header / opaque handle dependency is not an implementation-layer dependency: reading public struct fields through public entries and constructing a neutral binding are coordination adaptation and do not constitute implementation coupling. Contracts are owned by the host / ABI boundary; modules expose only the minimal public entry.
- Coordination-adaptation exceptions (registered alongside `zcsr_scene_submit_*`): `zcsr_linear_space_bind_3d_ortho` / `zcsr_linear_space_bind_3d_persp` (3D binding builders that construct the neutral 3D binding through the public `view_make` and public struct fields), `zcsr_linear_space_bind_light_ortho`, and the CPU oracle of each env (`env->project` / `shadow` / `palette` / `light` test ground truth). These exceptions read only public strong-typed data, do not reverse-change camera ownership, do not link the GL carrier, and do not call camera internals; the GL carrier must not depend on camera internals.
- Camera type and env modules are pure C, with no GL header, no heap, no window, and no renderer-target link; carriers consume their public contract.
- Small vector / matrix operations may keep an independent implementation inside each camera type (each camera computes only what it needs); whether to switch to an existing stable math library is an independent architecture decision and does not change the ownership boundaries above.

## 3. Camera-Type Contract Summary

The normative definition of parameters, coordinate conventions, own View, forward projection, inverse mapping, domain, and failure conditions for each camera type is in `CAMERA_MATH_MODEL.md` §4.2 and §5.1–§5.4; this section keeps only the architecture-level conclusions below.

| Item | CAM_2D | CAM_2_5D | CAM_3D_ORTHO | CAM_3D_PERSP |
|---|---|---|---|---|
| space / env enum | `ZCSR_SPACE_2D_ORTHO` / `ZCSR_LINEAR_ENV_2D` | `ZCSR_SPACE_2_5D_SHEAR` / `ZCSR_LINEAR_ENV_2_5D` | `ZCSR_SPACE_3D_ORTHO` / `ZCSR_LINEAR_ENV_3D_ORTHO` | `ZCSR_SPACE_PERSPECTIVE` / `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` |
| world convention | plane x/y | Z-up | Y-up | Y-up |
| input | 2D ground point | 3D (x, ground depth, height) | 3D (target + yaw/pitch/roll + distance + ortho_size) | 3D (eye + yaw/pitch + fov_y + near/far) |
| own View | 2D similarity (center + p) | height-shear view (`y − c_y − kz`) | basis `r', u', f` + eye/scale | yaw->pitch rotation about eye, `depth = −z_v` |
| algebra | similarity / affine | affine height shear, nullity 1 | rank-2 parallel projection | central projection + perspective division |
| inverse | ground unique inverse | needs known height or plane | ray × plane | ray × plane |
| failure domain | `p<=0`, `W/H<=0`, non-finite | same + `k` non-finite/`<0` | `depth<=0`, parallel plane, `λ<0`, `ortho_size<=0`; `view_make` additionally rejects a degenerate basis (non-finite / ‖basis‖² deviates from 1 by more than ±2e-3 / dot product >1e-3 / `F×R` near zero) | `depth<=near`, `depth>far`, parallel plane, `λ<0`; `view_make` additionally rejects a degenerate basis (same as left) |
| implementation type | `zcsr_camera_2d` | `zcsr_camera_2_5d` | `zcsr_camera_3d_ortho` | `zcsr_camera_3d_persp` |
| normative spec | `CAMERA_MATH_MODEL.md` §5.1 | `CAMERA_MATH_MODEL.md` §5.2 | `CAMERA_MATH_MODEL.md` §5.3 | `CAMERA_MATH_MODEL.md` §5.4 |

**Invariants**

- Orthographic distance contract: `distance < 0` is rejected while `distance = 0` is legal (`e = t`; R/U/F are still constructed from independent Euler angles and are not invalidated); any non-finite target / yaw / pitch / roll / distance / ortho_size is rejected. This is not an unconditional `distance <= 0` rejection.
- The `view_make` guard is a degeneracy fallback, not a complete orthonormality check: it returns false and does not write `out_view` when the inputs/eye point are non-finite or the rebuilt basis is degenerate (non-finite, ‖basis‖² deviates from 1 by more than ±2e-3, pairwise dot product > 1e-3, or the basis cross product `F × R` is near zero, i.e. `|F × R|² < 1e-12`). Closed-form Euler vertical attitude (pitch = ±90) remains legal; the fixed GL orthographic light camera is built at pitch=90.
- Perspective parameter domain: `0 < near_z < far_z`, `0° < fov_y < 180°`; any non-finite value is rejected. Forward visible depth is the intentional half-open interval `near < depth ≤ far` (near plane excluded, far included). The three layers are kept separate: parameter legality (`view_make` / `set_clip`), forward visible depth (`project`), and inverse ray intersection (which does not re-check near/far); do not change the boundary to double-sided inclusion for unified wording.
- 2.5D pitch domain: finite pitch outside `(0°, 90°]` (`pitch <= 0` or `pitch > 90`) is rejected directly by `zcsr_camera_2_5d_set_pitch_deg`, state stays unchanged, and there is no convenience clamp; non-finite pitch is rejected, and non-finite or `< 0` `k` is rejected. At `pitch = 90°`, `k = cot(90°) = 0` is legal.
- The sole definition of `ortho_size` is the visible vertical half-height `S_v`: `s = H / (2·ortho_size)`; the visible half-width is `S_v · W/H`.
- Perspective pixel size for a billboard of width `w`: `px = w · (H/2) · q / depth`. Both axes use `H/2`; the horizontal aspect ratio is already carried by the horizontal field of view, so `W/2` cannot serve as the horizontal pixel radius (`CAMERA_MATH_MODEL.md` §5.4).
- Common rejections: `p <= 0`, viewport `W <= 0` or `H <= 0`, and non-finite results are rejected.
- The CPU orthographic forward performs only screen mapping and camera forward depth; it does not execute near/far clipping. `project` succeeding does not mean the point lies in the binding-layer render depth range; near/far are binding-layer render frustum constraints.

## 4. Relations Between Camera Types and the 2.5D Bridge

### 4.1 Algebraic Relations Are Not a Merge Licence

- `CAM_2D` is the algebraic special case of `CAM_2_5D` at `k = 0`; the two still have independent processes and independent carriers.
- Isotropic 2.5D is the special case `p_x = p_y`, i.e. the current `zcsr_camera_2_5d` single-scalar `px_per_unit` implementation form.
- Anisotropic 2.5D (independent `p_x`, `p_y`, `TARGET_UNIMPLEMENTED`) algebraically equals `CAM_3D_ORTHO` with `yaw = 0`, `roll = 0` when `p_x = s`, `p_y = s sin(theta)`, `k = cot(theta)`, `c_y = t_z − cot(theta) t_y`; this equivalence is a math-extension conclusion, not a conclusion of the current isotropic implementation.
- `CAM_3D_PERSP` introduces `1 / depth` and `w_clip` on top of the `CAM_3D_ORTHO` algebra; it is not "orthographic plus a scale factor".
- `CAM_2_5D` is not "3D orthographic with a shallower pitch": the height-shear view and the ground metric are its own invariant set, independent of `CAM_3D_ORTHO` (see §3 and `CAMERA_MATH_MODEL.md` §5.2).

The algebraic inclusion relations are detailed in `CAMERA_MATH_MODEL.md` §1.3 and §6.1.

### 4.2 Restricted Approximation Adapter: 2.5D Bridge

The bridge is a **restricted approximation adapter**, not an exact bridge and not a projection shared with or equivalent to 3D orthographic: `CAM_3D_ORTHO` is converted to 2.5D parameters only under the restricted slice, and the formulas, identities, and Views on both sides stay independent.

- Allowed slice: `yaw = 0`, `roll = 0`, `pitch ∈ (0°, 90°]`. The bridge math domain is `(0°, 90°]`; finite pitch outside the interval is rejected directly by `zcsr_camera_2_5d_set_pitch_deg`, with no convenience lower-bound clamp.
- Axis mapping: the bridge in `CAMERA_MATH_MODEL.md` §6 uses the coordinate relabeling `(x_2.5, y_2.5, z_2.5) ↔ (x_3D, y_3D, z_3D) = (x, z, y)`, whose determinant is `−1` (reflection). It is positioned as a restricted math-comparison bridge: it matches screen metrics only under `yaw = 0`, `roll = 0`, `pitch ∈ (0°, 90°]`; it must not be treated as a general world-coordinate transform, and one must not assume cross products, normals, or winding order are preserved. The handedness-preserving rotation mapping `(x, y, z) → (x, z, −y)` has determinant `+1` and is an alternative note only; it must not be mixed directly with the §6 bridge parameters (see `CAMERA_MATH_MODEL.md` §2.2, §6.3).
- Let `s = H / (2 * ortho_size)`. The current bridge follows Scheme B (`zcsr_scene_submit_camera_2_5d`): `p = s·sin(pitch)`, `k = cot(pitch)`, `c_x = t_x`, `c_y = t_z − cot(pitch) t_y`.
- Approximation boundary (the capability boundary of the current single-scalar `px_per_unit` isotropic 2.5D camera): Scheme B makes ground depth and height agree term-by-term with 3D orthographic; the horizontal direction is compressed by `sin(pitch)`. A single scalar `p` cannot match both the horizontal `s` and the ground depth `s sin(pitch)`; cross-direction consistency needs an independent longitudinal PPU (anisotropic extension, `TARGET_UNIMPLEMENTED`), otherwise some direction's compression must be accepted under restricted attitude. The trade-off details are in `CAMERA_MATH_MODEL.md` §6.2–§6.4.
- 90° legal endpoint: at `pitch = 90°`, `k = cot(90°) = 0` (pure top-down); `k = 0` is legal and not rejected; the bridge and `zcsr_camera_2_5d_set_pitch_deg` agree on this definition.
- Non-zero yaw or roll must be rejected; there is no silent projection.
- The adapter outputs 2.5D parameters only; it does not change the 2.5D formula and does not turn `CAM_3D_ORTHO` into a 2.5D camera. It is not a fifth camera.
- No generic fix that changes a single coefficient achieves exact cross-direction coincidence. If the product switches to Scheme A (`p = s`, `k = cos(pitch)`), both `p` and `k` must change together. Axis trade-off: Scheme A matches horizontal and height, ground depth off by `1/sinθ`; Scheme B matches ground depth and height, horizontal compressed by `sinθ`; both are product metric choices under isotropic single PPU and do not constitute a full four-direction projection equivalence. Scheme A is a legal product choice kept alongside Scheme B; see `CAMERA_MATH_MODEL.md` §6.4.

The math derivations for this section are unified under `CAMERA_MATH_MODEL.md` §6.2–§6.4.

## 5. Closed Environment Env Bundles (Projection Identity + S + P + L + Internal FX)

An `env` is a matched set, not an assembleable control cell. The public slots of `zcsr_linear_env` (`include/zcsr/linear_space/env.h`) are `id`, `config_valid`, `project`, `shadow`, `palette`, `light`; `config` is a tagged union (`zcsr_env_2d_config` / `zcsr_env_2_5d_config` / `zcsr_env_3d_config`). The env validates `id` first and then reads the corresponding member; cross-type config is rejected rather than silently reinterpreted.

`env->project` carries only the projection identity / config contract and the test CPU oracle: it does not own, copy, or rewrite the camera's forward projection, inverse mapping, View, or basis formulas. The 2D / 2.5D oracle arithmetic reuses the camera identity's generation single source (or public `sort_key`); the 3D oracle only applies the binding matrix. Sole ownership of projection formulas belongs to the strong-typed camera module. The oracle is test-only ground truth; the GL carrier and binding builder do not consume it.

| env (strong-typed enum) | projection identity (camera type) | shadow `S` | palette `P` | lighting `L` | internal FX `FX` | current carrier status |
|---|---|---|---|---|---|---|
| `ZCSR_LINEAR_ENV_2D` | `ZCSR_SPACE_2D_ORTHO` / `CAM_2D` | `S_2D`: 2D AABB mask/extrusion | `P_2D`: indexed palette/ramp | `L_2D`: radial light, 2D distance, no `N·L` | `FX_2D`: 2D art approximation (this env only) | Path A sprite CPU mapping + zcsr_light2d deferred minimal-input binding |
| `ZCSR_LINEAR_ENV_2_5D` | `ZCSR_SPACE_2_5D_SHEAR` / `CAM_2_5D` | `S_2.5D`: height-prism ray/mask | `P_2.5D`: ramp + height tint | `L_2.5D`: 3D distance + `N·L`, radial fade | `FX_2.5D`: effects inside the height-shear view | zcsr_light2d geo VS (`u_k`) + deferred minimal-input binding |
| `ZCSR_LINEAR_ENV_3D_ORTHO` | `ZCSR_SPACE_3D_ORTHO` / `CAM_3D_ORTHO` | `S_3O`: directional light shadow map (orthographic projection) | `P_3O`: material albedo + tint | `L_3O`: parallel light, no distance attenuation (albedo·tint + PCF) | `FX_3O`: effects inside the orthographic view | neutral 3D binding -> GL 3D carrier; parallel-light strategy only |
| `ZCSR_LINEAR_ENV_3D_PERSPECTIVE` | `ZCSR_SPACE_PERSPECTIVE` / `CAM_3D_PERSP` | `S_3P`: single directional/orthographic shadow map (Tier 0; point/spot sample it when shadows are enabled) | `P_3P`: material + tint + linear grade | `L_3P`: point/spot light, `1/r²` attenuation + spot smoothcone | `FX_3P`: effects inside the perspective view (grade belongs to `P_3P` / this env; Distance/Atmospheric Grade is `OUT_OF_CURRENT_CONTRACT`) | neutral 3D binding -> GL 3D carrier; point/spot strategy |

- Light-kind strategy is data-driven with the env descriptor: the allowed light-kind set of each env is the `zcsr_linear_env.allowed_light_kinds` bitmask, queried through `zcsr_env_allows_light(env, kind)`. In `zcsr_linear_binding_3d_is_valid`, the binding layer validates each bound light against the strategy bitmask of the bound env descriptor; it does not rebuild the strategy by branching on `env_id`. The camera module does not select the light kind, and the env tagged config has no strategy field. For a disallowed light kind, `env->light` output stays 0; the caller must pre-check through `zcsr_env_allows_light` and must not treat zero output as that light kind being available.

No cross-assembly:

- There is no public selector that takes the projection from `ENV_2D` and the lighting from `ENV_3D_PERSPECTIVE`; changing env means changing the whole row.
- 2D / 2.5D shadow/palette/light must not be promoted to 3D generic formulas; 3D depth attachments and shadow maps must not be faked with the 2.5D height-shear pipeline.
- Shared utilities (material decode, `zcsr_shadow_pcf`, linear compose, vector/matrix) do not equal a shared env entry or formula authority.

`zcsr_light2d_scene_lighting` (ambient/sun/exposure/ambient_occlusion inputs) is only host scene lighting parameters, not the owner of the env contract; env contract ownership stays with the closed env and the Coordinator.

## 6. Capacity Is Not Projection

zcsr_light2d capacity is owned by the caller and is orthogonal to projection identity:

- `zcsr_light2d_limits` carries `max_lights`, `max_occluders`, `max_occluder_verts`. The three only determine the caller's buffer sizes; they are not derived from the quality tier.
- `zcsr_light2d_limits_default(preset)` is only an example: LOW=16 / MEDIUM=32 / HIGH=64 / ULTRA=64 light records, 64 occluders × 16 vertices. The product / backend may pass any legal limits to `zcsr_light2d_create_ex`.
- The quality tier selects the forward/deferred algorithm and the default light/shadow buffer resolution; it does not limit how many lights or occluders the caller stores, and it does not change the projection identity or the env identity.
- Every registered occluder participates in both the mask pipeline and the ray traversal. The ray box is stored in an RGBA32F texture held by the renderer, with width `max_occluders * 2`; when capacity exceeds `GL_MAX_TEXTURE_SIZE`, the upload fails explicitly, and the shader loops to `u_BoxCount`. There is no engine-defined cap and no silent truncation.

## 7. Unified Management vs. Independent Camera Types

A unified entity model: one camera entity has `Transform::Translation`, `Camera::Projection`, and exactly one `Camera::OrthoProjection` (`scale`, visible height `10/scale`) or `Camera::PerspectiveProjection` (`angle`, vertical FOV); the same entity switches projection by adding/removing components, and the renderer constructs the view and projection matrices and performs frustum culling; there is no separate 2.5D height-shear camera.

A unified camera object is a **management way**, not a formula: the orthographic and perspective math still exists behind the components. For a 2D-first engine it shrinks the API, but changes to projection state, command recording, and the shader contract touch all backends at once.

ZCSR chooses to split by projection identity at the **type and contract layer**:

- The four camera types each own their complete computation and own View; the 2D/2.5D ground metric and height shear, the 3D orthographic pitch compression, and the 3D perspective depth division are four different invariant sets.
- The four `ENV_*` each close-bundle S/P/L/FX; mesh, RHI, assets, Render Graph, linear workspace, and math tools are shared.
- Changing one projection formula, shadow projection, or lighting model does not touch another camera type; the update blast radius and failure domain are localized.
- This is not splitting into four renderers: splitting the shared layer would duplicate expensive infrastructure and raise maintenance cost.

Rule: **projection identity and env are split because invariants conflict; mesh/RHI/assets/Render Graph are shared because the contract is common; the product profile selects one bundle, with no per-map / per-mode switching.** The full argument is in `CAMERA_MATH_MODEL.md` §1.4.

## 8. Tech Stack Architecture: Environment × Backend

This section expands the §0 stack diagram on the two axes of "environment × backend". `LINEAR_SPACE_ARCHITECTURE.md` defines the S/P/L algebra of the closed environments; `ARCHITECTURE.md` defines the backend matrix and selection; this section states what each layer owns when the backend changes.

### 8.1 Two Independent Axes

**Axis 1: projection identity / closed environment (one of four).** Each env = `projection identity + S + P + L + internal FX`. `ENV_2D`, `ENV_2_5D`, `ENV_3D_ORTHO`, `ENV_3D_PERSPECTIVE` are the complete set. The product profile selects one; two envs are not combined in one frame. The env module is pure C: no GL header, zero heap, no window, and no renderer-target link.

**Axis 2: backend carrier (one per API).** GL/GLES is the only implemented carrier (`zcsr_glrender` and its platform leaves). Vulkan, D3D12, and Metal are reserved slots at the diagram/contract layer; there is no adapter code in the tree.

Beyond the two axes, **the linear work contract is not env-exclusive**: all envs and backends share the linear workspace, decode-once input, encode-once output, linear RGB types, and the `linear_env_common` math/PCF/sampling utilities. What is exclusive: the selected env's shadow formula `S`, palette formula `P`, lighting model `L`, internal FX, and the projection semantics and own View fed to them.

```mermaid
%%{init: {'theme':'dark', 'themeVariables': {'background':'#0d1117','mainBkg':'#161b22','primaryBorderColor':'#30363d','lineColor':'#8b949e','textColor':'#e6edf3','primaryTextColor':'#e6edf3','clusterBkg':'#0d1117','clusterBorder':'#30363d','edgeLabelBackground':'#161b22'}}}%%
flowchart TB
  subgraph PROFILE["Product profile (selected once at build/startup)"]
    PP["1 closed env<br/>ENV_2D / ENV_2_5D / ENV_3D_ORTHO / ENV_3D_PERSPECTIVE<br/>+ 1 backend slot GL / VK / DX12 / Metal"]
  end

  subgraph UPPER["Shared upper layer (backend-neutral)"]
    SC["Scene / ECS, culling, LOD"]
    RG["Render Graph / pass descriptors"]
    AS["Assets / mesh / texture / glTF"]
  end

  subgraph CAM["Four independent strong-typed cameras (each complete computation + own View)"]
    C2["CAM_2D / ZCSR_SPACE_2D_ORTHO"]
    C25["CAM_2_5D / ZCSR_SPACE_2_5D_SHEAR"]
    C3O["CAM_3D_ORTHO / ZCSR_SPACE_3D_ORTHO"]
    C3P["CAM_3D_PERSP / ZCSR_SPACE_PERSPECTIVE"]
  end

  subgraph ENV["Four closed envs (projection identity + S + P + L + FX)"]
    E2["ENV_2D"]
    E25["ENV_2_5D"]
    E3O["ENV_3D_ORTHO"]
    E3P["ENV_3D_PERSPECTIVE"]
  end

  subgraph CORE["Shared linear and math contract (written once)"]
    DQ["Linear workspace · decode once / encode once<br/>Linear RGB types · compose/tonemap · vector/matrix and PCF utilities"]
  end

  subgraph CARRIER["Backend carriers (one per API)"]
    GLC["GL carrier<br/>zcsr_glrender / gl_render3d.h + GL shaders<br/>clip Z -1..1 · NDC Y up · column-major"]
    VKC["VK carrier (TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y down"]
    DXC["DX12 carrier (TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y up · HLSL matrix rules"]
    MTC["Metal carrier (TARGET_UNIMPLEMENTED)<br/>Math reference: clip Z 0..1 · NDC Y up"]
  end

  subgraph PLAT["Platform leaves"]
    PGL["Win32/WGL, X11/GLX, Wayland/EGL, Cocoa"]
    PNA["VK/DX12 native graphics surface and swapchain leaves (reserved)"]
  end

  PP --> C2
  PP --> C25
  PP --> C3O
  PP --> C3P
  C2 --> E2
  C25 --> E25
  C3O --> E3O
  C3P --> E3P
  UPPER --> ENV
  UPPER --> CORE
  ENV --> CORE
  GLC -->|"consumes selected env contract / neutral binding"| ENV
  GLC --> CORE
  VKC -.-> ENV
  VKC -.-> CORE
  DXC -.-> ENV
  DXC -.-> CORE
  MTC -.-> ENV
  MTC -.-> CORE
  GLC --> PGL
  VKC -.-> PNA
  DXC -.-> PNA
  MTC -.-> PNA
  classDef reserved stroke-dasharray: 5 5
  class VKC,DXC,MTC,PNA reserved
```

Environment modules never include or link the carrier; the carrier consumes the contract only for the env selected by the product profile.

### 8.2 Backend Switching: What Changes and What Does Not

Switching backend does not reopen the contracts of the four camera types and four envs; it re-encodes and implements the carrier for the new backend profile.

Rewritten per backend:

- Backend profile: encodes the clip depth range, NDC Y direction, viewport origin/direction/size, depth range, reverse-Z, depth clear value, depth compare op, depth format, vector convention, storage layout, multiplication order, front-face winding, negative viewport height, texture coordinate origin, uniform layout, shading language, and entry point. Representative field names: `clip_depth_min/max`, `ndc_y_sign`, `matrix_storage_order`, `front_face_winding`, `reverse_z`; the full field spec is in `CAMERA_MATH_MODEL.md` §12.1. The GL row follows the GL source contract; VK/DX12/Metal are reserved math references.
- Carrier: shader variants for the selected env, pipeline state, resource binding, render pass, synchronization, swapchain/present.
- Invariant replay: the same set of env acceptance values and invariants apply to the new carrier; a difference in result is a carrier defect, not a new formula.

Not rewritten:

- The complete computation, View, and derivation of the four camera types;
- The four closed env modules (S/P/L decomposition, validation, fail-closed id check, CPU oracle);
- The shared linear contract (decode once, linear compose, encode once);
- Scene/ECS, assets/mesh, Render Graph, culling/LOD, and product profile selection rules.

Changing only the invocation layer is not the whole difference: upper-layer call sites stay unchanged only when they call the backend-neutral RHI/command/resource contract; that contract is a design slot, and GL types are exposed.

### 8.3 Production/Consumption Chain and Carrier Boundaries

**Coordinator (the only public selector).** `include/zcsr/linear_space/coordinator.h` is the sole public selector on the environment × backend two axes: `zcsr_linear_space_env_backend_status(env, backend)` returns `IMPLEMENTED` / `TARGET_UNIMPLEMENTED` by the actual slot; `zcsr_linear_space_select(env, backend, out)` writes `*out` only when that slot is `IMPLEMENTED`; an unknown env/backend or unimplemented slot returns `false` and leaves `*out` untouched. The four GL slots are `IMPLEMENTED`; all Vulkan/D3D12/Metal slots are `TARGET_UNIMPLEMENTED`, architecture slots only.

**2D / 2.5D production chain.**

- zcsr_light2d holds a strong-typed camera pointer through `zcsr_light2d_set_camera_2d` / `zcsr_light2d_set_camera_2_5d`, paired with the minimal `zcsr_light2d_env_input` (`ENV_2D` / `ENV_2_5D` only); unbound or mismatched camera type fails closed, with no LEGACY fallback.
- The mapping helper `zcsr_light2d_env_kind_from_linear_env` (`include/zcsr/linear_space/light2d_bridge.h`) maps only `ENV_2D → ENV_2D` and `ENV_2_5D → ENV_2_5D`; a 3D id returns `false` and leaves the output untouched.
- Sprite drawing: `zcsr_sprite_draw` takes `const zcsr_camera_2d*`; `zcsr_sprite_draw_at_height` takes `const zcsr_camera_2_5d*`.
- GL 2D geometry carrier `modules/glrender/glrender_l2d_geo.c`: 6 programs (2D / 2.5D × flat color / textured / normal-mapped), static registry `g_geo[GEO_CAM_COUNT][GEO_VAR_COUNT]`; each VS embeds the corresponding camera's generated GLSL macro (`ZCSR_GLSL_CAMERA_2D_PROJECTION` / `ZCSR_GLSL_CAMERA_2_5D_PROJECTION`, products in `include/zcsr/generated/`). The 2D 3 programs do not declare `u_k`; the 2.5D 3 programs declare `u_k`. `zcsr_gl_l2d_geo_begin_2d` binds only the 2D programs; `zcsr_gl_l2d_geo_begin_2_5d` binds only the 2.5D programs, and consumes the View uniforms (`u_cam / u_ppu / u_k / u_view`) by camera. Public entries: `zcsr_gl_l2d_geo_begin_2d(renderer, const zcsr_camera_2d*)`, `zcsr_gl_l2d_geo_begin_2_5d(renderer, const zcsr_camera_2_5d*)`. The carrier does not select an environment, does not call a factory, and does not rebuild formulas from old parameters; the CPU forward calls the generated inline header from `camera_2d` / `camera_2_5d`, and inverse mapping lives only in the CPU camera module. Generation source / product attribution is detailed in `docs/PROJECTION_SOURCE_CONTRACT.md`.
- `zcsr_scene` embeds `zcsr_camera_3d_ortho`; `scene_render` calls `zcsr_camera_3d_ortho_project`. `scene_submit` exits the bridge through `zcsr_scene_submit_camera_2_5d(const zcsr_camera_3d_ortho*, zcsr_camera_2_5d*)` and the `const zcsr_camera_2_5d*` submission interface; the LIT path first selects `ZCSR_LINEAR_ENV_2_5D + ZCSR_LINEAR_BACKEND_GL` through the Coordinator, then calls `zcsr_gl_l2d_geo_begin_2_5d`.
- **Zero-coupling exception (coordinator-layer public entry):** `zcsr_scene_submit_*` is registered as a coordinator-layer public entry and may resolve the closed environment through `zcsr_linear_space_select` on the submission side; the GL carrier itself still does not select an environment or call a factory. This is an explicit exception to the "modules do not self-select env" rule; apart from it, camera/env modules must not call the selector themselves.

**3D neutral binding production chain.**

- `include/zcsr/linear_space/runtime_binding.h` + `modules/linear_space/linear_binding.c` define the neutral `zcsr_linear_space_3d_binding`: `env_id / env / view / projection / camera_position / viewport_w / viewport_h / shadow / palette / light_count / lights[]` (`ZCSR_LINEAR_BINDING_MAX_LIGHTS = 8`).
- Builders: `zcsr_linear_space_bind_3d_ortho(const zcsr_camera_3d_ortho*, near_z, far_z, out)`, `zcsr_linear_space_bind_3d_persp(const zcsr_camera_3d_persp*, out)`, `zcsr_linear_space_bind_light_ortho(const zcsr_camera_3d_ortho*, near_z, far_z, inout)`, `zcsr_linear_binding_light_default_parallel(out, direction, color, intensity)`. The binding layer resolves the env through the Coordinator and validates the tagged config against `env->config_valid`.
- Lighting strategy is enforced by binding validation: `ENV_3D_ORTHO` allows PARALLEL only; `ENV_3D_PERSPECTIVE` allows POINT / SPOT only.
- GL 3D carrier `modules/glrender/glrender_3d.c` / `glrender_3d_scene.c` consumes the binding's view/projection/shadow/palette/lights/camera_position directly; `g3d_view_proj = projection · view`; it does not build a second view/proj from eye/target/up, nor independently define a second S/P/L. `zcsr_linear_binding_3d_is_valid` validates the binding before begin (env is 3D, matrices/directions finite, bias ∈ [0,1], light count and light kinds legal); an illegal binding fails closed. `zcsr_gl_3d_draw_scene` / `zcsr_gl_3d_draw_scene_shadow` take `const zcsr_linear_space_3d_binding*`.
- GL 3D is the only implemented 3D carrier; Vulkan/D3D12/Metal are slots only.

**Parameter ownership.** Camera parameters and the current GL viewport are the numeric authority; projection formula implementation attribution is in `PROJECTION_SOURCE_CONTRACT.md`. 2D/2.5D formulas belong to `zcsr_camera_2d` / `zcsr_camera_2_5d`; 3D orthographic/perspective formulas belong to their respective camera modules.

### 8.4 Boundary Targets

The following targets are registered in `tests/CMakeLists.txt` and `tests/engine/CMakeLists.txt`; each target's scope follows the source boundary.

Fixed boundary targets:

- `zcsr_light2d_test_a`: links only `zcsr_light2d`, independent link boundary; does not link the env factory target.
- `zcsr_light2d_test_b`: `zcsr_light2d` + `zcsr_linear_space`, the two external coordinator-layer environment path combinations.
- `zcsr_glrender_3d_scale_test`: 3D submission boundary scale/matrix validation.
- `camera3d_test`: source file `tests/audit/test_camera3d.c`, links `zcsr_camera_3d_persp`, for the perspective camera.
- `zcsr_glrender_3d_shadow_test`: shadow bias and shadow-pass boundary.
- `gl_depth_stages`: GL depth-stage boundary (`tests/engine`, Engine aggregate link and initialization path).

Camera and linear-space targets:

- `zcsr_camera_2d_test`, `zcsr_camera_2_5d_test`, `zcsr_camera_3d_ortho_test`, `zcsr_camera_3d_persp_test`: forward / inverse / View-rect / failure conditions of the four strong-typed cameras.
- `zcsr_gl_l2d_geo_readback`: GL 2D/2.5D geo carrier boundary; bbox mapped against the CPU `world_to_px` result within ±2px (skip code 77 when there is no GL context).
- `generated_projection_sync`: projection product boundary: 2D has no shear term/`u_k`, 2.5D carries the shear term, and merging the `u_k` branch is not allowed.
- `zcsr_linear_space_test`: four-env identity/descriptor comparison, closed mutual exclusion, backend slot status, zcsr_light2d minimal-input mapping.
- `linear_space_boundary`: linear-space static boundary guard.
- `legacy_camera_absent`: boundary guard ensuring no shared generic camera header/module/entry is registered.
- `preprocessor_guard`: conditional preprocessor branch baseline guard.
- `light2d_scene_lighting`: host scene lighting parameters (ambient/sun/exposure/AO) validation.
- `zcsr_linear_space_production`: Coordinator -> zcsr_light2d geometry/lighting, and 3D binding -> GL 3D `draw_scene` production chain; skip code when there is no GL context.

Projection generation uses `tools/gen_camera_projection.py`, `projection/*.proj.json`, and in-tree `include/zcsr/generated/*`; details are documented in `docs/PROJECTION_SOURCE_CONTRACT.md`.

### 8.5 Unimplemented / Reserved Items

- Backend reserved: Vulkan, D3D12, and Metal have no adapter code in the tree, only diagram/contract slots; a math reference is not a backend implementation.
- Tier 0 material/feature boundary: the forward path currently uses scalar metallic/roughness direct light + constant grade; emissive, IBL/environment map, metallic map, roughness map, AO map, tangent-space normal map, tonemap shoulder, Normal Bias, Slope-scale Bias, and Reverse-Z Shadow are `TARGET_UNIMPLEMENTED`; the full Tier 0 feature spec and math are in `CAMERA_MATH_MODEL.md` §12.2 and §9.
- Distance / Atmospheric Grade is `OUT_OF_CURRENT_CONTRACT`: it is not part of the current contract, and no new parameters / public C API / uniform / feature promise are added for it.
- Normal-transform limitation: the GL 3D VS is `v_normal = mat3(u_model) * a_normal`, with no `u_normal_matrix`, no inverse-transpose, and no negative-scale det branch (`CONFIRMED_NORMAL_TRANSFORM_LIMITATION`); the current 3D GL submit supports only `M_3x3 = sR` (`s > 0`), and submission-boundary validation rejects non-sR matrices.
- The CPU oracle's strict `<` / no clamp is a separate CPU-path fact, distinct from the GL path.

## 9. Extension Contract

Adding a projection identity / camera type is a bundle change, not a change to an existing type's formula:

- Add one `zcsr_space_id` and one `zcsr_linear_env_id`, with the enum name and stable name string;
- Add the complete computation documentation for that camera type (parameters, coordinate convention, own View, forward projection, inverse mapping, failure conditions) and test invariants;
- Add the corresponding pure-C env module (projection + S + P + L + FX), fail-closed in config validation;
- Declare its carrier and pipeline needs in the render pass / carrier, leaving the existing four camera types and four envs unchanged;
- Reject unsupported combinations at the boundary; do not silently reinterpret a point under another projection identity.

A camera type not yet attached to a render pass is an extension point, not a ban; the ownership map stays valid, and a new type hangs on the same layer boundary, with no new shared camera base class or runtime projection branch.

## 10. Atlas and Technical Conclusion Attribution

Technical diagrams live in `docs/assets/camera/` (light) and `docs/assets/camera/dark/` (dark), selected in `CAMERA_MATH_MODEL.md` by `prefers-color-scheme`; the index, color key, and in-text reference locations are in `CAMERA_MATH_MODEL.md` §14; each figure's coordinate conventions, value-domain premises, and formulas follow the corresponding section. Formula definitions use `CAMERA_MATH_MODEL.md` as the sole math baseline.

### 10.1 Rejected Merge Proposals

- Merging 2.5D and 3D orthographic into one formula source distinguished only by a `normalized_ppu` boolean is prohibited: it hides different invariants in state and violates the four-identity independent contract.
- There is no one-line fix for the single scalar `p` to achieve exact cross-direction coincidence: Scheme B uses `p = s·sin(pitch)`, `k = cot(pitch)`, aligning depth and height and compressing the horizontal by `sin(pitch)`; Scheme A (`p = s`, `k = cos(pitch)`) matches horizontal and height, ground depth off by `1/sinθ`, and is an alternate legal product choice; switching must change both `p` and `k`. Both are product metric choices under isotropic single PPU and do not constitute a full four-direction projection equivalence. Cross-direction consistency needs a longitudinal PPU (anisotropic extension, `TARGET_UNIMPLEMENTED`); otherwise compression must be accepted. See §4.2 and `CAMERA_MATH_MODEL.md` §6.4.
