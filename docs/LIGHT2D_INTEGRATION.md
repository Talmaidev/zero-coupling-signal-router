# LIGHT2D_INTEGRATION.md — Light2D 接入层与当前实现

Light2D 是 glrender 之上的 2.5D 延迟光照管线：宿主提交世界坐标几何，引擎写
G-buffer，光照与阴影在线性空间累加，最后由统一的 present/read_rgba 做一次
显示编码。本文描述当前接入契约；投影分类见 `SPACE_CONTRACT.md`，投影公式
来源见 `PROJECTION_SOURCE_CONTRACT.md`，颜色域见 `RENDER2D_CONTRACT.md` §1.1。

## 1. 渲染阶段

```
zcsr_light2d_begin_geometry
  └─ zcsr_gl_l2d_geo_begin / face / tex_face / end   （宿主提交几何）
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

## 3. 相机与投影

`zcsr_camera` 持有 `center_x/center_y`、`px_per_unit`、`view_w/view_h` 和唯一的
`height_shear`（`k`）。2D 与 2.5D 是两个显式公式分支：`k = 0` 走 2D
相似投影，`k != 0` 走 2.5D 高度剪切；两者都在 `camera.c` 中调用同一份
生成的 C 公式。Light2D 几何 VS 使用同一 `.proj` 生成的 GLSL 函数，不手写
第二份投影算术。

参数来源：

- `k`、`p`、中心点来自 `zcsr_camera`；`W/H` 来自当前 viewport。
- Light2D 的 `set_camera` 保存活指针；相机字段改动下一帧生效。
- 不允许第二个 shear 常量、第二个 PPU 基准或第二个 viewport 尺寸。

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
  `GL_MAX_TEXTURE_SIZE` 在运行时检查；超过时 `set_ray_boxes` 失败，不静默截断。
- `u_BoxCount` 是本次上传的盒数，shader 循环 `i < u_BoxCount`；没有固定
  uniform 数组或隐藏的盒数截断。

## 6. 颜色

- G-buffer G0/G1/G3 是线性 RGBA16F；G2 法线是 RGBA8。
- display 纹理默认以 sRGB8 存储并由采样器解码；`_ex` 入口的 LINEAR 源纹理直通，
  display tint/albedo 在提交边界由 CPU 解码一次。
- 合成、光照累加、tonemap 都在线性域；`present/read_rgba` 只做一次 sRGB
  encode。`DIRECT_SRGB` 是编译期直写档，不是默认发布路径。

## 7. 最小调用示例

```c
zcsr_light2d_limits limits = { 128, 96, 24 }; /* 示例，不是引擎预设 */
size_t bytes = zcsr_light2d_buffer_bytes_required_ex(&limits);
void* buffer = malloc(bytes);
zcsr_light2d_ctx* ctx = zcsr_light2d_create_ex(
    r, ZCSR_LIGHT_QUALITY_HIGH, ZCSR_LIGHT_QUALITY_HIGH,
    &limits, w, h, buffer, bytes);

zcsr_light2d_set_camera(ctx, &cam);
zcsr_light2d_add_occluder(ctx, &occ);

zcsr_light2d_begin_geometry(ctx);
zcsr_gl_l2d_geo_begin(r, &cam);
zcsr_gl_l2d_geo_face(r, corners_xyz, albedo_rgba, normal_xyz, emissive_rgba);
zcsr_gl_l2d_geo_end(r);
zcsr_light2d_begin_lighting(ctx);
zcsr_light2d_add_light(ctx, &light);
zcsr_light2d_end_lighting(ctx);
```

## 8. 失败语义

- `create_ex` 拒绝非法 quality、非法 limits、过小 buffer、缺失 deferred
  能力；失败时不返回半初始化 context。
- `add_light` / `add_occluder` 容量满时返回 false 并打 WARN；不静默丢。
- `geo_begin` 失败不置 active；非 active 的 `geo_face/tex_face/end` 返回 false。
- 相位错误（在 geometry 阶段外调用 geo）不会被 API 强制拦截；宿主必须按
  上述顺序提交。
