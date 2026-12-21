# ZCSR

ZCSR 是跨平台的 C17 渲染与场景内核，以静态库和公共契约头交付，不创建窗口。它提供下列投影空间：2D 正交、2.5D height-shear、3D 正交和透视。2D/2.5D 有已接通的 GPU 路径；3D 正交/透视另有一条 GL/GLES Tier 0 depth-correct 线性管线（`zcsr/gl_render3d.h`），其固定容量 scene instance 层在 `zcsr/gl_render3d_scene.h`；`zcsr_scene` 仍以 projected-quad 为主。glTF import、asset cache、skinned mesh、完整 PBR/IBL、后处理和 asset streaming 不在当前 API 内。游戏逻辑、可见性策略、批分组不在内核内，由调用方决定。完整状态见 `docs/SPACE_CONTRACT.md`。

## Layers

| layer | owns | does not own |
|---|---|---|
| `zcsr` engine | record validation、upload、GL state、draw、present | game object、crowd simulation、visibility policy、grouping、window |
| `crowd` | entity store、visibility、record count、call grouping | GL state、upload、draw |
| `runtime host` | 单一 OS window、surface、input pump、main loop | engine internals |
| `editor workspace` | authoring UI，由 runtime host 承载 | 第二个 window |

`zcsr` 与 `crowd` 属于不同 layer。engine 只接收 caller 传入的 record array 与 count，不读取 crowd 结构，不推断 batch size。

`zcsr_runtime` 是 runtime host；`zcsr_editor` 是 hosted editor workspace，不打开第二个 window。

## Terms

| term | meaning |
|---|---|
| `engine library` | 本仓库的 C17 static libraries 与 contract headers；不持有 window |
| `runtime host` | window、surface、main loop 的唯一 owner |
| `editor workspace` | 由 runtime host 承载的 authoring UI |
| `2.5D scene` | 默认 2.5D space 下的 2D projected quad；同一 `zcsr_scene` entity list 也可由 3D ortho camera 投影为 quad，但不是 3D model scene |
| `projection space` | 一类投影代数与其 CPU/GPU/不变量/管线需求的 bundle；不是单个 camera 参数。各投影空间与当前实现状态见 `docs/SPACE_CONTRACT.md` |
| `quad` | 一个带 UV 与 tint 的四角 screen polygon |
| `layer` | 显式 draw group，不是 painter depth |

## Projection spaces

四个强类型相机是数学契约，不是渲染器。当前状态：

| space | module | GPU carrier | renderer status |
|---|---|---|---|
| 2D orthographic | `zcsr_camera_2d` | 路径 A screen-space quad；`zcsr_sprite_draw` 以 `const zcsr_camera_2d*` 走 typed `world_to_px` / `world_to_px_size`；Light2D 几何入口 `zcsr_gl_l2d_geo_begin_2d` | shipped |
| 2.5D height-shear | `zcsr_camera_2_5d` | Light2D 几何入口 `zcsr_gl_l2d_geo_begin_2_5d`（VS 消费相机 View，2.5D 带 shear）；`zcsr_sprite_draw_at_height` 以 `const zcsr_camera_2_5d*` 提交带高度精灵 | shipped，2.5D path |
| 3D orthographic | `zcsr_camera_3d_ortho` | `zcsr_scene` 内嵌 `zcsr_camera_3d_ortho`；`scene_render` 用 `zcsr_camera_3d_ortho_project`；LIT 路径由 Coordinator 选 `ZCSR_LINEAR_ENV_2_5D` 后走 `geo_begin_2_5d`；独立 `gl_render3d` Tier 0 基线只消费中性 3D binding（view/proj/S/P/L），不自造 view/proj | camera math + `scene_render` projected-quad path + editor authoring；另有独立 `gl_render3d` Tier 0 depth-correct baseline |
| perspective | `zcsr_camera_3d_persp` | scene path 无 shader；CPU point/billboard 生成路径 A quad；独立 `gl_render3d` perspective MVP + shadow baseline 经中性 3D binding 消费 | CPU point/billboard only；另有独立 `gl_render3d` perspective MVP + shadow baseline，不是把 `zcsr_scene` 改成 3D scene |

表格描述的是 `zcsr_scene` 的 projected-quad 路径；它不是 3D model scene 的替代品。独立 3D 线性管线的契约是 `include/zcsr/gl_render3d.h`：depth frame、ortho/perspective MVP、方向光 shadow map、immutable mesh slots、线性 RGB 的 directional/point/spot 光列表、线性 exposure 和 palette grade；mesh 可选 metallic-roughness 直接光 PBR-lite，instance 可选 opacity/透明排序和最多 3 级距离 LOD。固定容量场景实例、逐实例线性 tint、主 pass/shadow pass 的 AABB 剔除在 `include/zcsr/gl_render3d_scene.h`。sRGB/DISPLAY 3D 纹理由采样器解码，LINEAR 3D 纹理直通；3D 最终只经统一帧编码一次。

2D 与 2.5D 各有独立相机模块与独立 CPU 公式，不共用基类或参数块分支；同一模块不等于同一条 render path。

空间的 bundle 契约（字段、代数不变量和 fail-closed 规则）以 `docs/SPACE_CONTRACT.md` 为准；类型与谓词定义在 `include/zcsr/space.h`、`modules/space/space.c`。`docs/RENDER2D_CONTRACT.md` 只冻结默认 2.5D 渲染空间，不否定其它 space bundle。

## Modules

Ownership (process):

```text
runtime host  owns one OS window / surface / input pump / main loop
  ├── editor workspace   hosted module
  └── game module        hosted module
```

Build link (not ownership):

```text
editor workspace / game module / runtime host
  └── link selected engine targets
        engine: include/zcsr contract headers + static libraries
```

托管表示生命周期由 host 调用；链接表示编译期依赖，不共享生命周期。`modules/` 下的 target 独立编译；module 集合以顶层 `CMakeLists.txt` 的 `zcsr_module()` 为准。module 之间不 include 对方 source，组合发生在 product 层。

| group | modules |
|---|---|
| base | `core` `thread` `signal` `hsm` `platform` |
| render | `glrender` `sprite` `culling` `instance_sort` `atlas` `font` `image` `color_pipeline` |
| light / camera | `light2d` `light2d_scene_lighting` `camera_2d` `camera_2_5d` `camera_3d_ortho` `camera_3d_persp` |
| linear space / env | `linear_env_common` `linear_env_2d_common` `linear_env_2d` `linear_env_2_5d` `linear_env_3d_ortho` `linear_env_3d_perspective` `linear_space` `space` |
| scene | `scene` `scene_io` `scene_render` `scene_submit` |
| media | `audio` `audiomix` `music` `video` |
| input / resource | `input` `inputext` `assets` `resource` `file_service` |
| game / UI | `collision` `save` `ui` `viewport` `mesh_presets` |

`resource` 的引用计数表是 CPU 侧句柄与元数据缓存，不是 GPU 纹理池；GL 纹理池是
`glrender` 的 256 槽上限（见 `docs/RENDER2D_CONTRACT.md` §1），两者不混称。Tier 0
不提供 glTF/资产导入、骨骼蒙皮或 GPU 资产缓存；`assets` 只做相对路径导入，上述项是
预留槽位，不是当前已发货层。

## Build axes

三个 compile-time axis 独立取值，不组成 profile bundle，不在 draw path 上引入 runtime bool、threshold 或 enum dispatch。

| axis | CMake option | values | default | compiled effect |
|---|---|---|---|---|
| layout | `ZCSR_INSTANCE_LAYOUT` | `full` / `pos_uv` / `compact` | `full` | record type、stride、可用 draw entry |
| color | `ZCSR_COLOR_TIER` | `linear` / `direct` | `linear` | present 是否执行 LUT encode |
| sort | `ZCSR_SORT_TIER` | `key` / `none` / `full` | `key` | CPU index sort stage 是否编入 |

### Layout

| value | record | entries |
|---|---|---|
| `full` | `zcsr_gl_instance`，168 B | `zcsr_gl_draw_instances`、`zcsr_gl_draw_instances_visible`、`zcsr_gl_draw_instances_plain` |
| `pos_uv` | `zcsr_instance_pos_uv`，32 B | 通用链 `zcsr_gl_draw_instances`（与 `full` 共享） |
| `compact` | `zcsr_instance_compact`，36 B | `zcsr_gl_draw_instances_compact` |

`pos_uv` 走通用链入口，不产生独立 compact 入口；其 record 只保留 center、size、UV。

Entry 是否存在由 layout 决定。调用 active layout 未编入的 symbol 产生 link error，不产生 runtime return-0 stub。

Contract：全平台共享同一组 `include`、func name 与 signature；layout/color/sort 只切换编译内容，不改变同名 func 的参数语义。

### Color

| value | frame | present |
|---|---|---|
| `linear` | `RGBA16F` linear frame | `zcsr_gl_present` 执行一次 LUT encode，写入 display-encoded RGBA8 |
| `direct` | default framebuffer | 无 encode；recolor / ramp / glow / chroma / emiss / rim fragment 不编入 |

`linear` 与 `direct` 只决定 present 轴，不改变 record layout、draw entry 或 sort stage。设备不支持 `RGBA16F` color attachment 时，`linear` renderer 创建失败，不降级到 `direct`。

`direct` tier 下，`zcsr_gl_instance` 中 active 的 recolor / ramp / glow / chroma / emiss / rim stage 由 cull/select 拒绝，不静默绘制未变换颜色。

### Sort

`ZCSR_SORT_TIER=key` 编入 4 B key stable radix/counting sort；`none` 编入 identity order，sort stage 整段消失；`full` 编入 caller comparator 的 painter-order 排序。

Sort 是 caller 可选的 CPU index stage，对应 `zcsr_sort_instance_order`。所有 draw entry 按 submission order 提交，不在内部排序；多 texture 场景由 caller 先按 texture 分区，再对每个 run 调用一次 draw entry。

## Draw entries

每个 entry 一次只接收一个 `texture`。`records` 由 caller 持有，draw 返回后仍归 caller。

| function | record | layout | primitive / attributes | cull / select | sort | count limit |
|---|---|---|---|---|---|---|
| `zcsr_gl_draw_instances` | `zcsr_gl_instance` 168 B | `full` | 6-vertex `GL_TRIANGLES` / 13 attributes | yes：cull/select + gather | no | 65,535 |
| `zcsr_gl_draw_instances_visible` | `zcsr_gl_instance` 168 B | `full` | 6-vertex `GL_TRIANGLES` / 13 attributes | no | no | internal chunk |
| `zcsr_gl_draw_instances_plain` | `zcsr_gl_instance_plain` 40 B | `full` | 4-vertex `GL_TRIANGLE_STRIP` / 5 attributes | no | no | internal chunk |
| `zcsr_gl_draw_instances_compact` | `zcsr_instance_compact` 36 B | `compact` | 6 vertices / packed attributes | yes：cull/select | no | 65,535 |

### `zcsr_gl_draw_instances`

```c
size_t zcsr_gl_draw_instances(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                              const zcsr_gl_instance* instances, size_t count);
```

FULL layout 的通用 entry。一次调用处理一个 texture。

Behavior：

- 对 `instances[0..count)` 执行 cull/select：offscreen、`alpha <= 0`、invalid record（`ZCSR_DEBUG_VALIDATE`）、`ramp_amount > 0` 但未绑定 ramp atlas、以及当前 layout/color tier 未编入的 stage，均被拒绝。
- retained record 按原 submission order gather 到 staging array，再 upload、draw。gather 不改变相对顺序。
- `count` 上限为 65,535（`ZCSR_CULL_BITMAP_CAPACITY`）。
- 返回实际 submitted 的 instance count；`r == NULL`、`texture == 0`、`instances == NULL` 或 `count == 0` 返回 0。Culling 可能使返回值小于 `count`。
- 不执行 sort。多 texture 或需要 painter order 时，先由 caller 分区/排序。

Availability：`full` layout。

### `zcsr_gl_draw_instances_visible`

```c
size_t zcsr_gl_draw_instances_visible(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                      const zcsr_gl_instance* instances, size_t count);
```

FULL layout 的 no-cull sibling entry。Caller 保证 `count` 个 record 全部可见且有效。

Behavior：

- 不执行 select、cull、per-instance bitmap test 或 gather/reorder。
- 168 B record 连续 upload，按 submission order draw。
- `count` 超过 `ZCSR_GL_MAX_INSTANCES` 时内部按 capacity 分 chunk，不丢 record。
- 返回 submitted count；invalid renderer/texture/array 返回 0。
- 不执行 sort。

Availability：`full` layout。

### `zcsr_gl_draw_instances_plain`

```c
size_t zcsr_gl_draw_instances_plain(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                    const zcsr_gl_instance_plain* records, size_t count);
```

FULL layout 的纯图 entry。独立 program、VAO、VBO。

Behavior：

- record 只包含 center、size、UV rect、rotation、alpha。
- fragment 输出 `texel * vec4(1,1,1,a)`，与 general entry 在 `tint=1`、`MULTIPLY`、无 optional stage 时的结果一致。
- 无 tint、mode、amount、recolor、ramp、glow、chroma、emiss、rim 字段；这些 stage 不参与该 entry。
- 不执行 cull、select 或 sort。
- `count` 超过 `ZCSR_GL_MAX_INSTANCES` 时内部按 capacity 分 chunk。
- 返回 submitted count；invalid renderer/texture/array 返回 0。

Availability：`full` layout。一次调用提交完整 range；不提供按 chunk 拆分的独立 entry。

### `zcsr_gl_draw_instances_compact`

```c
size_t zcsr_gl_draw_instances_compact(zcsr_gl_renderer* r, zcsr_gl_texture texture,
                                      const zcsr_instance_compact* records, size_t count);
```

COMPACT layout entry。直接处理 36 B record，不经过 168 B record staging 或转换。

Behavior：

- 对 36 B record 执行 cull/select，retained record gather 后 upload、draw。
- record 只表达 center、size、UV、rotation、alpha；tint / mode / amount / recolor / ramp / glow / chroma / emiss / rim 不编入该 layout。
- `count` 上限为 65,535（`ZCSR_CULL_BITMAP_CAPACITY`）。
- 返回实际 submitted 的 record count；invalid renderer/texture/array 返回 0。
- 不执行 sort。

Availability：`compact` layout。

### `zcsr_sort_instance_order`

```c
size_t zcsr_sort_instance_order(const uint32_t* keys, uint32_t* order,
                                uint32_t* scratch, size_t count);
```

CPU index sort stage，不接触 wide record array。

- `ZCSR_SORT_TIER=key`：对 `keys[0..count)` 执行 stable LSD radix sort，输出 `order[0..count)` permutation；tie 保持原 index 升序。
- `ZCSR_SORT_TIER=none`：`order[i] = i`，sort code 不编入。
- `order` 与 `scratch` 由 caller 提供，各 `count` 个 `uint32_t`。
- 返回 `count`；`keys == NULL`、`order == NULL`、`scratch == NULL` 或 `count == 0` 返回 0。

## Renderer lifecycle

| function | behavior |
|---|---|
| `zcsr_gl_renderer* zcsr_gl_create(zcsr_surface* surface, void* buffer, size_t bytes)` | 在 surface 上创建 GL 3.3 Core / GLES 3.x context 与 renderer state；state 位于 caller buffer；失败返回 `NULL` |
| `void zcsr_gl_destroy(zcsr_gl_renderer* r)` | 销毁 renderer 与 context |
| `void zcsr_gl_clear(zcsr_gl_renderer* r, float r, float g, float b, float a)` | 清空当前 render target |
| `void zcsr_gl_present(zcsr_gl_renderer* r)` | `linear` tier 执行一次 LUT encode 并 present；`direct` tier 直接 present |
| `bool zcsr_gl_read_rgba(zcsr_gl_renderer* r, void* rgba, size_t bytes, int* out_w, int* out_h)` | 读取 encoded RGBA8 frame；用于 present 前的确定性回读 |

`zcsr_gl_create` 的 renderer 结构体较大。reference hosts 预留 16 MiB static/arena buffer；buffer 不足时返回 `NULL`。

## Records

### `zcsr_gl_instance` — 168 B

| offset | field | type | upload | semantics |
|---|---|---|---|---|
| 0 | `cx`, `cy` | `float[2]` | GPU | center，pixel |
| 8 | `w`, `h` | `float[2]` | GPU | size，pixel |
| 16 | `u0`, `v0`, `u1`, `v1` | `float[4]` | GPU | atlas UV sub-rect；full texture 用 `0,0,1,1` |
| 32 | `r`, `g`, `b`, `a` | `float[4]` | GPU | modulation color |
| 48 | `rotation` | `float` | GPU | radians，绕 center |
| 52 | `amount` | `float` | GPU | MIX/ADD blend strength |
| 56 | `mode` | `float` | GPU | `zcsr_color_mode` |
| 60 | `recolor` | `zcsr_color_transform` | GPU | hue / ramp / glow / chroma / emiss / rim；zero = unchanged |
| 156 | `tex` | `uint32_t` | CPU only | texture handle，用于按 texture 分 run |
| 160 | `z` | `float` | CPU only | painter order；larger = farther，先 draw |
| 164 | `has_alpha` | `bool` | CPU only | texture 含非 opaque pixel；用于 translucent sort |

`z` 必须为 finite non-NaN。`tex`、`z`、`has_alpha` 不进入 GPU attribute。

### `zcsr_gl_instance_plain` — 40 B

```c
typedef struct zcsr_gl_instance_plain {
    float cx, cy;
    float w, h;
    float u0, v0, u1, v1;
    float rotation;
    float a;
} zcsr_gl_instance_plain;
```

10 floats，40 B。无 tint、mode、amount、recolor、ramp、glow、chroma、emiss、rim、layer 字段。

### `zcsr_instance_compact` — 36 B

```c
typedef struct {
    float cx, cy;
    float w, h;
    float u0, v0, u1, v1;
    uint32_t pack;
} zcsr_instance_compact;
```

`pack` 为 little-endian `uint32_t`：

| bits | field | encoding |
|---|---|---|
| 0..15 | rotation | normalized short；one full circle = 65,536 |
| 16..23 | alpha | 8-bit，0..255 |
| 24..31 | reserved | write 0，read ignore |

### `zcsr_instance_pos_uv` — 32 B

`pos_uv` assembly value 的 record：center、size、UV，无 rotation/alpha；走通用链入口，不产生独立 compact 入口。

## Capacity and memory

`ZCSR_GL_MAX_INSTANCES` 默认 65,535。覆盖方式为 compile definition，例如：

```cmake
target_compile_definitions(zcsr_glrender PRIVATE ZCSR_GL_MAX_INSTANCES=<value>)
```

CMake cache 不提供该 option。

`count <= ZCSR_GL_MAX_INSTANCES` 时一次 `glDrawArraysInstanced` 完成，`draw_calls=1`。`visible` 与 `plain` 在 `count > capacity` 时由 engine 内部按 capacity 分 chunk；generic 与 compact 的 cull/select 路径上限为 65,535。

Ring VBO 为 `ZCSR_GL_INSTANCE_SLOTS(8) × capacity × stride`：

| record | stride | 65,535 capacity | 10,000 capacity |
|---|---|---|---|
| `zcsr_gl_instance` | 168 B | 88,079,040 B / 84.00 MiB / 88.08 MB | 13,440,000 B / 12.82 MiB / 13.44 MB |
| `zcsr_gl_instance_plain` | 40 B | 20,971,200 B / 20.00 MiB / 20.97 MB | 3,200,000 B / 3.05 MiB / 3.20 MB |
| `zcsr_instance_compact` | 36 B | 18,874,080 B / 18.00 MiB / 18.87 MB | 2,880,000 B / 2.75 MiB / 2.88 MB |

MiB = 1024² bytes；MB = 10⁶ bytes。除 ring VBO 外，renderer 结构体内嵌一份 CPU staging array，不 ×8。

`sizeof(zcsr_gl_renderer)`：`full` 13,964,504 B（13.32 MiB）；`compact` 2,954,624 B（2.82 MiB）。

## Usage

```c
#include <zcsr/gl_render.h>
```

Link `zcsr_glrender`。`zcsr_surface` 由 runtime host 提供；renderer state 位于 caller buffer。

```c
static unsigned char arena[16u << 20];

zcsr_gl_renderer* r = zcsr_gl_create(surface, arena, sizeof arena);
if (!r) return 1;

zcsr_gl_texture tex = zcsr_gl_texture_create(r, rgba, w, h);
zcsr_gl_texture_filter(r, tex, false); /* nearest */

zcsr_gl_clear(r, 0.02f, 0.025f, 0.035f, 1.0f);
zcsr_gl_draw_instances_plain(r, tex, records, count);
zcsr_gl_present(r);

zcsr_gl_texture_destroy(r, tex);
zcsr_gl_destroy(r);
```

`zcsr_gl_texture_create` 创建 DISPLAY texture；`zcsr_gl_texture_create_ex` 显式声明 encoding；texture `0` 为 invalid。

Frame sequence：

1. 构造 record array：`zcsr_gl_instance`、`zcsr_gl_instance_plain` 或 `zcsr_instance_compact`。
2. 多 texture 场景先按 texture 分区；需要 painter order 时调用 `zcsr_sort_instance_order`。
3. 对每个 texture run 调用一次对应 draw entry，检查返回值。
4. `linear` tier 调用 `zcsr_gl_present` 完成唯一一次 encode；`direct` tier 无 encode。

168 B general path：

```c
size_t count = zcsr_scene_build_instances(&scene, instances, capacity);
zcsr_gl_draw_instances(renderer, texture, instances, count);
zcsr_gl_present(renderer);
```

Caller 保证全部可见时：

```c
zcsr_gl_draw_instances_visible(renderer, texture, instances, count);
```

COMPACT path：

```c
zcsr_gl_draw_instances_compact(renderer, texture, records, count);
```

Plain path：

```c
zcsr_gl_draw_instances_plain(renderer, texture, records, 65535);
```

`zcsr_camera_3d_ortho` 与 `zcsr_camera_3d_persp` 只做 projection math，不持有 GL；两者都没有 depth/sort/clip 管线声明，不能单独当作完整 space：前者是 3D orthographic camera math，后者是 CPU point/billboard perspective utility。`glrender` 不读取 scene document，只接收 record array。空间状态与 fail-closed 规则见 `docs/SPACE_CONTRACT.md`。

## Build options

| option | values | default | effect |
|---|---|---|---|
| `ZCSR_INSTANCE_LAYOUT` | `full` / `pos_uv` / `compact` | `full` | record type、stride、draw entry set |
| `ZCSR_COLOR_TIER` | `linear` / `direct` | `linear` | present encode path |
| `ZCSR_SORT_TIER` | `key` / `none` / `full` | `key` | CPU index sort stage |
| `ZCSR_BUILD_TESTS` | `ON` / `OFF` | `ON` | repository contract tests |
| `ZCSR_ENABLE_FORMAT_GATE` | `ON` / `OFF` | `ON` | printf format-gate CTest |

## Build

构建树必须位于源码树之外；构建输出不属于仓库内容。唯一构建输出根为 `<build-root>`，布局固定为 `<build-root>/<repo>/<preset>`，默认 preset 为 `main`（Windows、Linux、macOS、Android 共用同一根）。同一 preset 的构建目录长期保留并增量覆盖，代码修改后直接重建，不删除构建目录；不同配置使用独立 preset 目录隔离。`repo_hygiene` 与根 CMake guard 阻止把 `CMakeCache.txt`/对象文件写入工作树。

Windows：

```
cmake -S <repo> -B <build-root>/<repo>/main -G "Visual Studio 18 2026" -A x64
cmake --build <build-root>/<repo>/main --config Release
ctest --test-dir <build-root>/<repo>/main -C Release --output-on-failure
```

Linux：

```
cmake -S <repo> -B <build-root>/<repo>/main -DCMAKE_BUILD_TYPE=Release
cmake --build <build-root>/<repo>/main -j
ctest --test-dir <build-root>/<repo>/main --output-on-failure
```

Linux backend dependencies：X11/GLX 需要 `libx11-dev`、`libgl1-mesa-dev`，`libxrandr-dev` 可选；`inputext_x11` 需要 `libxtst-dev`；Wayland/EGL 需要 `wayland-client`、`wayland-scanner`、`wayland-protocols`、`libxkbcommon-dev`、`libegl1-mesa-dev`；audio 可选 `libpipewire-0.3-dev` + `libspa-0.2-dev` 或 `libasound2-dev`。

macOS 15+ / Xcode 16+：

```
cmake -S <repo> -B <build-root>/<repo>/macos -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
cmake --build <build-root>/<repo>/macos -j
./tools/verify_macos_linear.sh
```

macOS 构建与运行需要真实 GUI session，不能使用 headless CI。

## Android

NativeActivity + NDK，不使用 Gradle：

```
cmake -S android -B "<build-root>/<repo>/android-arm64" -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "<build-root>/<repo>/android-arm64" --parallel

ANDROID_SDK_ROOT=$SDK ZCSR_ANDROID_SO="<build-root>/<repo>/android-arm64/libzcsr_phase0.so" \
ZCSR_ANDROID_APK="<build-root>/<repo>/android-arm64/zcsr_phase0_1.0.0_arm64.apk" \
ZCSR_ANDROID_BUILD_DIR="<build-root>/<repo>/android-stage" \
ZCSR_DEBUG_KEYSTORE=<debug-keystore> ZCSR_DEBUG_STOREPASS=<store-pass> \
bash tools/android_pack.sh

ANDROID_SDK_ROOT=$SDK ZCSR_ANDROID_APK="<build-root>/<repo>/android-arm64/zcsr_phase0_1.0.0_arm64.apk" \
ZCSR_ANDROID_LOG_DIR="<build-root>/<repo>/android-device-logs" \
bash tools/test_all_android.sh
```

目标平台契约：NDK r27c、ABI `arm64-v8a`、API 24；GLES 3.0 特性声明由 Android GLES 3.2 运行时上下文满足下限。生命周期、input、AAudio 与 native marker 见 `android/README.md`。

## Tools

`tools/` 脚本按平台提供，输出写入 source tree 之外。

| script | system | function |
|---|---|---|
| `check_no_cross_includes.sh` | POSIX shell | 检查 module 是否越界 include |
| `check_media_deps.sh` | Linux / macOS | 探测 FFmpeg / libwebp headers、libs、version、license |
| `check_media_deps.ps1` | Windows | 同上 |
| `android_pack.sh` | Linux / macOS | aapt2 link、`.so` packaging、zipalign、apksigner |
| `test_all_android.sh` | Linux / macOS | install、launch、touch/swipe、HOME resume、native marker 断言 |
| `verify_macos_linear.sh` | macOS GUI session | 构建并运行 linear frame gate，读取真实 backbuffer |
| `test_all_macos.sh` | macOS GUI session | 仓外构建 + ctest + editor smoke |
| `verify_light2d_shot.ps1` | Windows | 状态触发回读，flame pixel 亮度探针 |
| `gpu_probe.c` | GL system | 打印 `GL_RENDERER`、`GL_VERSION`、extensions |

Android 与 macOS 脚本在缺少设备或 GUI session 时失败，不跳过。

## Optional media dependencies

FFmpeg 与 libwebp 不随仓库分发；`third_party/prebuilt/` 被 `.gitignore` 排除。缺失时 build 仍成功，对应 backend fail-closed：WebP 与 FFmpeg 格式报告 `caps=false`，decode 返回 `UNSUPPORTED`。

License 基线：本项目 AGPL-3.0；FFmpeg 必须为 LGPL variant 且 dynamic link。GPL variant 不可用。

Probe 要求 header 与 lib 同时存在：FFmpeg 五个 lib（avcodec / avformat / avutil / swscale / swresample）；libwebp 三个 lib（webp / webpdemux / sharpyuv）。Root override：`ZCSR_DEPS_ROOT`、`ZCSR_FFMPEG_ROOT`、`ZCSR_LIBWEBP_ROOT`。

| system | install |
|---|---|
| Windows | vcpkg 安装 `ffmpeg` 与 `libwebp`（triplet `x64-windows`）；root 指向 vcpkg 安装树 |
| Debian / Kali | `apt-get install -y libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev libwebp-dev libsharpyuv-dev`；root `/usr` |
| Fedora / RHEL | 启用 RPM Fusion；`dnf install -y ffmpeg-devel libwebp-devel`；root `/usr` |
| Arch | `pacman -S --needed ffmpeg libwebp`；root `/usr` |
| macOS | 使用 LGPL dynamic build（自建或 LGPL package）；MacPorts/Homebrew 默认 GPL variant 不可用 |
| Android | 无系统包；cross-compile 或 per-ABI prebuilt；缺失时 fail-closed |

版本矩阵见 `third_party/DEPENDENCIES.md`；格式能力见 `docs/MEDIA_SUPPORT.md`。

## Constraints

- C17 only；不使用 C++、exception、RTTI。日志 API 与四档语义见 `docs/LOGGING_CONTRACT.md`。
- Zero-heap 是 policy target：engine-owned 代码不得新增 `malloc/free`；当前公共 API 的库内分配、调用方释放规则见 `docs/MEMORY_OWNERSHIP.md`，逐条违约见 `docs/DEVIATIONS.md`。这些是 known violations，不是 exceptions。
- 一个 process 一个 window；window、surface、input pump 属于 runtime host。
- Module 只 include `<zcsr/...>` contract header；不 include 其他 module source 或 relative path。
- Build tree 必须在 source tree 外；build 输出不入库，根 `CMakeLists.txt` 在 configure 期拒绝 in-tree build，`repo_hygiene` 扫描已提交/未提交的构建残留。
- 单一 render backend：OpenGL 3.3 Core / GLES 3.x。`ZCSR_RENDER_BACKEND_CPU` 为 reserved，`zcsr_render_backend_available(ZCSR_RENDER_BACKEND_CPU)` 返回 false；GPU 不可用时 create 失败，不退回 software。
- `linear` 为独立 present 轴；`RGBA16F` color attachment 不可用时 renderer 创建失败，不静默降级。
- 纯图配置可直接使用 `compact` layout + `direct` color + `sort none`，不依赖 linear 的附加条件。

## Performance reference

### 固定负载定义

可复现的对照负载固定为：65,535 instances、1920×1080、nearest filter、alpha 0.75、`direct` color tier、单 texture、无 cull、无 sort。

### 测量协议与判据

- 指标为每帧 GPU 成本，采用 finish-equivalent frame time；present 不计入帧时间。
- 上传记账有两种互斥口径：上传计入 GPU 计时，或上传排除（GPU-only）。两种口径的结果不可互换，引用任一数字时必须标明口径。
- Draw count 只是 API 上限造成的提交形状：`count <= ZCSR_GL_MAX_INSTANCES` 时一次 `glDrawArraysInstanced` 完成，`draw_calls=1`；超过 capacity 时按 capacity 分 chunk。分片次数是接口限制的结果，不是性能算法，也不作为对照指标。
- 跨引擎对照仅在 simple instanced path 且双方口径一致时成立；linear HDR、complex color stage、Light2D/shadow 路径没有对应对照实现，其数据不能写成跨引擎胜负结论。
- 帧内正确性判据：cull/select 拒绝的 record 不进入 staging；retained record 保持 submission order；`linear` tier 在 present 前完成唯一一次 LUT encode；回读帧在固定负载下逐像素与确定性参考一致。

## Documentation

| file | content |
|---|---|
| `docs/ARCHITECTURE.md` | zero-heap policy target（含已知违约）、zero-coupling、platform / audio / input backend 与 thread model |
| `docs/DECISIONS.md` | glrender comments 中 `Ruling N` 标签的约束定义 |
| `docs/API_REFERENCE.md` | contract header index 与 API rules |
| `docs/MEMORY_OWNERSHIP.md` | normative allocation / release table for public APIs; known violations |
| `docs/RELEASE_POLICY.md` | internal test tree version pin contract |
| `docs/RENDER2D_CONTRACT.md` | 2D coordinate、color space、G-buffer contract；默认 2.5D space |
| `docs/SPACE_CONTRACT.md` | 各 projection space、bundle 字段、实现状态与 fail-closed 规则 |
| `docs/LINEAR_SPACE_ARCHITECTURE.md` | 线性空间与四个封闭渲染环境（投影身份 + S/P/L + 内部特效）架构与公式边界 |
| `docs/CAMERA_ARCHITECTURE.md` | camera/projection ownership map for the four strong-typed cameras, projection identities, 2.5D bridge boundary, capacity vs projection, Joy comparison, closed env bundles, environment × backend tech stack, extension contract |
| `docs/CAMERA_MATH_MODEL.md` | camera math baseline: coordinate conventions, formulas of the four strong-typed projection identities, restricted inter-identity bridging and algebraic relations, clipping/depth, unprojection/picking, normals, acceptance values, backend profile boundary |
| `docs/PROJECTION_SOURCE_CONTRACT.md` | 投影公式归属：2D/2.5D 各有独立生成源（`projection/camera_2d.proj.json` / `camera_2_5d.proj.json`），配置期由 `tools/gen_camera_projection.py` 渲染为 4 个入树生成产物（每相机一个 CPU forward 内联 + 一个 GLSL 宏）；由对应强类型相机与 6 套 geo program 持有调用。CPU/GL 一致性由真实 GL 读回测试 `zcsr_gl_l2d_geo_readback` 校验，产物同步由 `generated_projection_sync` 守卫。旧 `height_shear.proj` 受限语法、旧 Python codegen 生成器与生成物已从当前树删除，仅存 git 历史；公式细节见 `docs/CAMERA_MATH_MODEL.md` |
| `docs/GL_BACKEND_CONTRACT.md` | glrender 后端契约：入口分层、ABI、平台地址解析、持久映射实例环与六域状态缓存 |
| `docs/DETERMINISM.md` | 时间所有权、帧哈希域（linear/encoded、scene/UI）、headless 语料范围、跨平台比较分层 |
| `docs/ADMISSION_CONTRACT.md` | `func_id` ABI、编译期注册表、外部实现编入、zero-heap policy boundary、L1/L2/L3 与工具归属 |
| `docs/COLOR_LIGHT_SHADOW_CONTRACT.md` | color / light / shadow cross-module contract |
| `docs/LIGHT2D_MATH_MODEL.md` | Light2D math |
| `docs/LIGHT2D_INTEGRATION.md` | Light2D integration |
| `docs/LIGHT2D_PIPELINE_MAP.md` | Light2D 管线结构、文件职责与边界 |
| `docs/MEDIA_SUPPORT.md` | media format capability matrix |
| `docs/MEDIA_T0_SPEC.md` | 媒体 T0 支持层级、格式枚举冻结值与断言判据 |
| `docs/TESTING.md` | 测试分层、构建布局、复现命令与守卫判据 |
| `docs/LOGGING_CONTRACT.md` | 日志分层、worker/队列与 shutdown 契约（revision 1） |
| `docs/PREPROCESSOR_GUARD.md` | 编译期 `#if` 分支基线守护与债务分类 |
| `docs/TIER_OPTION_CONTRACT.md` | 实例渲染 layout / sort / 持久环编译期轴合法值表 |
| `docs/DEVIATIONS.md` | known deviations |

`docs/archive/` 只保留历史 architecture 与 API 说明，不代表当前实现。

## License

GNU Affero General Public License v3.0（AGPL-3.0）。完整文本见 `LICENSE`。Copyright (C) 2026 Talmaidev。

`third_party/` 与 `modules/*/third_party/` 下的第三方组件保留各自 license；汇总见 `THIRD_PARTY_NOTICES.md`。
