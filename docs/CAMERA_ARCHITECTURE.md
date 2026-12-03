# Camera and Projection Architecture

## 1. Scope

This document owns the camera/projection map and the four projection formula
families. It defines which module owns each family, which GPU carrier consumes
it, and which conversions are legal at the boundary.

The architecture has **four projection formula families** and **three camera
modules**. A "camera entity" count is not the same thing as a formula count:

| Formula family | Camera module | Projection class | GPU carrier |
|---|---|---|---|
| 2D orthographic | `zcsr_camera` (`height_shear == 0`) | similarity / affine | Path A CPU-projected quads |
| 2.5D virtual orthographic | `zcsr_camera` (`height_shear != 0`) | affine height-shear | Light2D geo VS; Path A CPU-projected quads |
| 3D orthographic | `zcsr_scene_camera` | rank-2 parallel projection | Path A projected quads; Path B bridge quads |
| 3D perspective | `zcsr_camera3d` | central projection | Path A projected point/billboard quads |

`2D` and `2.5D` are two explicit formula cases of the same CPU module. They are
not two camera entities and they are not one formula with an implicit branch.
`3D orthographic` and `3D perspective` are two independent camera modules, not
one camera with a runtime projection flag.

## 2. Ownership Map

```
                       world point (x, y, z)
                                |
          +---------------------+---------------------+
          |                     |                     |
    zcsr_camera          zcsr_scene_camera      zcsr_camera3d
    (2D / 2.5D)          (3D orthographic)      (3D perspective)
          |                     |                     |
   +------+------+              |              CPU point / billboard
   |             |              |                     |
 2D: k=0      2.5D: k!=0   Path A projected      Path A projected
 CPU quad     geo VS +      quad; Path B         quad; no depth
              CPU quad      bridge quad          raster
```

Rules:

- `zcsr_camera` owns the 2D and 2.5D formulas. It never performs a perspective
  divide.
- `zcsr_scene_camera` owns the 3D orthographic formula. It has yaw, pitch,
  roll, distance and `ortho_size`; its projection is parallel (no divide).
- `zcsr_camera3d` owns the 3D perspective formula. It has an eye, yaw, pitch,
  vertical FOV, near and far; its projection divides by view depth.
- `glrender` consumes screen-space records. It does not select a camera and
  does not re-derive a projection formula.
- A 2.5D scene is not a 3D orthographic scene with a smaller pitch. It is a
  reduced projection with a normalized ground metric; see §3.2.

## 3. Formula Families

Notation: `W`, `H` are viewport pixels; `p` is pixels-per-world-unit; `c = (cx,
cy)` is the screen-space world origin; screen coordinates are pixel centers with
`+y` down.

### 3.1 2D orthographic (`zcsr_camera`, `k = 0`)

Forward:

\[
u = x - c_x,\qquad v = y - c_y
\]

\[
s_x = \frac{W}{2} + p\,u,\qquad s_y = \frac{H}{2} + p\,v
\]

Inverse on the ground plane:

\[
x = c_x + \frac{s_x - W/2}{p},\qquad y = c_y + \frac{s_y - H/2}{p}
\]

This is a similarity: uniform scale, no rotation, no depth term. It is the
`k = 0` case of §3.2, and it is also a complete formula in its own right.

### 3.2 2.5D virtual orthographic (`zcsr_camera`, `k != 0`)

Forward:

\[
u = x - c_x,\qquad v = y - c_y - k\,z
\]

\[
s_x = \frac{W}{2} + p\,u,\qquad s_y = \frac{H}{2} + p\,v
\]

\[
k = \cot\theta,\qquad \theta \in [20^\circ, 90^\circ]
\]

`theta` is the virtual camera's downward pitch; `z` is the object's height
above the ground plane. At `theta = 90^\circ`, `k = 0` and the formula reduces
to §3.1. At `theta = 63.4^\circ`, `k = 0.5`.

Inverse for a known `z`:

\[
x = c_x + \frac{s_x - W/2}{p},\qquad
y = c_y + \frac{s_y - H/2}{p} + k\,z
\]

Properties and boundary:

- The map is affine and linear in `(x, y, z)`. It has no projective divide.
- The ground plane `z = 0` keeps an isotropic `p`; this is deliberate. The
  ground does not get compressed by `sin(theta)`.
- A full 3D orthographic camera at pitch `theta` would produce a ground-vertical
  term proportional to `sin(theta)` and a height term proportional to
  `cos(theta)`. If `p3` is pixels per 3D unit before normalization:

  \[
  s_y = \frac{H}{2} + p_3\left[(y-c_y)\sin\theta - z\cos\theta\right]
  \]

  Setting `p_3 = p / sin(theta)` gives exactly the 2.5D formula:

  \[
  s_y = \frac{H}{2} + p\left[(y-c_y) - z\cot\theta\right]
  \]

  So the 2.5D formula is the pitched orthographic projection **normalized to
  the ground-plane pixels-per-unit**. It is not a different projection algebra;
  it is the same parallel projection with a different PPU convention. The
  ground keeps an isotropic `p`; this is deliberate.
- The formula is not perspective. Parallel world lines stay parallel; there is
  no vanishing point and no depth-dependent scale.
- `theta` and object `z` are the only "fake camera angle/height" controls in
  this family. Camera eye height along the view axis does not change an
  orthographic image; world `z` is what changes the screen rise. Ground
  centering is `c_y`, which may be derived from a 3D target (see §4).

### 3.3 3D orthographic (`zcsr_scene_camera`)

Let `yaw = psi`, `pitch = theta`, `roll = phi`, all in radians.

Forward basis before roll:

\[
\mathbf{r} = (\cos\psi,\,0,\,-\sin\psi)
\]

\[
\mathbf{f} = (-\sin\psi\cos\theta,\,-\sin\theta,\,-\cos\psi\cos\theta)
\]

\[
\mathbf{u} = \mathbf{r} \times \mathbf{f}
\]

Roll rotates `r` and `u` around `f`:

\[
\mathbf{r}' = \mathbf{r}\cos\phi + \mathbf{u}\sin\phi
\]

\[
\mathbf{u}' = -\mathbf{r}\sin\phi + \mathbf{u}\cos\phi
\]

Eye position:

\[
\mathbf{e} = \mathbf{t} - d\,\mathbf{f}
\]

For a world point `P`, define `Delta = P - t`:

\[
c_x = \Delta \cdot \mathbf{r}',\qquad
c_y = \Delta \cdot \mathbf{u}',\qquad
c_z = \Delta \cdot \mathbf{f}
\]

\[
depth = d + c_z
\]

\[
s = \frac{H}{2\,\text{ortho\_size}}
\]

\[
s_x = \frac{W}{2} + c_x s,\qquad
s_y = \frac{H}{2} - c_y s
\]

`depth` is a view-order coordinate, not a perspective denominator. The
projection remains parallel; a point with `depth <= 0` is rejected by the
current contract because it is behind the eye plane.

Screen-to-plane inverse: build a view ray from the eye using `r'` and `u'`, then
intersect the requested horizontal plane `y = plane_y`; reject when
`|f_y|` is near zero.

### 3.4 3D perspective (`zcsr_camera3d`)

World-to-view applies yaw around `Y`, then pitch around `X`:

\[
x_1 = \Delta_x\cos\psi - \Delta_z\sin\psi
\]

\[
z_1 = \Delta_x\sin\psi + \Delta_z\cos\psi
\]

\[
v_x = x_1,\qquad
v_y = \Delta_y\cos\theta - z_1\sin\theta,\qquad
v_z = \Delta_y\sin\theta + z_1\cos\theta
\]

The camera looks down `-Z`, so:

\[
depth = -v_z
\]

\[
f = \frac{1}{\tan(\mathrm{fov\_y}/2)}
\]

\[
s_x = \frac{W}{2} + \frac{v_x f}{depth}\frac{W}{2},\qquad
s_y = \frac{H}{2} + \frac{v_y f}{depth}\frac{H}{2}
\]

A point is rejected when `depth <= near_z` or `depth > far_z`. A billboard of
world size `w` has pixel size:

\[
\mathrm{px} = w\,\frac{H}{2}\,\frac{f}{depth}
\]

This family is the only one in the engine with a perspective divide and a
depth-dependent pixel scale.

## 4. 2.5D Bridge

A 3D orthographic scene may drive the 2.5D Light2D path only through the
restricted bridge:

- Axis map: `zcsr_scene (x, z, y)` → `Light2D (x, y, z)`, where scene `y` is
  height.
- Allowed slice: `yaw = 0`, `roll = 0`, `pitch in (0, 90]`.
- Conversion:

\[
p = \frac{H}{2\,\text{ortho\_size}}
\]

\[
k = \cot(\mathrm{pitch})
\]

\[
c_x = t_x,\qquad c_y = t_z - \cot(\mathrm{pitch})\,t_y
\]

- Non-zero yaw or roll is rejected; it must not be silently projected through
  the 2.5D formula.
- The canonical entity quad is produced once by `zcsr_scene_entity_quad`; Path
  A, Path B and occluders must not each expand their own rectangle.

This bridge is a projection adapter, not a fourth camera module. The 3D
orthographic camera remains `zcsr_scene_camera`; the 2.5D formula remains
`zcsr_camera`.

## 5. Capacity Is Not Projection

Light2D capacity is caller-owned and orthogonal to the projection formula:

- `zcsr_light2d_limits` carries `max_lights`, `max_occluders` and
  `max_occluder_verts`. All three size the caller buffer; none is derived from a
  quality tier.
- `zcsr_light2d_limits_default(preset)` is an example only:
  LOW=16 / MEDIUM=32 / HIGH=64 / ULTRA=64 light records, 64 occluders × 16
  vertices. A game/backend may pass any valid limits to
  `zcsr_light2d_create_ex`.
- Quality selects the forward/deferred algorithm and default light/shadow
  buffer resolution; it does not cap how many lights or occluders a caller may
  store.
- Every registered occluder participates in the mask path and in the ray path.
  Ray boxes live in a renderer-owned RGBA32F texture whose width is
  `max_occluders * 2`; upload fails loudly when the capacity exceeds
  `GL_MAX_TEXTURE_SIZE`, and the shader loops to `u_BoxCount`. No engine-chosen
  cap and no hidden truncation.

## 6. Relationship to Joy

Joy's camera model is an entity model:

- a camera entity has `Transform::Translation`, `Camera::Projection`, and
  exactly one of `Camera::OrthoProjection` (`scale`, visible height `10/scale`)
  or `Camera::PerspectiveProjection` (`angle`, vertical FOV);
- the same entity can switch projection by adding/removing the projection
  component;
- the renderer builds view and projection matrices and performs frustum
  culling;
- there is no separate 2.5D height-shear camera.

ZCSR's camera model is a formula model:

- four projection formula families are explicit;
- 2D and 2.5D share `zcsr_camera`, but are separate formula cases;
- 3D orthographic and perspective are separate modules, not one enum flag;
- projection is CPU screen-space math for 2D, Light2D geometry and Path A
  quads. The camera modules still do not own a CPU depth rasterizer; the GL
  baseline owns that GPU pass in `include/zcsr/gl_render3d.h`. The CPU camera
  stays the formula/descriptor source, and the GL path consumes its matrices.
  The 3D GPU environments remain a baseline, not a claim of a complete AAA
  renderer.

The difference is deliberate. Joy optimizes for a general 3D scene camera;
ZCSR keeps the 2D ground metric and Light2D height-shear explicit so that 2D
sorting, pixels-per-unit and the deferred 2D pipeline stay stable. A 2.5D
scene must not be replaced by Joy's 3D orthographic camera without accepting
ground compression and a different pixels-per-unit contract.

### Maintenance comparison: unified camera or split formulas

Joy uses one camera object with `OrthoProjection` and `PerspectiveProjection`
variants and one render-command/RHI model. That is a unified *management*
surface, not a single projection formula: the orthographic and perspective
math still exist behind the same object. For a 2D-first engine this keeps the
API small and lets 2D/UI and simple 3D share one camera and one command stream.

The maintenance cost does not disappear; it moves. A unified camera plus
several GAPI backends plus a shader cross-compiler is a larger shared surface:
a change in projection state, command recording, or shader contract can touch
every backend at once. Joy's real backend maintenance is driver/backend and
shader-matrix work, not the camera enum itself.

ZCSR chooses the split at the formula/contract layer: `3D ortho` and
`3D perspective` are separate camera/environment modules, while mesh upload,
RHI, assets, and Render Graph are shared. Updating one projection formula,
shadow projection, or light model does not change the other. That lowers the
update blast radius and makes the failure local, which is the cost the engine
actually wants to reduce. It is not a split into two renderers: splitting
mesh/RHI/assets as well would duplicate the expensive shared layer and raise
maintenance.

The rule is therefore:

- split formulas and environments, because their invariants conflict;
- share mesh/RHI/assets/Render Graph, because their contracts are common;
- select one product profile, never a per-map or per-mode camera/backend.

## 7. Extension Contract

Adding a projection family is a bundle change, not a mutation of an existing
formula:

- add a projection-space identifier and its formula document;
- add a CPU projection function and, if needed, a GPU carrier;
- declare the carrier in the render pass and keep the existing four formulas
  unchanged;
- reject unsupported combinations at the boundary; do not silently reinterpret
  a point through another family.

A formula that is not yet wired to a render pass is an extension point, not a
 prohibition. The ownership map above stays valid; new families attach at the
same boundary instead of overloading `zcsr_camera` or `zcsr_camera3d`.
