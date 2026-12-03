# PROJECTION_SOURCE_CONTRACT.md — Single-source contract for the 2.5D height-shear projection

This document owns the **projection formula source** for the default 2D/2.5D
Light2D path: the world→screen height-shear map and its inverse. It answers
"where does the projection formula live, who may write a copy, and how do the
CPU and GPU copies stay in agreement". Camera *parameters*, projection-space
classification, pixel/determinism policy, and color math live in other docs
listed in §8.

Status tags used in every subsection header:

- **CURRENT**: verified against the current working tree.
- **TARGET(CONTRACT)**: committed target shape; describes what the contract
  requires, not what exists today.
- **UNIMPLEMENTED**: listed here only to record that the piece does not exist
  in this tree. It must not be cited as shipped.

> 中文注记：本契约把"参数从哪来"与"公式由谁实现"拆开；现状是多处手写
> 同式重复，目标是由 `.proj` 单一受限语法生成 C 与 GLSL。

---

## 1. Formula under contract 【CURRENT】

### 1.1 Forward map (world → screen pixels) 【CURRENT】

Screen space is y-down, origin at the viewport center:

```
s_x = W/2 + (x − c_x) · p
s_y = H/2 + ((y − c_y) − k · z) · p
```

- `(x, y, z)` — world point; ground plane `z = 0`; X east, Y south, Z up.
- `(c_x, c_y)` — world coordinates at the viewport center (camera center).
- `p` — PPU, pixels per world unit (`px_per_unit`).
- `k` — height-shear ratio (`height_shear`); `k = 0` selects the 2D
  orthographic similarity case. `k != 0` selects the 2.5D affine case.
- `k = cot(theta)` for the virtual 2.5D pitch `theta`, `theta in [20, 90]`. This
  is a normalized-ground-metric height-shear, not a full 3D orthographic
  camera: the ground keeps an isotropic PPU and is not compressed by
  `sin(theta)`. The full family map is `docs/CAMERA_ARCHITECTURE.md`.
- `W, H` — viewport size in pixels, taken from the live `GL_VIEWPORT` at
  submission time.

### 1.2 Inverse map 【CURRENT】

Ground plane (`z = 0`, mouse semantics):

```
x = c_x + (s_x − W/2) / p
y = c_y + (s_y − H/2) / p
```

Known-height inverse (caller supplies `z`):

```
y = c_y + (s_y − H/2) / p + k · z
```

Screen coordinates alone cannot recover `x/y/z` simultaneously; the inverse
must fix a height first. A point on an unknown height is not recoverable from
pixels alone.

### 1.3 Current implementations under audit 【CURRENT】

The same two maps are currently hand-written in three places. They are kept in
agreement by the CPU ctest `light2d_math` (`tests/CMakeLists.txt:30-33`;
`tests/test_light2d_math.c`):

| # | Binding | Location | Form |
|---|---|---|---|
| 1 | CPU camera entries | `modules/camera/camera.c` `zcsr_camera_world_to_px` (`:50-62`), `zcsr_camera_px_to_world` (`:64-75`) | forward + ground inverse |
| 2 | Light2D geometry vertex shader | `modules/glrender/glrender_l2d_geo.c` `geo_vs` (`:41-57`, formula `:52-53`) and `geo_tex_vs` (`:84-100`, formula `:97-98`); k/ppu/center/viewport arrive as uniforms `u_cam/u_ppu/u_k/u_view` | forward only |
| 3 | Test/host mirror | `integration/testmain.c` `project()` (`:239-245`) | forward only, LOW debug path |

The CPU inverse with a known `z` is covered by the elevated round-trip case in
`tests/test_light2d_math.c`; the shader performs no inverse.

**This three-way duplication is CURRENT technical debt**, not a desired
architecture. Agreement today is guarded by test assertions, not by a shared
artifact. The target single-source shape is §4.

---

## 2. Authority split: parameters vs formula 【CURRENT + TARGET(CONTRACT)】

### 2.1 Parameter authority 【CURRENT】

The **parameter values** are owned by the runtime objects that hold them:

- `k` = `zcsr_camera.height_shear`; `p` = `zcsr_camera.px_per_unit`;
  `(c_x, c_y)` = `zcsr_camera.center_x/center_y`
  (`include/zcsr/camera.h:18-23`).
- `W, H` = the `GL_VIEWPORT` active at the call time; the camera view fields
  are advisory only.
- No module may hard-code a second shear constant, a second PPU baseline, or a
  second viewport size.

"唯一权威" (single authority) in the existing Light2D documents applies to
**these parameters** only. It does not mean the formula has one implementation.

### 2.2 Formula authority 【TARGET(CONTRACT)】

The **formula itself** — the arithmetic structure of forward and inverse —
must have one source description, from which every CPU and GPU binding is
derived. Today this formula authority is *not* single-sourced: §1.3 lists three
hand-written copies. The split required by this contract:

- Parameter authority: `zcsr_camera` + call-time `GL_VIEWPORT` (unchanged role).
- Formula authority: the generated artifact described in §4; the three current
  copies are transitional hand-written realizations of that same formula.

A shader or C file that re-derives the shear term, the centering, or the PPU
scaling by hand, outside the generated artifact, is a second formula copy and
is disallowed under the target.

---

## 3. Status of the single-source machinery 【UNIMPLEMENTED】

The following pieces do **not** exist in this tree. They are listed so no
document can cite them as shipped:

- `.proj` restricted-projection source file(s): **UNIMPLEMENTED** — none
  present; no file with a projection source grammar exists under `docs/`,
  `modules/`, or `include/`.
- `.proj` parser: **UNIMPLEMENTED** — no parser, scanner, or grammar checker.
- Code generator (`.proj` → C + GLSL): **UNIMPLEMENTED**.
- Generated C / GLSL artifacts: **UNIMPLEMENTED** — `camera.c` and the geo VS
  strings are currently hand-written, not generated.
- Per-artifact CMake build gate: **UNIMPLEMENTED** — no projection codegen
  gate exists in `CMakeLists.txt`; the only guard today is the CPU ctest
  `light2d_math`.

`zcsr_space_bundle` now exists as a C type in `include/zcsr/space.h`; this
contract still does not extend it. No bundle carries projection formula text —
that text is what this contract is trying to single-source.

---

## 4. Target shape 【TARGET(CONTRACT)】

### 4.1 Single source and codegen 【TARGET(CONTRACT)】

A `.proj` file in the restricted grammar of §5 is the unique formula source
for this projection family. A code generator derives, from that one file:

1. The CPU C implementation of the forward and inverse maps.
2. The GLSL mapping consumed by the Light2D geometry vertex shader (both the
   flat and textured programs share it) and by any other 2D shader binding of
   this projection.

No hand-written second copy of the arithmetic may coexist with the generated
binding for the same projection space.

### 4.2 Stable C entry points, replaced implementation 【TARGET(CONTRACT)】

The existing symbol names remain the stable public entry points; only their
implementation is replaced by the generated product:

- `zcsr_camera_world_to_px`
- `zcsr_camera_px_to_world`

Callers, headers, and the camera struct keep working against these names. The
generated C artifact emits functions bound to these entry names; renaming or
splitting the public API is out of scope for this contract.

### 4.3 Test-side mirror 【TARGET(CONTRACT)】

The testmain `project()` mirror (`integration/testmain.c:239-245`) is demoted
to a **test-side mirror**. It must not be a third hand-derived formula: its
comparison is driven by a generated table of reference cases (inputs +
expected forward/inverse outputs emitted alongside the C and GLSL artifacts),
and assertions compare each binding against that table. The CPU ctest
`light2d_math` keeps guarding round-trip, k-shift law, and view-rect invariants;
under the target it compares against generated reference values rather than a
second hand-written formula.

### 4.4 One build gate per generated artifact 【TARGET(CONTRACT)】

Each generated artifact (CPU C binding, GLSL carrier, generated reference
table) corresponds to one CMake build gate. Gates are per-artifact, not one
global switch; a disabled artifact is absent from the build rather than
compiled from a fallback hand-written copy.

---

## 5. `.proj` restricted grammar 【TARGET(CONTRACT)】

The grammar is deliberately closed: the parser must decide accept/reject from
syntax alone, with no semantic inference (no type inference, no cross-file name
resolution, no constant evaluation at parse time).

### 5.1 Allowed constructs 【TARGET(CONTRACT)】

- Numeric literals and declared scalar constants (e.g. the `0.5` viewport
  centering factor, declared as a constant rather than an inline expression).
- Scalar arithmetic: addition, subtraction, multiplication, division by a
  declared non-zero divisor, and parentheses.
- Uniform/input binding declarations: named bindings to camera fields
  (`center_x`, `center_y`, `px_per_unit`, `height_shear`) and to the viewport
  size (`W`, `H`).
- The height-shear term: one `k · z` lift in the screen-y expression, matching
  §1.1.
- Size mapping: world length → pixel length (`world_size · p`), as a declared
  companion map.
- Forward/inverse declaration pairs: a forward map and its paired inverse,
  each assigning to declared outputs (`s_x`, `s_y`, `x`, `y`).
- Whitespace and comments only; no preprocessing.

### 5.2 Forbidden constructs 【TARGET(CONTRACT)】

The parser rejects, at syntax level:

- Arbitrary expression evaluation / constant folding beyond the fixed codegen
  templates; no expression may require the parser to compute a value.
- Loops (`for`, `while`, `repeat`) and any iteration construct.
- Branches / conditionals (`if`, `switch`, ternary), including min/max/clamp
  helpers that read as control flow.
- Function definitions or calls; no user-defined operators.
- Texture sampling, image access, or any GPU-side lookup.
- String literals, macro expansion, text/string concatenation, shader snippet
  assembly by name pasting.
- Mixing projection spaces in one source file: one `.proj` describes one
  projection algebra; the 3D orthographic and perspective classes
  (`docs/SPACE_CONTRACT.md`) have separate sources if they are ever generated.
- Arrays, vectors, matrices, recursion, and any second projection term
  (rotation, perspective divide, matrix multiply).

### 5.3 Decidability boundary 【TARGET(CONTRACT)】

Every accepted production maps to a fixed codegen template: bind a declared
input, apply one scalar multiply-add, assign to a declared output. If a
construct cannot be mapped to such a template without inferring types,
resolving names across files, or evaluating an expression, it is rejected. The
grammar must stay small enough that a hand-written recursive-descent parser
can verify membership without a symbol table beyond the declared bindings of
the current file.

---

## 6. Error criteria for CPU ↔ GPU agreement 【TARGET(CONTRACT)】

### 6.1 CPU reference precision 【TARGET(CONTRACT)】

The reference computation for agreement checks runs in **double precision**.
The CPU float32 implementation and the GPU float32 carrier are both compared
against this double reference, not against each other's rounding.

- CPU comparison: absolute epsilon in world units for round-trip recovery; the
  existing float32 ctest tolerance (`fabsf(a − b) < 1e-4`,
  `tests/test_light2d_math.c:26-29`) is retained for the transitional hand-written
  state and may be tightened once the generated reference table lands.
- GPU comparison: one unified float32 epsilon for screen placement, expressed
  in pixel space; sub-pixel placement tolerance applies to projected vertex
  positions only. A relative term covers large-magnitude coordinates where an
  absolute epsilon alone is too tight.

### 6.2 Scope of pixel-level tolerance 【TARGET(CONTRACT)】

Pixel-level tolerance applies only to **projected screen placement** (where a
world corner lands on screen, forward and inverse round-trip). It does not
cover shading, albedo, emissive, shadow masks, or blend output.

### 6.3 This contract does not define frame-hash determinism 【CURRENT】

Agreement under §6.1-6.2 is **not** a frame-hash requirement. Bit-exact frame
comparison, per-pixel color equality, screenshot probes, and any "frame hash
must match exactly" acceptance statement belong to the pixel/determinism
contract, `docs/DETERMINISM.md` (produced separately). This document defines
no color-domain tolerance and must not be cited as requiring pixel-identical
frames.

---

## 7. Build gating and failure behavior 【TARGET(CONTRACT)】

### 7.1 No silent fallback to a second hand-written formula 【TARGET(CONTRACT)】

When a generated artifact's build gate is off, the build must **not** silently
fall back to a second hand-written copy of the projection formula. A missing
generated carrier is a build-time failure for any consumer that requires it.

### 7.2 Selected policy: fail closed for required carriers 【TARGET(CONTRACT)】

Chosen behavior:

- **Gate ON**: the generated artifact is compiled and linked; the generated
  C entry points (§4.2) and the generated GLSL carrier are the only formula
  bindings in that build.
- **Gate OFF but a host requires that carrier**: configure/build fails closed
  with an explicit diagnostic. There is no embedded hand-written fallback
  shader or CPU copy to substitute.
- **Transition state (today)**: before codegen exists, the current hand-written
  sole implementation per binding remains in place, guarded by ctest
  `light2d_math`. Retaining the current hand-written copy is allowed only as
  this transitional state; it must never harden into a permanent second source
  beside a generated one.

Rationale: the drift this contract removes comes from maintaining two
hand-written derivations of the same arithmetic. A silent fallback reintroduces
exactly that drift at runtime, where it surfaces as wrong pixels rather than a
build error. Failing closed surfaces the missing artifact at configure/build
time; keeping the transitional sole copy is acceptable only while no generated
artifact exists to supersede it.

### 7.3 Relation to space bundle gating 【TARGET(CONTRACT)】

Space-level carrier gating (`ZCSR_SPACE_ENABLE_<id>`, fail-closed when pipeline
needs are unmet) is described in `docs/SPACE_CONTRACT.md` §2. The per-artifact
gate here is the formula/codegen level; the two gates compose but are not the
same switch.

---

## 8. Cross-references and out-of-scope 【CURRENT】

- Camera parameters and struct: `include/zcsr/camera.h`, `modules/camera/camera.c`.
- Light2D math conventions and evidence grading: `docs/LIGHT2D_MATH_MODEL.md`.
- Pipeline file responsibilities and risk register: `docs/LIGHT2D_PIPELINE_MAP.md`.
- 2D render path contract (frozen entries): `docs/RENDER2D_CONTRACT.md` §2, §10.
- Projection-space classification and bundle shape: `docs/SPACE_CONTRACT.md`.
- Pixel/determinism and frame-hash policy: `docs/DETERMINISM.md` (separate;
  cited by name only — tolerances there are not redefined here).

Out of scope for this contract: rotation, perspective, matrix stacks, 3D
orthographic and perspective projection math, sorting keys, shadow slab tests,
color space, and texture sampling.
