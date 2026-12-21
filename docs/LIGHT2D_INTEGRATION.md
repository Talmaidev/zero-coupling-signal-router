# LIGHT2D_INTEGRATION.md — Light2D 接入层与实现契约

Light2D 是 glrender 之上的 2.5D 延迟光照管线：宿主提交世界坐标几何，引擎写
G-buffer，光照与阴影在线性空间累加，最后由统一的 present/read_rgba 做一次
显示编码。本文规定接入契约；投影分类见 `SPACE_CONTRACT.md`，颜色域见
`RENDER2D_CONTRACT.md` §1.1。投影公式归属四个强类型相机模块，CPU forward 由
生成内联头产出（生成源 / 产物见 `docs/PROJECTION_SOURCE_CONTRACT.md` §6）。

## 1. 渲染阶段

```
zcsr_light2d_begin_geometry
  └─ zcsr_gl_l2d_geo_begin_2d / begin_2_5d / face / tex_face / end
                                                          （宿主提交几何）
zcsr_light2d_begin_lighting
  ├─ zcsr_light2d_add_light × N                        （世界坐标光）
  └─ zcsr_light2d_add_occluder × N                     （世界坐标遮挡体，可选）
zcsr_light2d_end_lighting
  └─ shadow mask / ray test + N·L + 线性合成
```

`begin_geometry` 绑定四附件 G-buffer；`begin_lighting` 绑回统一线性帧。
`end_lighting` 只写线性值，不 encode。宿主随后照常画 HUD，`present` 或
`read_rgba` 统一编码一次。

## 2. 几何与法线

- 角点是世界坐标 `(x, y, z)`，`z` 为离地高度；地面 `z = 0`。
- 平色入口 `zcsr_gl_l2d_geo_face` 接受 display-domain albedo 与线性 emissive；
  纹理入口 `zcsr_gl_l2d_geo_tex_face` 接受 display 纹理与 display tint，
  `_ex` 入口显式指定纹理/颜色域和线性 tint。
- 法线约定：`(0, 0)` 解码为朝上 `(0, 0, 1)`；其他值解码为平面内墙法线
  `(nx, ny, 0)`。N·L 是三维 `max(0, dot(N, L))`，没有附加 base 项。
- 几何按远到近提交；Light2D 不替宿主做深度排序或半透明排序。

## 3. 相机、环境输入与投影

### 3.1 环境契约与最小输入

Light2D 自己不选择环境、不调用环境工厂，也不接收整个封闭环境对象。封闭
环境契约唯一归四个 `zcsr_linear_env`（`ZCSR_LINEAR_ENV_2D` / `_2_5D` /
`_3D_ORTHO` / `_3D_PERSPECTIVE`）；Coordinator（`include/zcsr/linear_space/
coordinator.h`）是唯一 public selector，再把所选环境映射到 Light2D 的最小
输入：

- 环境类型枚举仅 `ZCSR_LIGHT2D_ENV_2D = 0`、`ZCSR_LIGHT2D_ENV_2_5D = 1`；
  没有 LEGACY 类型，也没有旧公式回退。
- 最小输入结构 `zcsr_light2d_env_input` 携带 kind 与能力/约束标志
  （allow_point / allow_parallel / allow_spot / require_ray_shadows /
  require_normals；`allow_spot` 仅为恒 false 的 ABI/JSON 字段，SPOT 已关闭）；构造与校验入口：
  `zcsr_light2d_env_input_make`、`zcsr_light2d_env_input_is_valid`、
  `zcsr_light2d_env_input_supported`、`zcsr_light2d_env_input_accepts_light`，
  绑定/读取入口：`zcsr_light2d_set_env_input` / `zcsr_light2d_get_env_input`。
- Coordinator id → Light2D env kind 的映射助手
  `zcsr_light2d_env_kind_from_linear_env` 声明在
  `include/zcsr/linear_space/light2d_bridge.h`；`light2d.h` 本身不 include
  任何 `linear_space` 头，调用方需要该映射时自行包含桥接头。

未绑定 env 输入，或相机类型与 env kind 错配，在 `begin_lighting` 阶段
fail-closed（见 §8）；不存在内置回退 GPU 公式。

### 3.2 强类型相机

Light2D 通过两个强类型相机 setter 绑定相机，存活指针不拷贝：

- `zcsr_light2d_set_camera_2d(ctx, const zcsr_camera_2d*)` /
  `zcsr_light2d_get_camera_2d(ctx)` —— 配 `ZCSR_LIGHT2D_ENV_2D`。
- `zcsr_light2d_set_camera_2_5d(ctx, const zcsr_camera_2_5d*)` /
  `zcsr_light2d_get_camera_2_5d(ctx)` —— 配 `ZCSR_LIGHT2D_ENV_2_5D`。

相机类型必须与绑定的 env kind 匹配：ENV_2D 只接受 `zcsr_camera_2d`，
ENV_2_5D 只接受 `zcsr_camera_2_5d`；错配的 setter 被拒绝，begin_lighting
再次校验并 fail-closed。宿主 struct 必须活到下次 setter 或 destroy；相机
字段改动下一帧生效。

### 3.3 投影公式归属

投影公式的唯一实现归相机模块，Light2D 与 GL 载体不定义第二份：

- 2D：`zcsr_camera_2d` 的 `view_make` / `world_to_px` / `world_to_px_size` /
  `px_to_world`（相似投影，无 shear 项）。
- 2.5D：`zcsr_camera_2_5d` 的 `view_make` / `world_to_px` /
  `px_to_world_at_z` / `px_to_world_ground` / `world_to_px_size`
  （高度剪切 `k = height_shear`）。
- Light2D CPU 地面 footprint / 遮挡边 / 光源落位经内部 `zcsr_l2d_ground_project`
  消费上述绑定相机正演（2.5D 按 `wz=0`）；无匹配相机或非有限时 fail-closed，不写 out。
  仅 `zcsr_l2d_camera_ppu` 保留作世界单位 → px 阴影长度换算；无并列第二份
  平面仿射。视口以 ctx 自身 `width/height` 为准：helper 调正演前复制相机为局部、
  覆盖 `view_w/view_h`，相机视口字段不覆盖渲染目标。

几何载体为 6 套 program（2D / 2.5D × 平色 / 纹理 / 法线贴图），各套 VS 嵌入
对应相机的生成 GLSL 宏（`ZCSR_GLSL_CAMERA_2D_PROJECTION` /
`ZCSR_GLSL_CAMERA_2_5D_PROJECTION`，产物在 `include/zcsr/generated/`），按相机
消费 View uniform `u_cam` / `u_ppu` / `u_k` / `u_view`（2D 无 `u_k`，2.5D
`k = height_shear`）；`begin_2d` 只绑 2D 程序，`begin_2_5d` 只绑 2.5D 程序。
载体不选环境、不调工厂、不另写一份投影算术。CPU/GL 投影一致性与生成产物同步属
本契约约束（校验入口 `zcsr_gl_l2d_geo_readback`、`generated_projection_sync`；
归属详见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。

参数来源：中心点、PPU、shear 来自相机；`W/H` 来自当前 GL viewport（渲染
目标权威）。不允许第二个 shear 常量、第二个 PPU 基准或第二个 viewport
尺寸。

### 3.4 场景光照参数（宿主输入，不是环境契约所有者）

`zcsr_light2d_scene_lighting` 只承载宿主输入的场景参数：ambient RGB、
exposure、global AO、sun（方向/颜色/强度/投影开关/影长缩放）。默认值由
`zcsr_light2d_scene_lighting_default` 填充，合法性由
`zcsr_light2d_scene_lighting_is_valid` 校验；ctx 读写入口
`zcsr_light2d_set_scene_lighting` / `zcsr_light2d_get_scene_lighting`。
它是宿主输入参数，不是环境契约所有者；环境契约唯一归四个 `zcsr_linear_env`。

## 4. 容量所有权

Light2D 的灯光、遮挡体和每遮挡体顶点数全部由调用方通过
`zcsr_light2d_limits` 指定：

```c
typedef struct {
    size_t max_lights;
    size_t max_occluders;
    size_t max_occluder_verts; /* 3..255；0 仅在 max_occluders == 0 时成立 */
} zcsr_light2d_limits;

size_t zcsr_light2d_buffer_bytes_required_ex(const zcsr_light2d_limits*);
zcsr_light2d_ctx* zcsr_light2d_create_ex(renderer, initial_quality,
                                         max_quality, const limits*,
                                         width, height, buffer, bytes);
```

- `max_lights` 是光记录容量；`max_occluders` 是遮挡体容量；两者都进入同一个
  caller buffer 的布局，不从 quality 推导。
- `max_occluder_verts` 是存储/ABI 上界（顶点数存为 `uint8_t`），不是阴影算法
  上限；任何可存储的凸多边形都能参与 mask 与 ray 路径。
- `zcsr_light2d_limits_default(preset)` 只是示例预设：
  LOW=16、MEDIUM=32、HIGH/ULTRA=64，遮挡体 64 × 16 顶点。引擎不把该预设当作
  唯一策略；游戏/后端可传任意合法 limits。
- `zcsr_light2d_create(...)` 是兼容入口，内部用上述预设生成 limits，再调用
  `create_ex`。`set_quality` 只切换 forward/deferred 路径和默认光/影缓冲分辨率，
  不再改变光或遮挡体容量。
- 新增代码应使用 `create_ex`；`max_quality` 只限制之后可切换到的策略上限。

## 5. 遮挡体、mask 与 ray 路径

```c
typedef struct {
    const float* xy;       /* 世界坐标，凸序 */
    size_t count;          /* 3..limits.max_occluder_verts */
    float height;          /* 顶面高度，世界单位 */
    float factor;          /* 阴影密度 (0,1] */
    float distance;        /* 有限挤出长度；<=0 为无限楔形 */
    bool reverse;
    bool self_shadow;
    bool auto_disable;
} zcsr_light2d_occluder;
```

- 2D mask 路径：逐光挤出选中边，写 shadow mask；光 pass 做 5-tap MAX dilate。
- ray 路径：`options.ray_shadows` 打开后，把所有已注册遮挡体的 footprint AABB
  + 高度上传到 renderer 的 RGBA32F 纹理，FS 对每个片元做 segment-vs-prism
  slab 测试。上传容量来自 `ctx->max_occluders`，不是固定 8/64/128。
- 纹理宽度为 `capacity * 2` texel（每盒两个 vec4），容量上限由
  `GL_MAX_TEXTURE_SIZE` 在运行时检查；超过时 `zcsr_gl_l2d_set_ray_boxes`
  失败，不静默截断。
- `u_BoxCount` 是该次提交的盒数，shader 循环 `i < u_BoxCount`；没有固定
  uniform 数组或隐藏的盒数截断。

## 6. 颜色

- G-buffer G0/G1/G3 是线性 RGBA16F；G2 法线是 RGBA8。
- display 纹理默认以 sRGB8 存储并由采样器解码；`_ex` 入口的 LINEAR 源纹理直通，
  display tint/albedo 在提交边界由 CPU 解码一次。
- 合成、光照累加、tonemap 都在线性域；`present/read_rgba` 只做一次 sRGB
  encode。`DIRECT_SRGB` 是编译期直写档，不是默认发布路径。

## 7. 最小调用示例

```c
#include "zcsr/light2d.h"
#include "zcsr/linear_space/light2d_bridge.h" /* env kind 映射助手 */

zcsr_light2d_limits limits = { 128, 96, 24 }; /* 示例，不是引擎预设 */
size_t bytes = zcsr_light2d_buffer_bytes_required_ex(&limits);
void* buffer = malloc(bytes);
zcsr_light2d_ctx* ctx = zcsr_light2d_create_ex(
    r, ZCSR_LIGHT_QUALITY_HIGH, ZCSR_LIGHT_QUALITY_HIGH,
    &limits, w, h, buffer, bytes);

/* Coordinator 选定封闭环境后，经桥接头映射最小 env kind 并绑定输入 */
zcsr_light2d_env_input env_in;
zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2_5D, &env_in);
zcsr_light2d_set_env_input(ctx, &env_in);
zcsr_light2d_set_camera_2_5d(ctx, &cam);
zcsr_light2d_add_occluder(ctx, &occ);

zcsr_light2d_begin_geometry(ctx);
zcsr_gl_l2d_geo_begin_2_5d(r, &cam);
zcsr_gl_l2d_geo_face(r, corners_xyz, albedo_rgba, normal_xyz, emissive_rgba);
zcsr_gl_l2d_geo_end(r);
zcsr_light2d_begin_lighting(ctx);
zcsr_light2d_add_light(ctx, &light);
zcsr_light2d_end_lighting(ctx);
```

2D 路径把 `ZCSR_LIGHT2D_ENV_2_5D` 换成 `ZCSR_LIGHT2D_ENV_2D`，相机换成
`zcsr_camera_2d`，几何入口换成 `zcsr_gl_l2d_geo_begin_2d`。

## 8. 失败语义

- `create_ex` 拒绝非法 quality、非法 limits、过小 buffer、缺失 deferred
  能力；失败时不返回半初始化 context。
- 环境输入未绑定、或相机类型与 env kind 错配时，`begin_lighting`
  fail-closed：phase 置 DONE 并返回 false，不进入光照阶段；没有内置回退
  GPU 公式。setter 阶段的类型错配同样被拒绝。
- `add_light` 被当前 env 能力拒绝（例如 ENV_2_5D 只收点光，拒绝平行/聚光；
  ENV_2D 收点光/平行光，拒绝聚光）、或容量满时返回 false；不静默丢。
  `add_occluder` 容量满时返回 false 并打 WARN。
- `geo_begin_2d` / `geo_begin_2_5d` 失败不置 active；非 active 的
  `geo_face/tex_face/end` 返回 false。GLSL 侧未知 env kind 不产生衰减
  （atten = 0），fail-closed。
- 相位错误（在 geometry 阶段外调用 geo）不会被 API 强制拦截；宿主必须按
  上述顺序提交。
