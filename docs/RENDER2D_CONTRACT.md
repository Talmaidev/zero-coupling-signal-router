# RENDER2D_CONTRACT.md — 2D 渲染基础契约

基线：GPU-only 运行时，保留 CPU 后端接口位。
本文规定 **2D 渲染通道、颜色空间与 G-buffer 的契约**；投影 space 的分类、bundle 和实现状态见 `docs/SPACE_CONTRACT.md`。与 `LIGHT2D_INTEGRATION.md`、`LIGHT2D_MATH_MODEL.md`、`LIGHT2D_PIPELINE_MAP.md` 交叉引用。

状态标签（每条必须挂一个）：

- FROZEN：已有实现与公开承诺一致，改它要动基线，不许顺手改。
- CONTRACT：公开接口/文档承诺。
- CURRENT：已实现行为；未冻结为不可改的跨模块承诺。
- CURRENT-LIMITED：行为明确但能力有限，限制写在同一条里。
- PROPOSED：未实现的目标规范；结构边界。
- RETIRED：已移除；仅解释已移除的名称，不得当作可用 API。
- UNSUPPORTED：明确不支持。
- UNKNOWN：结构边界未判定。


---

## 0. 两条渲染路径并存（先读这个，再看下面九节）

两条互不相同的 2D 渲染提交路径并存，共享同一个线性工作空间：

- 路径 A — 立即精灵/UI 路径：`modules/glrender/glrender_core.c` + `glrender_sprite.c` + `glrender_instanced.c`。
  屏幕像素空间，左上原点 dst rect（`include/zcsr/gl_render.h`）。纹理在采样器
  解码到线性；主 tint 在 CPU 提交边界按域解码（`zcsr_gl_set_path_a_tint_linear`
  声明调用方已给线性值），可选 recolor/glow/emissive 按各自固定域在 shader 解码；
  shader 没有按对象选择 γ/线性的分支。按 painter order 写入 **RGBA16F 线性帧目标**，
  再按 straight-alpha 在线性域混合。**不进 Light2D G-buffer，不受光照。**
- 路径 B — Light2D 延迟光照路径：`modules/glrender/glrender_l2d_geo.c` + `modules/light2d/light2d.c`
  + `glrender_light2d_ext.c`。世界空间凸四边形进 MRT G-buffer，blend/depth 全关，
  painter's order。合成结果先写线性 composite（RGBA16F），再写同一个线性帧目标。

- [FROZEN] **LINEAR_HDR 统一线性工作空间**：Path A 和 Path B 都写入
  `zcsr_gl_renderer.frame_tex`（RGBA16F 线性）；`zcsr_gl_present` / `zcsr_gl_read_rgba`
  通过 `zcsr_color_pipeline` LUT 只编码一次到显示域。任何 LINEAR_HDR 路径都不再直写默认
  framebuffer，也不在合成 FS 里各自 encode。`DIRECT_SRGB` 是独立的编译期直写装配档，
  不满足本线性帧契约，不属于默认/发布路径，也不是第二套场景颜色公式。
  `glrender_core.c` `zcsr_gl_frame_bind/encode`、`glrender.c`
  `zcsr_gl_present/read_rgba`、`glrender_light2d_ext.c` composite 输出
  `vec4(mapped,1.0)`、`render_tier.h` 的 `DIRECT_SRGB`。
- [CURRENT-LIMITED] 统一线性帧要求设备能创建 `RGBA16F` 颜色附件；不满足时
  `zcsr_gl_create` 直接失败，不退回显示域直写。1.0 的最低 GPU 契约因此包含
  float color buffer。
- [FROZEN] 后端选择接口：`zcsr_render_backend_available(GPU)` 为 true，
  `zcsr_render_backend_available(CPU)` 为 false；
  `zcsr_gl_create_with_backend(..., CPU)` 返回 NULL 并输出诊断。
  1.0 只有 GPU 一个可用运行时；CPU 只是同名接口位，不做第二套软件光栅器。
  两者若都存在，也必须共用同一个 RGBA16F 线性帧和同一次最终 LUT encode。
  `gl_render.h` 的 `zcsr_render_backend`；`glrender.c`
  `zcsr_gl_create_with_backend`。

`modules/sprite/sprite.c` 的 `zcsr_sprite_draw` 是个桥：用 `const zcsr_camera_2d*`
把世界 (x,y) 经 typed `world_to_px` / `world_to_px_size` 投成屏幕像素后喂路径 A；
`zcsr_sprite_draw_at_height` 用 `const zcsr_camera_2_5d*` 提交带高度精灵。所以**路径 A
精灵画在合成结果之上，不受点光照射**。需要被光照的精灵，
必须走路径 B 的 `geo_tex_face`（或 `zcsr_sprite_draw_lit`）显式提交世界角点，不能指望
路径 A 自动进 G-buffer。

---

## 1. 颜色空间与材质语义

- [FROZEN] 默认纹理上传 = `GL_SRGB8_ALPHA8`（`ZCSR_COLOR_SPACE_DISPLAY`），
  采样器硬件解码到线性；shader 不再对 DISPLAY texel 二次解码。需要线性数据时用
  `zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)` 上传为 `GL_RGBA8`；
  `ZCSR_COLOR_SPACE_SRGB` 同样使用 sRGB8 存储。
  `glrender_core.c` 的 `zcsr_gl_texture_create_ex` / `zcsr_gl_internal_format`。
- [CURRENT] 渲染器固定纹理池为 256 个槽（`ZCSR_GL_MAX_TEXTURES`），纹理 handle→槽索引
  是 512 槽开放寻址表。池满时 `zcsr_gl_texture_create_ex` 返回 0；调用方必须显式处理上传失败。
  `glrender_internal.h`、`glrender_core.c`。
- [FROZEN] Light2D 路径 B 的 Albedo 线性化点 = 几何提交边界：flat/tex 的
  display tint 由 CPU 在提交边界解码成线性；DISPLAY/SRGB 纹理由采样器硬件解码；
  LINEAR 数据不解码；`geo_tex_face_ex(..., ZCSR_L2D_TINT_LINEAR, ...)` 表示调用方
  已给线性 tint，CPU 原样上传；G0 是 `GL_RGBA16F` 线性附件，FS 只做线性
  `texel * tint`，没有 `u_tint_display` 分支。
  `glrender_l2d_geo.c` 的 `geo_linearize_tint` / `geo_fs` / `geo_tex_fs`。
- [FROZEN] 全帧输出编码 = `zcsr_gl_present/read_rgba` 采样
  `zcsr_color_pipeline` 生成的 LUT，一次写显示域 RGBA8；采样 LUT 前先对 RGBA16F 做一次
  HDR tonemap（`m<=1` 时不改，`m>1` 时按最大通道归一压缩），再 encode。Light2D composite FS
  只输出线性结果 `vec4(mapped,1.0)`，不再自己 encode。
  `glrender_core.c` `zcsr_gl_frame_encode`、`glrender_light2d_ext.c`
  `zcsr_l2d_make_deferred_program` / `zcsr_l2d_make_bloom_program`。
- [FROZEN] 路径 B 的 tint 默认是显示域乘子（`zcsr_gl_l2d_geo_tex_face`），CPU
  在提交边界解码后上传；线性 tint 用
  `zcsr_gl_l2d_geo_tex_face_ex(..., ZCSR_L2D_TINT_LINEAR, ...)` 配 LINEAR 源纹理。
  两种入口在 FS 里都是 `texel * tint`，没有显示/线性 uniform 分支。
  新增的可选 per-object 3x3 矩阵也在该 extended 入口，按行主序传入，在线性域应用。
  `glrender_l2d_geo.c` `geo_tex_fs` / `geo_tex_face_impl`。
- [FROZEN] flat albedo 仍按显示域常量接收，由 CPU 在提交边界解码；G0 支持 >1，
  但显示域输入解码后被 clamp 到 1.0。3x3 矩阵输出可超过 1 并由 RGBA16F 保留。
  G0 = `GL_RGBA16F`（`light2d.c` 的 `zcsr_l2d_gbuffer_formats`）；
  头文件 `gl_render_l2d_geo.h` 的 face 语义。
- [FROZEN] HDR>1 在 RGBA16F 附件上保留：G0 Albedo、G1 Position、G3 Emissive、
  光累积缓冲。
  `glrender_light2d_ext.c`（G1/G3 与光缓冲 RGBA16F）。
- [CURRENT-LIMITED] `zcsr_light.rgb` 头文件声明为 linear light 颜色，`a` 为逐光强度，允许 >1。
  `include/zcsr/light2d.h`。限制：进入光缓冲后仍走同一合成公式，
  不提供逐光 gamma 校正。
- [FROZEN] Emissive 语义：`lit = albedo_lin * (emissive + light + ambient)`——自发光先与光照相加，
  **再被 albedo 逐通道调制**，不是教科书式独立加性 `albedo*light + emissive`。
  `glrender_light2d_ext.c` deferred 与 bloom 路径：bloom 对 E 也做 9-tap 后放进同一括号。
- [PROPOSED] 独立加性自发光 `C = albedo_lin*(light+ambient) + emissive_lin`——未实现；结构边界。见 `LIGHT2D_MATH_MODEL.md` §4.4。
- [CURRENT-LIMITED] 法线贴图已有 `zcsr_gl_l2d_geo_nmap_face`（albedo + tangent-space
  法线，TBN 在 FS 内构建）；粗糙度/金属度/遮罩图仍未支持。
  `glrender_l2d_geo.c` `geo_nmap_*`。
- [FROZEN] 纹理存储格式由 `zcsr_gl_texture_create_ex` 显式选择：DISPLAY/SRGB →
  `GL_SRGB8_ALPHA8`（采样器解码），LINEAR → `GL_RGBA8`。路径 A 只接受
  `ZCSR_COLOR_SPACE_DISPLAY`；路径 B 可用 SRGB/LINEAR。默认
  `zcsr_gl_texture_create` 仍是 DISPLAY + alpha-capable，兼容既有调用。
  `glrender_core.c`、`gl_render.h`。
- [FROZEN] 场景光照参数由 `zcsr_light2d_scene_lighting` 承载（ambient RGB、exposure、
  global AO、sun）；默认值 `zcsr_light2d_scene_lighting_default`，合法性
  `zcsr_light2d_scene_lighting_is_valid`，ctx 读写 `zcsr_light2d_set_scene_lighting` /
  `zcsr_light2d_get_scene_lighting`。ambient_occlusion 只乘环境光，exposure 在 tonemap
  前相乘。它是宿主输入参数，不是环境契约所有者；环境契约唯一归四个 `zcsr_linear_env`。
  `modules/light2d_scene_lighting/light2d_scene_lighting.c`、`light2d.c` 合成 uniform。
- [FROZEN] 太阳是 scene lighting 的一等平行光，不占光槽；HIGH/ULTRA 消费，
  LOW/MEDIUM 明确忽略。平行光影长由 `dir_z` 推导，`cast_shadow=false` 关闭其掩码。
  `include/zcsr/light2d.h`、`light2d.c` `zcsr_l2d_draw_high`。

### 1.1 颜色域与传输公式

颜色域是**数据契约**，不是 shader 的运行时分支。每个入口在提交时确定域；
shader 不读取 `ZCSR_COLOR_SPACE_*`，也不按对象切换 γ/线性算法。

sRGB 解码（显示域 → 线性域，逐通道）：

\[
D(c)=
\begin{cases}
\dfrac{c}{12.92}, & c \le 0.04045 \\[4pt]
\left(\dfrac{c+0.055}{1.055}\right)^{2.4}, & c > 0.04045
\end{cases}
\]

sRGB 编码（线性域 → 显示域，逐通道）：

\[
E(l)=
\begin{cases}
12.92\,l, & l \le 0.0031308 \\[4pt]
1.055\,l^{1/2.4}-0.055, & l > 0.0031308
\end{cases}
\]

`zcsr_color_pipeline` 的 1D LUT 按 `LUT[i] = E(i/(N-1))` 生成（`N = 1024`），
采样时在相邻表项间线性插值；它是最终显示编码，不参与场景光照计算。

线性域合成：

\[
C_{lin} = A_{lin} \odot \left(E_{lin} + \sum L_{lin} + A_{ambient}\,o_{ao}\right)
\]

\[
C_{exp} = e\,C_{lin}
\]

\[
C_{mapped} = \frac{C_{exp}}{1 + C_{exp}}
\]

\[
C_{display} = E(C_{mapped})
\]

`A_lin`、`E_lin`、`L_lin`、`A_ambient` 都是线性域；`e` 是 exposure，`o_ao` 是
环境光遮蔽。乘法、加法、tonemap 都在线性域完成；只有最后的 `E` 在 present/readback
执行一次。

| 数据 | 域 | 转换点 |
|---|---|---|
| `ZCSR_COLOR_SPACE_DISPLAY` / `SRGB` 纹理 | 显示域存储 | 采样器硬件解码到线性 |
| `ZCSR_COLOR_SPACE_LINEAR` 纹理 | 线性 | 直通，不得再解码 |
| Path A instance/sprite/quad 的 `r,g,b` | 默认显示域乘子 | CPU 上传时固定 `D` 解码一次；`zcsr_gl_set_path_a_tint_linear(true)` 表示已是线性，直通；`a` 不参与颜色解码 |
| Light2D `geo_tex_face` 的 tint | 显示域乘子 | CPU 提交时固定 `D` 解码，FS 只乘线性 tint |
| Light2D `geo_tex_face_ex` + `ZCSR_L2D_TINT_LINEAR` | 线性 | CPU 直通，FS 不再解码 |
| Light2D flat albedo | 显示域常量 | CPU 在提交边界 `D` 解码，clamp 到 1.0 |
| `zcsr_light.rgb` | 线性光色 | 直通；`a` 是强度，不是颜色 |
| G0/G1/G2/G3、光累积缓冲 | 线性 | 不 encode |
| `frame_tex` | 线性 | present/readback 时 LUT `E` 一次 |

边界规则：

- shader 里允许出现的只有**固定域的固定转换**：可选效果（recolor/glow/emissive/rim）
  的 `D`、最终 LUT 的 `E`；tint 的显示/线性转换统一在 CPU 提交边界完成，不允许
  `if (is_srgb)`、`u_tint_display`、按对象选择 γ/线性的分支。
- 新增 tint/常量入口必须声明域；线性入口走 `_linear`/`ZCSR_L2D_TINT_LINEAR`，
  不得让调用方猜测。
- `ZCSR_COLOR_TIER_DIRECT_SRGB` 是编译期直写默认帧的装配档，不是运行时域分支，
  也不是第二套颜色公式；默认是 `LINEAR_HDR`。任何档位都不得在场景着色阶段
  对已解码的线性值再 encode。
- 域规则：`zcsr_gl_instance.r,g,b` 的头文件只写“modulation color
  0..1”，没有写域；本表明确它默认是显示域乘子，由 CPU 在提交边界解码一次。
  线性值通过 `zcsr_gl_set_path_a_tint_linear(true)` 声明，不能复用同一字段而不
  声明域。

---

## 2. 单位、坐标轴与相机

- [FROZEN] 世界系：X 东、Y 南、Z 上；地面 z=0。几何角点、G-buffer Position、光源、遮挡体同一世界系。
  `include/zcsr/camera_2d.h`、`camera_2_5d.h` 头文件；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] PPU = `px_per_unit`（像素/世界单位）；合法性要求 finite 且 > 0、视口 > 0。
  相机模块不做 [8, 1024] 缩放钳位；`set_zoom` 无缩放钳位。
  `modules/camera_2d/camera_2d.c`、`camera_2_5d.c` 的校验门卫。
- [FROZEN] 参数权威：2D 投影归 `zcsr_camera_2d`，2.5D 投影归 `zcsr_camera_2_5d`；
  `height_shear` k 只由 `zcsr_camera_2_5d` 持有。geo VS 从相机 View uniform 取
  中心/PPU/shear（2D k=0，2.5D k=height_shear），无硬编码剪切常量。投影公式实现
  归相机模块，载体不另写第二份；CPU forward 与 GLSL 片段取入生成产物（见
  `docs/PROJECTION_SOURCE_CONTRACT.md` §2）。投影生成器为
  `tools/gen_camera_projection.py`（见 `docs/PROJECTION_SOURCE_CONTRACT.md` §2）。
- [FROZEN] 投影公式：
  `sx = W/2 + (x−cx)·ppu`；2D 分支 `sy = H/2 + (y−cy)·ppu`，2.5D 分支
  `sy = H/2 + (y−cy−k·z)·ppu`。公式由相机模块各自的 `world_to_px` 实现；
  不保存第二份实现。
- [FROZEN] 屏幕坐标 y-down。相机头文件；VS 输出 `1.0 - sy/view_h*2.0`（`glrender_l2d_geo.c`）。
- [FROZEN] 逆变换：`zcsr_camera_2d_px_to_world` 恒为地面 z=0 反投影；
  `zcsr_camera_2_5d` 提供 `px_to_world_at_z`（已知高度 z）与 `px_to_world_ground`
  （地面 z=0）。灯高不来自鼠标，独立设置。`camera_2d.h` / `camera_2_5d.h`。
  已知高度 z 的通用逆变换公式见 `LIGHT2D_MATH_MODEL.md` §1.3。
- [FROZEN] 视口尺寸取调用时 GL viewport（渲染目标权威），不是相机 view 字段。
  `glrender_l2d_geo.c` 读 `GL_VIEWPORT` 后喂 u_view；`light2d.h` 相机头文件。
- [FROZEN] 相机活指针契约：`zcsr_light2d_set_camera_2d` / `set_camera_2_5d` 存指针
  不拷贝，宿主 struct 必须活到下次 setter 或 destroy。`light2d.h` 相机段。
- [FROZEN] UI/立即路径坐标 = 屏幕像素、左上原点，不过相机。`gl_render.h`（dst top-left origin）。
  `zcsr_gl_draw_text` 也是屏幕像素。
- [CURRENT-LIMITED] "Tile 尺寸"不是引擎概念；唯一参考量是 PPU。
  没有 Tilemap、没有 tile-pixels-per-unit 配置；无 tile 模块。
- [FROZEN] GL 精灵入口：`zcsr_sprite_draw` 带 `const zcsr_camera_2d*`（地面 height 0）；
  `zcsr_sprite_draw_at_height` 带 `const zcsr_camera_2_5d*` 与显式 `ground_z`。
  两者分别走 typed `world_to_px` / `world_to_px_size`。`sprite.h`、`sprite.c`。
- [UNSUPPORTED] 2D/2.5D 相机不提供相机旋转、透视或矩阵栈；3D 投影独立归
  `zcsr_camera_3d_ortho` / `zcsr_camera_3d_persp` 两个强类型相机。`zcsr_camera` /
  `zcsr_scene_camera` / `zcsr_camera3d` 不是类型；状态见 `docs/SPACE_CONTRACT.md`。

---

## 3. Pivot、锚点与变换

- [FROZEN] `zcsr_transform`：x/y = 世界位置 = 旋转中心；rotation 弧度逆时针；scale_x/scale_y 独立。
  `include/zcsr/transform.h`。
- [FROZEN] GL 精灵 pivot = **中心**：`dst.x = px - pw*0.5; dst.y = py - ph*0.5`。
  `sprite.c`（整纹理与图集子矩形）。transform 的 x/y 就是精灵中心。
- [FROZEN] 软件 sprite 路径 `zcsr_rectf` = 左上原点。`include/zcsr/sprite.h`。
  两条路径原点不同，不要混用。
- [FROZEN] Light2D geo 接口不收 pivot/局部原点——宿主自己把精灵局部坐标乘缩放旋转换成**世界角点**
  `corners_xyz[12]` 再提交。`gl_render_l2d_geo.h`；geo_face 直接吃世界角点（`glrender_l2d_geo.c`）。
- [FROZEN] 旋转：整纹理路径绕中心旋转；图集子矩形用
  `zcsr_gl_queue_atlas_sprite_rot`，与整纹理路径同一旋转语义。
  `sprite.c`、`glrender_sprite.c`。
- [FROZEN] 镜像/翻转：负 `scale_x/scale_y` 由 `zcsr_sprite_draw*` 转成显式
  `flip_x/flip_y`，渲染器只交换 UV，不向 GL 传负宽高；直接提交
  `zcsr_gl_sprite/atlas_sprite` 时负 dst.w/h 也按同规则归一化。
  `glrender_sprite.c` `zcsr_gl_normalize_sprite_rect`。
- [UNSUPPORTED] 父子变换 / 节点层级：transform 是扁平组件数组，无矩阵栈、无 ECS。
  `transform.h` "No manager, no ECS — callers own the arrays"。
- [UNSUPPORTED] 九宫格（9-slice）拉伸：无 nine/slice 相关约定；图集 region 只有单矩形 uv0/v0/u1/v1
  （`sprite.h`、`texture_atlas.h`），没有可拉伸边/中心区域字段。
- [PROPOSED] Sprite Pivot 边界：局部原点=transform.x/y（中心），脚底/左上角等锚点由宿主在
  提交角点前自己偏置；引擎不引入 pivot 枚举。理由：geo 接口只认世界角点，再加 pivot 字段会出现两处
  负责同一换算。

---

## 4. 几何与法线

- [FROZEN] 面 = 4 个世界角点（边界顺序），内部拆 (0,1,2)+(0,2,3) 两个三角形。
  `glrender_l2d_geo.c`（平色与纹理 idx）；头文件 `gl_render_l2d_geo.h`。
- [FROZEN] v1 只承诺简单凸平面四边形；非凸/曲面不是契约。`gl_render_l2d_geo.h`。
- [FROZEN] 一个面一个世界法线（整面常量），不做 per-vertex normal。`glrender_l2d_geo.c`。
- [FROZEN] Normal 写入编码 `enc = n*0.5+0.5`（z 分量有值）。
  平色 FS 与纹理 FS `glrender_l2d_geo.c`。
- [FROZEN] 光照解码只读 xy：`xy = enc.xy*2-1`；xy==(0,0) → 朝上 (0,0,1)；否则 `normalize(nx,ny,0)`。
  契约头文件 `gl_render_light2d_ext.h`；`LIGHT2D_MATH_MODEL.md` §2.3。
- [CURRENT-LIMITED] D2：Normal.z 写进 G2 但光照时被忽略。正确支持 = 朝上面 + 平面内轴对齐立面；
  斜面/曲面会按平面内投影算 N·L，方向错。`glrender_light2d_ext.h`；`LIGHT2D_PIPELINE_MAP.md` §5 D2 结论。
- [PROPOSED] 完整 3D 法线解码 `n = normalize(2*enc-1)`：G2 格式不用变（z 已写入）；边界：改 light FS 解码 + 放开 geo normal 校验。见 `LIGHT2D_MATH_MODEL.md` §2.3 末段。
- [CURRENT-LIMITED] 切线空间法线贴图：`zcsr_gl_l2d_geo_nmap_face` 走独立 nmap program，VS 声明
  a_pos/a_norm/a_tan/a_uv，FS 经 Gram-Schmidt 重正交化构造 TBN 基，把 tangent-space 法线扰动成世界
  法线写入 G2；albedo 在 unit 0、normal map 在 unit 1。法线贴图按纯数据处理，不做 sRGB 颜色管理；
  尚无 nmap `_ex` 显式域入口。
- [FROZEN] G-buffer Position = 世界 XYZ 直传 varying，禁止 `gl_FragCoord` 反推。
  `glrender_l2d_geo.c`；`LIGHT2D_INTEGRATION.md` §4。
- [FROZEN] 阴影遮挡几何与渲染几何完全分离：遮挡体走 `zcsr_light2d_add_occluder` 注册凸多边形 footprint+height，
  不从渲染面/纹理 alpha 自动生成。`light2d.h`；`gl_render_l2d_geo.h`。
- [CURRENT-LIMITED] ray 阴影路径消费 footprint+height（棱柱高度真实参与影子长度）；
  factor/distance/reverse/self_shadow 只被 2D 掩码路径消费，ray 路径硬 1.0。
  `light2d.h` ray_shadows 头文件；`LIGHT2D_PIPELINE_MAP.md` §7。

---

## 5. 顶点格式与渲染提交

- [FROZEN] Light2D 平色顶点：6 float/vert = pos3 + normal3，stride `6*sizeof(float)`，无索引缓冲。
  VBO 大小 `6*6*sizeof(float)`（`glrender_l2d_geo.c`）；attrib pointer 见同文件。
  每面一次 `glDrawArrays(GL_TRIANGLES,0,6)`。
- [FROZEN] Light2D 纹理顶点：8 float/vert = pos3 + normal3 + uv2，stride `8*sizeof(float)`。
  attrib 与 draw 见同文件。
- [FROZEN] Light2D 法线贴图顶点：11 float/vert = pos3 + normal3 + tangent3 + uv2，stride
  `11*sizeof(float)`。`glrender_l2d_geo.c`。
- [FROZEN] attribute location 固定：0=vec3 a_pos，1=vec3 a_norm；纹理程序 2=vec2 a_uv，
  法线贴图程序 2=vec3 a_tan、3=vec2 a_uv。
  `glrender_l2d_geo.c`（平色/纹理/nmap VS）。
- [FROZEN] Light2D geo 路径**无 per-vertex color**：颜色走 uniform u_albedo 或 u_tint（`glrender_l2d_geo.c`）。
- [FROZEN] 立即精灵路径顶点格式是另一套：x2 + uv2 + rgba4 + mode2（`glrender_core.c`），
  与 Light2D geo 不共享 VAO/VBO/attrib 布局。两条路径各自独立，不要在契约里强行统一。
- [FROZEN] 实例化顶点 `zcsr_gl_instance` = 39 float + uint32 tex + float z + bool has_alpha = 168 字节，
  tex/z/has_alpha 是 CPU-only 排序键。其中 `recolor` 为 `zcsr_color_transform`（hue、ramp、
  S/V、glow、emissive、rim 六组标量），零初始化时为默认行为。
  `include/zcsr/gl_render.h` 的 `zcsr_gl_instance`、`include/zcsr/color.h` 的 `zcsr_color_transform`。
- [FROZEN] Path A 实例的着色顺序固定为：原有 tint/mode（MULTIPLY/MIX/ADD）→ selective HSV hue
  remap → shared 1D ramp（按线性 luma，只对 hue 源族命中的像素加权；mode 1 只替换 OKLab a/b，
  保留源 L）→ chroma/value conditioning（S boost/floor、V gain/contrast，同样只对 hue 源族命中的像素加权）
  → additive glow → HDR emissive core → alpha-rim shell。
  hue/ramp/chroma/glow/emissive/rim 只在显式 amount>0 时参与；任一阶段开启都不得走
  multiply-only 快路径。`modules/glrender/glrender_instanced.c` 的实例 fragment shader。
- [FROZEN] ramp 有两种模式：mode 0 是整个 RGB 行替换（legacy）；mode 1 是材质遮罩的
  OKLab 色度梯度，只替换 a/b 并按 `ramp_luma` 可选混合 L。全 RGB 替换会覆盖图层明暗，
  不能用于“保留原画渐变”的材质。ramp 权重额外乘以 hue 命中权重，避免把非同色系的
  绿叶/茎一起洗成目标色；chroma/value 同样按命中权重混合。ramp 绑定是 `zcsr_gl_set_color_ramp`，
  必须是 Path A DISPLAY 纹理，`rows` 读取图集高度内的行。
  同上的 `apply_recolor` 与 `zcsr_gl_set_color_ramp`。
- [FROZEN] HDR 只在最终显示编码点收一次：Path A 的 emissive 允许写入 >1 的 RGBA16F，
  `zcsr_gl_frame_encode` 在采样颜色 LUT 前做 `max(0)` + 单次 HDR tonemap，
  不再在各 sprite shader 里 clamp。`glrender_core.c` 的 `display_encode`。
- [CURRENT-LIMITED] Light2D geo 路径 = 每面一次 draw call，无合并、无实例化、无跨面批处理。
  `glrender_l2d_geo.c` 每面独立 draw。
- [FROZEN] 立即精灵路径批处理：同纹理图集 sprite 合并成一次 draw；实例化路径按纹理 run 分组。
  `gl_render.h`（`zcsr_sort_instances`）。
- [UNSUPPORTED] Sprite/Instance 直接进 G-buffer——geo program 是单输出 MRT program，
  没有"立即精灵顺手写四附件"的入口。`LIGHT2D_INTEGRATION.md` §7；`glrender_l2d_geo.c` 只写 Light2D 四附件。
- [FROZEN] 批处理拆批规则（Light2D 侧）：换纹理 → 必须重新绑 unit0；换相机 uniform 在 `geo_begin_2d` / `geo_begin_2_5d` 一次性设好，
  期间不动。`glrender_l2d_geo.c`（每面绑纹理；begin 设各 program uniform）。

---

## 6. UV、图集与纹理采样

- [FROZEN] UV 原点：(u0,v0) = 子矩形**图像左上**，v 向图像底增长；角点 0 收 (u0,v0)。
  `gl_render_l2d_geo.h`；顶点打包 `glrender_l2d_geo.c`。
- [FROZEN] 不翻转 V。见 `LIGHT2D_INTEGRATION.md` §5、§8。
- [FROZEN] 图集打包 = CPU shelf-pack（next-fit decreasing height），图间留 1px gutter 防 bilinear bleed。
  `include/zcsr/texture_atlas.h`。
- [FROZEN] 图集 region = 归一化 uv0/v0/u1/v1（0,0,1,1 = 整张图）。
  `sprite.h`；`texture_atlas.h`。
- [UNSUPPORTED] 旋转图块（atlas 内 90° 旋转打包）：atlas 打包只做轴对齐 shelf placement，无旋转位。
  `texture_atlas.h` placement 只有 x/y/w/h。
- [FROZEN] 图集子矩形 + 旋转：`zcsr_gl_queue_atlas_sprite_rot(..., rotation, ..., flip_x, flip_y)`
  与整纹理 `zcsr_gl_submit` 同语义；`zcsr_gl_queue_atlas_sprite` 是 rotation=0、无 flip 的兼容包装。
- [FROZEN] 过滤：创建默认 NEAREST，`zcsr_gl_texture_filter` 可切 LINEAR。
  `glrender_core.c`（默认创建与 filter 接口）。
- [FROZEN] Wrap：全部 `GL_CLAMP_TO_EDGE`，无 REPEAT/MIRROR。
  `glrender_core.c`、`glrender_light2d_ext.c`。
- [CURRENT-LIMITED] mipmap：`zcsr_gl_texture_create_ex` 在 `tex_quality >= 2` 时生成
  mip 链并用 `GL_LINEAR_MIPMAP_LINEAR`；`zcsr_gl_texture_upload` 重传后会重建，
  生成失败则回退双线性而不是读取原有链。`zcsr_gl_texture_filter` 仍可显式切 NEAREST/LINEAR。
  `glrender_core.c` `zcsr_gl_generate_mips`。
- [UNKNOWN] 像素对齐（pixel snapping / 整数 PPU 对齐）：无 snap 约定；未纳入契约。
- [UNSUPPORTED] 九宫格多区域 UV：见 §3。
- [CURRENT-LIMITED] atlas padding 只有 1px gutter（打包期固定），不支持运行时可调 inset。
  `texture_atlas.h`。
- [UNSUPPORTED] 引擎不提供 `GL_TEXTURE_2D_ARRAY` / bindless / 多纹理数组采样路径。图集页（atlas page）
  是资产管线责任：同一页的所有 clip 共用一个 `zcsr_gl_texture`，`zcsr_gl_instance` 的 u0/v0/u1/v1
  直接指向页内子矩形；这样 `zcsr_gl_submit_sorted_runs` 只需一次共享状态设置，按 run 绑纹理并 draw。
  独立动画纹理减少 draw call 应在资产侧打成图集页；引擎不提供 texture array。

---

## 7. 纹理资源与数据图语义

- [FROZEN] 默认纹理上传 = 8-bit RGBA 源数据，DISPLAY 内部格式
  `GL_SRGB8_ALPHA8`，采样器解码；LINEAR 内部格式 `GL_RGBA8`，原样采样。
  需要显式色彩空间时使用 `zcsr_gl_texture_create_ex`，不能靠默认入口猜。
  **Path A 与 Path B 共享这套解码契约；区别只在提交模型和光照。**
  `glrender_core.c` `zcsr_gl_texture_create_ex` / `zcsr_gl_internal_format`。
- [CONTRACT] “0 堆”范围：引擎 renderer 状态、实例/顶点批、arena 都在调用方提供的固定缓冲区；
  `zcsr_arena_alloc_count` 只统计引擎 arena 的成功分配，不统计 libc malloc、GL 驱动或操作系统内部分配。
  需要严格拆 CPU/GPU 时用 `zcsr_gl_gpu_timer_begin/end/last_ms`（桌面 GL 3.3 Core 测量；Android 路径 GPU timer 未接入，返回 false）。
- [FROZEN] 全引擎颜色图处理：Path A 和 Path B 都写入 RGBA16F 线性帧；
  纹理在采样器完成唯一次解码（DISPLAY/SRGB 用 sRGB8 sampler，LINEAR 直通），
  DISPLAY tint/常量统一在 CPU 提交边界解码；可选效果按固定域在 shader 解码。
  最终由 `zcsr_gl_present/read_rgba` 的 LUT 一次编码。路径 A 的立即 Sprite/UI
  也遵守这条，不再直写显示域。
  上传入口用 `zcsr_gl_texture_create_ex` 显式区分 DISPLAY/SRGB/LINEAR；数据图
  （法线等）必须用 LINEAR，不能当颜色图。
  `zcsr_gl_texture_create_ex`、`glrender_core.c` `zcsr_gl_frame_encode`。
- [FROZEN] G-buffer 附件格式表：
  - G0 Albedo = `GL_RGBA16F`（线性写入，采样无隐式解码）
  - G1 Position = RGBA16F
  - G2 Normal = RGBA8
  - G3 Emissive = RGBA16F
  枚举同步在 `gl_render_light2d_ext.h`；实际创建在 `light2d.c` 的
  `zcsr_l2d_gbuffer_formats`。
- [FROZEN] 阴影掩码 = R8 单通道；光累积 = RGBA16F。`glrender_light2d_ext.c`。
- [FROZEN] 清屏值：Albedo/Emissive=0；Position=(0,0,65504,1) 远哨兵（空气不受光）；Normal=(0.5,0.5,0,1) 中性朝上。
  `glrender_light2d_ext.c`。
- [UNSUPPORTED] 普通纹理路径的浮点格式 / 压缩格式（BC/ETC/ASTC）：上传入口只接受 uint8 RGBA
  （`gl_render.h`）。
- [FROZEN] 纹理句柄所有权：宿主 `zcsr_gl_texture_create`/`destroy` 拥有；geo 调用期间只借绑 unit0，不持有。
  `gl_render_l2d_geo.h`；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] 无效句柄（0 或已销毁）→ `tex_face` 在任何 GL 调用前返回 false，无崩溃无副作用。
  `glrender_l2d_geo.c`（`zcsr_gl_find_tex` 返回 NULL/0 → false）。
- [RETIRED] CPU 侧 PNG 路径缓存 `zcsr_texture_cache` / `zcsr_texture_load` 与 `zcsr_texture` CPU 像素描述已移除；`include/zcsr/texture.h` 只保留纹理编码枚举 `zcsr_texture_color_space`（`ZCSR_COLOR_SPACE_DISPLAY`/`ZCSR_COLOR_SPACE_SRGB`/`ZCSR_COLOR_SPACE_LINEAR`），不提供按路径去重的缓存或 CPU 像素结构体。运行时纹理走 `zcsr_gl_texture` 句柄。
- [FROZEN] 子区域上传 `zcsr_gl_texture_upload_region`（公开头文件 `gl_render.h` 有声明）。实际 GL 状态行为（`glrender_sprite.c`）：
  上传前 `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)`、`GL_UNPACK_ROW_LENGTH = src_stride/4`；
  上传后把 `GL_UNPACK_ROW_LENGTH` 设回 0——**不保存、也不恢复调用前原值**；
  `GL_UNPACK_ALIGNMENT=1` 也不还原。`src_stride % 4 != 0` 或平台无 `GL_UNPACK_ROW_LENGTH` 时退化为
  逐行 `glTexSubImage2D`，不碰 ROW_LENGTH。调用方设置过的非零 ROW_LENGTH 或
  非 1 ALIGNMENT，本函数不恢复。
- [FROZEN] 线性数据纹理已有受支持入口：`zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)`
  上传为 `GL_RGBA8` 线性数据；`zcsr_gl_l2d_geo_nmap_face` 可按切线空间法线图提交到 G2。
  `gl_render.h` 的 `ZCSR_COLOR_SPACE_LINEAR`；`gl_render_l2d_geo.h` 的 `nmap_face`。
- [PROPOSED] 法线图之外的额外线性数据纹理（粗糙度/遮罩/分层材质）未定义独立
  G-buffer 通道或上传约定。

---

## 8. 深度、排序与透明混合

- [FROZEN] G-buffer 无深度附件；geo 阶段 `GL_DEPTH_TEST` 强制关闭。
  `glrender_l2d_geo.c`（disable 与恢复）；头文件 `gl_render_l2d_geo.h`。
- [FROZEN] geo 阶段 `GL_BLEND` 强制关闭——写 G-buffer 是覆盖写，不混合。
  `glrender_l2d_geo.c`。
- [FROZEN] geo 阶段 `GL_CULL_FACE` 关闭，绕序由宿主负责。
- [FROZEN] Painter's order 责任在宿主：远到近提交不穿插凸面。
  `gl_render_l2d_geo.h`。
- [FROZEN] 排序参考键 `q = height_shear*(y-cy) + z`，升序提交；`world_z` 单独不是通用深度。
  该键的唯一 CPU helper 是 `zcsr_camera_2_5d_sort_key`（`camera_2_5d` 模块），scene 提交路径直接调用它，不另写第二份排序公式。
  scene 路径先把 scene(x,y,z) 映射为 Light2D(x,z,y)：scene `y` 是高度、scene `z` 是地面轴，
  `zcsr_scene_build_lit_order` 用四角平均 q；`zcsr_scene_build_order` 的 Path A 键是四角
  平均相机眼距，降序提交。
  `gl_render_l2d_geo.h`；`scene_submit.c` 的 `scene_entity_lit_q` /
  `entity_camera_depth`。
- [FROZEN] alpha-cutout 唯一规则：`if (rgba.a < 0.5) discard;`（严格小于；作用于 texel*tint 乘积）。
  `glrender_l2d_geo.c`。阈值 0.5、比较符 `<`、先 discard 再写四附件——被丢片元对所有附件零写入。
- [UNSUPPORTED] Light2D G-buffer 路径的任意半透明混合 / 排序：cutout 之外没有半透明通道。
  `glrender_l2d_geo.c` blend 关；`LIGHT2D_INTEGRATION.md` §7。
- [FROZEN] 路径 A（立即精灵）有 straight alpha 混合：
  `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`，混合发生在 RGBA16F
  线性帧内，因此 50% 黑叠白得到线性 0.5、显示域约 188，而不是显示域的 128。
  `glrender_core.c` 初始化 blend + `zcsr_gl_frame_bind`。
- [FROZEN] 实例透明分类只看 instance 字段：alpha<1.0 或 mode=MIX/ADD 视为透明；**不读 GPU 纹理像素 alpha**。
  纹理带透明像素时宿主必须自己把实例标透明。`gl_render.h`。
- [FROZEN] 实例排序：opaque 按纹理 run 合并 draw；translucent 按 z 远到近（大 z=远=先画）。
  `gl_render.h`（`zcsr_sort_state`）。
- [UNSUPPORTED] Premultiplied alpha：混合公式是 straight `SRC_ALPHA, ONE_MINUS_SRC_ALPHA`，
  无 `ONE, ONE_MINUS_SRC1_ALPHA` 之类 premul 路径。`glrender_core.c`。
- [FROZEN] 光累积混合 = `GL_ONE, GL_ONE`（真加，即使 app 留了别的 equation 也强制 FUNC_ADD）。
  `glrender_light2d_ext.c`。
- [FROZEN] 阴影掩码混合 = `GL_MAX`。`glrender_light2d_ext.c`。
- [FROZEN] 渲染阶段固定顺序：
  begin_geometry → 宿主提交世界几何 → begin_lighting → add_light×N → end_lighting
  （合成到线性 frame）→ 宿主 HUD/路径 A 精灵（同一个线性 frame）→ flush →
  present/read_rgba（唯一一次 LUT encode）。
  `light2d.h`；`glrender_light2d_ext.c` `zcsr_gl_l2d_finalize_composite`；
  `glrender.c` `zcsr_gl_present`。
- [CURRENT-LIMITED] UI 没有独立层概念：HUD 就是 end_lighting 之后用路径 A
  在同一个线性帧上画的屏幕像素，最后统一 encode。`glrender_core.c`
  `zcsr_gl_frame_encode`。

---

## 9. 生命周期、状态与批处理

- [FROZEN] renderer 本体住在宿主 caller buffer 里（无堆），`zcsr_gl_create`/`zcsr_gl_destroy` 成对。
  buffer 大小由契约常量 `ZCSR_GL_RENDERER_BYTES`（16 MiB）给出；`glrender.c` 用
  `_Static_assert(sizeof(struct zcsr_gl_renderer) <= ZCSR_GL_RENDERER_BYTES)` 守住，
  renderer 再增长时在编译期失败，而不是运行时让 `zcsr_gl_create` 静默返回 NULL。
  `gl_render.h`。
- [FROZEN] G-buffer MRT 由 light2d ctx 拥有，resize 必须事务式：失败保留原目标可用。
  `light2d.h`；`gl_render_light2d_ext.h`。
- [CURRENT-LIMITED] resize/FBO 重建回退：接口承诺事务式；运行行为未保证。
- [FROZEN] geo program/VAO/VBO×6（2D / 2.5D × 平色 / 纹理 / 法线贴图）是 renderer 内部资源，首次 `geo_begin_2d` / `geo_begin_2_5d` 惰性创建，
  `zcsr_gl_core_destroy` 统一释放，宿主不创建不销毁。各套 VS 嵌入对应相机的生成 GLSL 宏（`ZCSR_GLSL_CAMERA_2D_PROJECTION` / `ZCSR_GLSL_CAMERA_2_5D_PROJECTION`）。
  `glrender_l2d_geo.c`（生成头、注册表、ensure 门卫、cleanup）；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] 惰性初始化要求 6 套 program（2D / 2.5D × 平色 / 纹理 / 法线贴图）同时成功，任一失败整组 cleanup 回滚、
  下次 begin 重试，杜绝"部分初始化后 tex_face 静默无渲染"。`glrender_l2d_geo.c`。
- [FROZEN] GL 状态保存/恢复精确配对：begin 存 program/VAO/ARRAY_BUFFER/blend/depth/cull/ACTIVE_TEXTURE/unit0 绑定，
  end 逐项还原。保存与恢复见 `glrender_l2d_geo.c`。
- [FROZEN] geo begin/end 不碰 FBO、不改 draw-buffer、不写 viewport（只读 viewport 喂 uniform）。
  `gl_render_l2d_geo.h`；`glrender_l2d_geo.c` 只读。
- [FROZEN] 失败语义：begin 惰性失败/嵌套 begin/相机参数非法 → 返回 false 且不置 active；
  非 active 时 face/tex_face/end 一律 false；顺序错误不破坏 GL 状态。
  `glrender_l2d_geo.c`（门卫与非 active false 分支）。
- [CURRENT-LIMITED] "只在 light2d geometry 阶段内调用 geo API" 是文档契约，**无机制强制**——
  错相位调用会画进当时绑定的任意 FBO。接入者自律。`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] 相机所有权：宿主栈/成员变量持有，活指针，生命周期须覆盖 ctx 使用期。
  `light2d.h`。
- [FROZEN] 遮挡体数据：宿主调用方缓冲持有，`add_occluder` 期间拷贝进 ctx 列表，
  `clear_occluders`/ctx destroy 释放。容量由 `zcsr_light2d_limits::max_occluders`
  与 `max_occluder_verts` 指定；没有引擎固定 64×16 上限。
  `light2d.h` 的 limits / create_ex。
- [FROZEN] 质量档位：LOW/MEDIUM 走 forward 叠加，HIGH/ULTRA 走 G-buffer deferred；
  档位只选算法路径和默认光/影缓冲分辨率，不改变调用方容量。
  `light2d.c` 的 `zcsr_l2d_quality_implemented` 与 `set_quality`。
- [FROZEN] 光容量由 `zcsr_light2d_limits::max_lights` 指定；多光 ADD 交换律无排序问题。
  `light2d.h` 的 limits / create_ex。
- [PROPOSED] Sprite/Tilemap 与 Light2D 的桥接应放在显式适配层（宿主或独立模块），
  不改写 geo/light2d 核心契约。

---

## 10. 跨模块交界（谁负责哪层换算，不许重复）

- 局部 → 世界：宿主/适配层负责（pivot/scale/rotate 全在这一层做完），提交世界角点。§3 FROZEN 条。
- 世界 → 屏幕：参数权威 = 对应强类型相机（`zcsr_camera_2d` / `zcsr_camera_2_5d`）；
  投影公式实现归相机模块，geo VS 只消费相机 View uniform；CPU forward 与 GLSL 片段
  生成产物、不另写第二份投影算术。归属见 `docs/PROJECTION_SOURCE_CONTRACT.md`。
- UV ↔ 翻转/图集：图集 region 是归一化子矩形，uv 直接交给 FS；翻转靠宿主改 uv 角点顺序，引擎不做。
  `gl_render_l2d_geo.c` 直接透传 uv_st。
- 法线空间：只在世界空间；局部→世界法线变换、切线空间都没有。§4。
- 颜色图/数据图 → G-buffer：geo FS 写四附件；数据图走独立入口，不混 G0 gamma 路径。§7。
- G-buffer → 光照 → 合成：light FS 采 G1/G2/Shadow 进光缓冲，deferred/bloom FS 采 G0/G3/光缓冲出窗口。
  `glrender_light2d_ext.c`。
- 世界几何 / 透明特效 / UI：世界几何走 G-buffer（路径 B）；透明特效与 UI 走路径 A 屏幕像素，
  **不自动混入 G-buffer**。§0、§8。
- 所有权：纹理=宿主；相机=宿主；遮挡体=宿主缓冲；geo 内部 program/VAO/VBO=renderer；G-buffer=ctx。
  §9 各条。

---

## 11. 最小支持基线

最小基线只允许依赖下列已支持项：

1. 强类型相机：2D 用 `zcsr_camera_2d`（center/ppu），2.5D 用 `zcsr_camera_2_5d`
   （center/ppu/height_shear），世界系 X 东 Y 南 Z 上、地面 z=0。
2. 平色凸四边形（`geo_face`）+ 纹理凸四边形（`geo_tex_face`）进 G-buffer，轴对齐法线。
3. 颜色语义：Path A/B 都写 RGBA16F 线性帧；纹理在采样器解码，tint/常量按域解码，
   最终 `present/read_rgba` 用 `zcsr_color_pipeline` LUT 一次编码；alpha-cutout <0.5。
4. 点光（高度/半径/decay/逐光强度）+ ray 阴影。
5. Painter's order：宿主按 q 键远到近提交，不穿插。
6. 固定渲染目标 1280×720；动态 resize 不做保证。
7. HUD/屏幕 UI/透明精灵走路径 A（straight alpha，屏幕像素），写入同一线性帧，
   不要求光照；最终与 Path B 一起 encode。

**不要依赖**（不支持或未保证，详见各节标签）：

- 平行光完整场景运行；2D 掩码阴影。
- 任意半透明混合进入 Light2D G-buffer。
- 斜面/曲面法线、法线贴图、切线空间。
- Sprite 实例直进 G-buffer、图集旋转、九宫格、mipmap、premultiplied alpha。
- 动态 resize / FBO 失败回退的实际行为。

扩展规则：Sprite/Tilemap/新材质格式一律**扩本契约**，由显式适配层接入，不改 Light2D 核心约定。

---

## 12. 状态标签

各节条目自带 `FROZEN` / `CURRENT-LIMITED` / `PROPOSED` / `UNSUPPORTED` / `UNKNOWN` 标注；状态以条目标注为准。

---

## 13. Light2D 着色器路径细则

本节定义 light FS 的实现细则。

- [FROZEN] 径向衰减按 env kind 分支：ENV_2D 用 2D 距离 `d2 = length(to_light.xy)`，
  ENV_2_5D 用 3D 距离 `dist = length(to_light)`；半径门卫 `r = dist / max(u_radius, 1e-4)`，
  衰减 `atten = pow(clamp(1−r, 0, 1), decay) / (dist + 1.0)`。`u_dist_scale`
  uniform 已移除；未知 env kind 不产生衰减（atten = 0），fail-closed。`u_radius` 为 0
  时不会除零。
- [FROZEN] dist=0 保护：`ldir = (tl < 1e-6) ? vec3(0,0,1) : to_light/tl`；
  法线零长保护 `n = (dot(n_raw,n_raw) < 1e-6) ? up : normalize(n_raw,0)`。
  两个除零点在 shader 内保护，不会出 NaN。
- [FROZEN] 法线解码口径：`n_raw = texture(u_Normal).xy * 2.0 - 1.0`。
  "xy=(0,0) 取朝上"指的是**解码后**的 n_raw=(0,0)，对应 G2 存储值 (0.5,0.5)（=清屏值）。
  不是存储值 (0,0)。
- [FROZEN] ray slab 测试完整式：d = P - L（光→片元方向）；逐轴 t_enter/t_exit 取 max/min，
  z slab 范围是 `[0, hgt]`（地面到遮挡顶，不是 `[L.z, L.z+H]`）；
  某轴 |d|<1e-6 时判 L 是否落在该轴 slab 内，不在则 `continue` 跳过该盒；
  相交判据 `t0 < t1`。t 初值窗口 `(1e-4, 1-1e-4)`。
- [FROZEN] ray 路径遮挡盒容量由调用方 `zcsr_light2d_limits::max_occluders` 决定：
  renderer 持有 RGBA32F 纹理，每盒 2 texel，shader 用 `u_BoxCount` 控制循环；
  上传时检查 `GL_MAX_TEXTURE_SIZE`，超限返回 false；shader 循环只受已上传
  `u_BoxCount` 限制，没有隐藏截断。
- [FROZEN] 2D 掩码 5-tap：`bias = vec2(1.5,1.5) / shadow_res`，中心 + 4 个对角偏移 ±bias 取 MAX
  不是 5-tap 网格，是中心+四角。- [FROZEN] 阴影可见性怎么进光：`o_light = u_color * (u_gain * atten * nl * (1.0 - shadow))`。
  ray 命中时 shadow=1；掩码路径 shadow=R8 采样值。`u_use_shadow=0` 时整段跳过，shadow=0。
- [FROZEN] 路径选择精确表：
  `u_parallel != 0` → 无衰减、to_light=-u_dir3、走掩码（5-tap）；
  点光 + `u_ray_shadows != 0` → slab 射线、不走 5-tap；
  点光 + `u_ray_shadows == 0` → 掩码 5-tap。
- [FROZEN] height_shear k 量纲：投影式 `sy = H/2 + (y-cy-k*z)*ppu`，k*z 与 y-cy 同量纲（世界 y 单位），
  所以 k 是**无量纲比值**（世界 y 单位 / 世界 z 单位），k*ppu 才是每世界 z 的屏幕像素位移。
  不是 PPU 单位、不是像素。`modules/camera_2_5d/camera_2_5d.c` 的 `height_shear` 字段与前向投影。
- [FROZEN] G-buffer UV 采样翻转：light FS 用 `gb_uv = (v.x/view.x, 1.0 - v.y/view.y)` 采样，
  因为屏幕 y-down 而 G-buffer 纹理顶行在 v=1。这条不影响宿主提交 UV，
  是引擎内部采样约定，§6 UV 条对宿主仍然成立。

仍保持 UNKNOWN 的：负 scale 镜像、pixel snapping（§3/§6）。

---

## 14. 渲染三层模型与 Sprite→G-buffer 适配接口

本节按"游戏能改什么 / 游戏不能改什么 / 游戏自己要做什么"分三层。

### 14.1 三层定义

- **CORE（定死，游戏不可改）**：跨模块共同规则。默认 2.5D space 内换个值可以，换公式不行；换 space 必须走 `docs/SPACE_CONTRACT.md` 的 bundle，不得静默替换。
- **MODULE-CFG（游戏可调旋钮）**：公开 API 已暴露的参数。改值不改规则。
- **ADAPTER（宿主自己负责）**：把游戏对象换算成引擎认识的数据。引擎不替你做这步。

### 14.2 CORE 冻结清单（游戏不可改）

1. 默认 2.5D space 的唯一投影公式：X 东/Y 南/Z 上、`zcsr_camera_2_5d` 活指针、PPU、
   height_shear、viewport 取 GL viewport；2D 路径对应 `zcsr_camera_2d`。§2。此条
   冻结的是 **默认 2.5D 渲染路径**；alternate space 必须作为 bundle 携带自己的 GPU
   carrier id（不携带 shader 文本）与 `depth / depth_sort / clip`，宿主不满足时
   fail-closed，不得复用本公式静默降级。各 space 的边界见 `docs/SPACE_CONTRACT.md`。
2. G-buffer 四附件布局：G0 RGBA16F 线性 albedo / G1 RGBA16F 世界XYZ /
   G2 RGBA8 编码法线 / G3 RGBA16F emissive + 清屏值。§7。
3. 帧序与 GL 状态配对：begin_geometry→geo→begin_lighting→add_light→end_lighting→HUD；
   geo begin/end 精确保存恢复。§9。
4. 路径 A/B 边界：Path A 屏幕像素 straight-alpha 不受光，Path B 世界几何进 G-buffer 受光；
   两者都写同一个 RGBA16F 线性帧，但提交模型不互通。§0、§8。
5. 全帧颜色语义：Path A/B 都只写线性值；纹理采样器解码，tint/常量在 CPU 提交边界
   按域解码（线性入口直通）；`present/read_rgba` 通过 `zcsr_color_pipeline` 的 LUT
   一次 encode。Light2D composite FS 不再单独 encode。§1。

### 14.3 MODULE-CFG 旋钮（值来自既有 API）

- 相机：2D `zcsr_camera_2d`（center_x/center_y、px_per_unit）；2.5D `zcsr_camera_2_5d`
  （center_x/center_y、px_per_unit、height_shear / pitch）。合法性要求 finite 且 > 0；
  无 [8,1024] 缩放钳位。`camera_2d.h`、`camera_2_5d.h`。
- 光：x/y/height/radius/decay/r/g/b/a、type(POINT/PARALLEL)、dir_xyz。`light2d.h`。
- 阴影/质量：shadows/normals/gain/light_scale_pct/bloom/ray_shadows。`light2d.h`。
- 纹理：`zcsr_gl_texture_filter` 切 NEAREST/LINEAR。`gl_render.h`。
- tint：`geo_tex_face` 的 tint_rgba（显示域乘，CPU 解码）；`_ex` 的
  `ZCSR_L2D_TINT_LINEAR` 表示线性直通。`gl_render_l2d_geo.h`。
- Path A tint 域：`zcsr_gl_set_path_a_tint_linear(r, bool)`，默认 false（display
  sRGB，CPU 解码），true 表示调用方已给线性值。`gl_render.h`。
- 遮挡体：add/clear_occluder；容量由调用方 limits 指定；ray 模式覆盖全部已注册
  遮挡体，上传/纹理容量由 `zcsr_gl_l2d_set_ray_boxes` 报告。§13。
- 注意：上述旋钮里 PARALLEL、ray 阴影、2D 掩码、resize 不构成完整运行保证（§11）。

### 14.4 ADAPTER：Sprite→G-buffer 适配接口（只定义契约）

输入（全部用既有类型，不新造结构）：
- `zcsr_transform t`：x/y 世界位置、rotation 弧度、scale_x/scale_y。`transform.h`。
- `zcsr_sprite_asset a`：tex、u0/v0/u1/v1、w/h（**世界单位 @scale=1**）。`sprite.h`。
- `tint_rgba[4]`：显示域乘子。
- `ground_z`：精灵平面离地高度（世界单位）。**该值由游戏侧传入，不应硬编码为 0**。

尺寸：
```
half_w = a.w * t.scale_x * 0.5
half_h = a.h * t.scale_y * 0.5
```
单位=世界单位。不读纹理像素宽高做尺寸——尺寸只能来自 asset.w/h × scale。

Pivot：中心。t.x/t.y 就是精灵中心，不引入 pivot 枚举。

局部→世界四角（唯一实现口径）：
```
局部四点（绕原点）：
  L0 = (-half_w, -half_h)
  L1 = ( half_w, -half_h)
  L2 = ( half_w,  half_h)
  L3 = (-half_w,  half_h)
旋转 c=cos(t.rotation), s=sin(t.rotation)：
  R(x,y) = (x*c - y*s, x*s + y*c)
世界角点（corners_xyz[12]，顺序 L0,L1,L2,L3）：
  P0 = (R(L0).x + t.x, R(L0).y + t.y, ground_z)
  P1 = (R(L1).x + t.x, R(L1).y + t.y, ground_z)
  P2 = (R(L2).x + t.x, R(L2).y + t.y, ground_z)
  P3 = (R(L3).x + t.x, R(L3).y + t.y, ground_z)
```
拆三角 (0,1,2)+(0,2,3)，正好对上 `geo_tex_face` 边界序。`glrender_l2d_geo.h`。

UV 透传（按角点顺序，不翻转）：
```
uv_st[8] = (a.u0,a.v0), (a.u1,a.v0), (a.u1,a.v1), (a.u0,a.v1)
```

法线：无 normal map 时地面/水平精灵统一 `(0,0,1)`；立面/斜面可通过
`zcsr_gl_l2d_geo_nmap_face` 提交切线空间法线，逐材质额外 normal 覆盖层仍在 §14.5。

提交：
- 受光精灵（常量法线）→ `zcsr_gl_l2d_geo_tex_face(r, a.tex, corners_xyz, uv_st, tint, (0,0,1), emissive)`。
- 受光精灵（法线图）→ `zcsr_gl_l2d_geo_nmap_face(...)`，输入切线空间法线图。
- HUD、屏幕 UI、不透明背景 → 继续走路径 A（`zcsr_sprite_draw`/`zcsr_gl_submit`），不进 G-buffer。
- 透明特效（半透明叠加）→ 路径 A；路径 B 不支持半透明。§8。
- 排序：受光精灵之间仍由宿主按 q 键远到近提交（§8）。

### 14.5 扩展槽位（不改 CORE）

这些位置保留为结构边界，未实现；在 ADAPTER 层扩展，不动 §14.2 的 CORE：

- normal 覆盖：基础法线图已由 `zcsr_gl_l2d_geo_nmap_face` 支持（见 §1）；本槽位
  仅指逐材质额外 normal 覆盖层，未定（PROPOSED）。
- emissive 材质参数：除 uniform emissive 外的逐精灵发光（PROPOSED，G3 是逐 draw uniform）。
- tint 模式：MIX/ADD 闪烁（路径 A 已有 `zcsr_color_mode`，路径 B 未接；PROPOSED）。
- 纹理样式扩展：normal map 已存在；遮罩图/粗糙度图等额外数据纹理仍走独立上传入口，
  不混 G0 gamma 路径（§7）。
- ground_z 非 0 悬浮精灵：接口已留，几何上和贴地等价，不需要特殊处理。

**不开放的扩展**：tilemap、动画帧、九宫格、图集旋转、premultiplied alpha、
Sprite 实例化直进 G-buffer。这些保持 UNSUPPORTED（§1-§9），不在本接口预留槽位。

---

## 15. 自定义扩展边界

游戏层可通过下列接口定制引擎行为。原则：核心稳定，扩展按需；既有接口优先；回调必须定义调用时机、
资源所有权、失败处理和 GL 状态恢复责任，否则不进公共 API。

### 15.1 游戏层可做的自定义（SUPPORTED）

- 纹理：host 自己 `zcsr_gl_texture_create` 创建/上传/销毁，引擎只持有句柄。
- 几何：`geo_face` / `geo_tex_face` / `geo_nmap_face` 提交任意世界空间凸四边形。
- 光照：每盏光的位置/半径/decay/颜色/高度独立填，类型 POINT/PARALLEL；SPOT 在 Tier 0 已关闭，validator 与 `zcsr_light2d_add_light` 都 fail-closed 拒绝。
- 质量：`zcsr_light2d_set_options` 独立开关 shadows/normals/ray_shadows/bloom/gain/scale_pct。
- 相机：`zcsr_camera_2d_init` / `set_viewport` / `set_zoom` / `move_to` /
  `view_make`；`zcsr_camera_2_5d_init` / `set_viewport` / `move_to` /
  `set_pitch_deg` / `get_pitch_deg` / `view_make`。
- 后处理：`zcsr_gl_l2d_set_post_process_hook` 注册全屏回调（见 15.2-1）。
- Sprite 进 G-buffer：`zcsr_sprite_draw_lit`（§14.4）。
- HUD/透明：路径 A `zcsr_sprite_draw` / `zcsr_gl_submit`。
- 资源组织：文件/图集/包加载完全在引擎外，引擎不关心数据从哪来。

### 15.2 四个候选扩展点的状态

**1. 自定义后处理 hook（CRT/色偏/扫描线）—— SUPPORTED**
- 接口：`zcsr_gl_l2d_set_post_process_hook(ctx, callback, userdata)`。
- 合成先写进引擎拥有的合成 FBO（`l2d_comp_tex`，GL_RGBA16F 线性），再写
  统一线性帧；不再直写默认 framebuffer 0。回调触发时该纹理绑在 unit 9，
  回调从它采样做全屏效果，输出写回线性帧。
- 责任边界：
  - 调用时机：合成完成、写线性帧之前，每帧至多一次。
  - 资源所有权：合成纹理由引擎创建/持有/销毁，回调不得删除或重分配。
  - 输出目标：回调负责把线性结果写回当前绑定的线性帧；不得做 display encode。
  - GL 状态：回调可改 shader/纹理单元/framebuffer，返回后引擎不依赖其状态；
    回调必须自己保证输出已写入线性帧。
  - 失败处理：回调返回 false 或未注册时，引擎用 blit program 直复制原始线性合成。
  - 线程：仅在渲染线程、GL current 时调用，不可重入。
- 限制：合成纹理是线性 RGBA16F，保留 HDR；最终显示编码由 present/read_rgba
  统一执行。视口尺寸随引擎 viewport，window resize 由引擎重建。

**2. 自定义光类型（spot/area light）—— SPOT 已关闭，其余 PROPOSED**
- Light2D Tier 0 仅支持 POINT / PARALLEL；`ZCSR_LIGHT_SPOT` 已从公共枚举与 `zcsr_light`
  删除，不再有 `inner_angle/outer_angle` 或 shader 锥角分支。`zcsr_light2d_add_light`
  对未知/已关闭类型 fail-closed 返回 false；`allow_spot` 仅作为恒 false 的 ABI/JSON
  往返字段保留，不重新打开 SPOT。
- 未支持（spot 重开、area/圆柱光等）：PROPOSED，不预留高位枚举，不加 custom_light_cb。
  新光类型若需要不同 shader/阴影算法，须另行定义数据结构与 pass 后按最小扩展新增。
  能由既有 POINT/PARALLEL 光组合表达的，游戏层自己组合。

**3. 自定义几何（法线贴图 quad）—— SUPPORTED**
- 接口：`zcsr_gl_l2d_geo_nmap_face`（albedo + normal 两张纹理 + 面法线 + 切线）。
- 顶点格式 11 float：pos3 + normal3 + tangent3 + uv2，独立 program/VAO/VBO，
  `geo_face` / `geo_tex_face` 行为完全不变。
- FS 对 tangent 做 Gram-Schmidt 重新正交化，构建 TBN，把切线空间法线
  （`tex*2-1`）变换到世界空间写 G2。
- 切线约定：调用方给的 `tangent_xyz` 是单位世界向量，与法线贴图 +U 方向对齐。
- 法线贴图是数据纹理不是颜色：按普通 GL_RGBA 创建、shader 原样采样，
  不走 sRGB 解码。alpha cutout 规则与 `geo_tex_face` 相同（<0.5 discard）。

**4. 资源加载回调（zip/网络流纹理）—— UNSUPPORTED（不进 Light2D API）**
- 原因：文件/zip/网络读取是资源层职责，不是渲染器职责。
  游戏层读文件→解码成像素→调既有 `zcsr_gl_texture_create`，这条路可用。
- 统一资源流须在资源层定义 Reader/Stream 契约，
  不为 Light2D 单独做混合入口。

### 15.3 明确不做的边界

- 脚本语言运行时（Lua/Woolang）
- 材质节点编辑器
- 通用插件注册/动态加载
- 原生后端（D3D12 / Vulkan / Metal）：均为契约层预留槽位，本树无适配器代码；GL/GLES 是已实现基线
- 自定义 shader 图
- 空函数指针占位

## 16. UI / 文字 / HUD 的渲染归属

- UI、文字、HUD 永远走路径 A immediate forward batch（zcsr_gl_fill_rect /
  zcsr_gl_draw_text），由宿主在 light2d 合成到
  统一线性帧之后提交，最后统一 flush + present/read_rgba（一次 encode）。
- 禁止把 UI / 文字 / HUD 提交进 light2d 的 G-buffer（G0/G1/G2/G3）或光照 pass。
  它们不参与延迟光照，也不该被光线调制。
- 重开销项（ray_shadows、bloom、light_scale_pct=100、高 gain）只挂在 HIGH / ULTRA
  档；LOW 档默认全关、走高性能路径。切档时这些项随之开关，不是永久开。
- 文本默认走内置 8x8 bitmap font；绑定 TTF atlas（`zcsr_gl_set_font_atlas`，
  atlas 入口 `zcsr_font_draw_text`）后，`zcsr_gl_draw_text` 改走 atlas 字形。UI v2
  后端在绘制期直接调 `zcsr_gl_draw_text`；未绑定 atlas 时回退内置 bitmap font，
  不依赖独立的 UI 后端字体注入。

## 17. 尚未合并的结构边界

以下是明确不做假统一的结构边界：

- **相机类型不互相冒充**：四个独立强类型相机 `zcsr_camera_2d`、
  `zcsr_camera_2_5d`、`zcsr_camera_3d_ortho`、`zcsr_camera_3d_persp` 各自成立，
  各自有完整计算过程与自己的 View，分别对应自己的封闭 env（见
  `CAMERA_ARCHITECTURE.md` §1、§3、§5）。没有隐式转换；混用必须由调用方显式
  换算并写清轴映射。路径 B 的几何入口按类型接收指针：`zcsr_gl_l2d_geo_begin_2d`
  只接受 `const zcsr_camera_2d*`，`zcsr_gl_l2d_geo_begin_2_5d` 只接受
  `const zcsr_camera_2_5d*`。`zcsr_camera` / `zcsr_scene_camera` /
  `zcsr_camera3d` 不是类型。
- **Pivot 仍按各自路径定义**：屏幕 sprite 以矩形中心为锚点；scene entity 用
  `pivot_x/pivot_y`；实例路径用中心 + 宽高；L2D face 用显式四角。跨路径迁移
  必须重算锚点，不能假设同一个 pivot 语义。
- **路径 B 没有 lit instancing**：`geo_tex_face*` 是一面一次提交，没有跨面
  batch。大量受光实体的实例化 lit batch 未提供；不能直接拿路径 A 的实例
  数量去压路径 B。
- **存在统一入口但不自动选路径**：`zcsr_scene_submit` 是 scene 的唯一统一提交入口，
  调用方必须显式选择 `ZCSR_SCENE_SUBMIT_DISPLAY` 或 `ZCSR_SCENE_SUBMIT_LIT`。
  DISPLAY 复用 `scene_render` 的矩形/四角桥；LIT 复用 `zcsr_gl_l2d_geo_*`，并按
  §8 的 q 键远到近提交。没有“自动根据 scene 内容选路径”的隐式行为，也不能用
  `scene_render` 的桥冒充 LIT 提交。
- **路径 A 不做自动 alpha 排序**：`zcsr_gl_submit` 是 painter order；需要
  透明排序时用 `zcsr_gl_instance` + `has_alpha` + `zcsr_sort_state`。
- **Light2D 只有 1D per-channel LUT + per-face 3x3 矩阵**：没有全局 3D LUT；
  per-object 色彩分级用 `zcsr_gl_l2d_geo_tex_face_ex` 的矩阵入口。
