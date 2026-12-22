# RENDER2D_CONTRACT.md — 2D rendering base contract

基线：GPU-only 运行时，保留 CPU backendinterface位。
本文规定 **2D 渲染通道、color space与 G-buffer 的contract**；projection space 的分类、bundle 和实现状态见 `docs/SPACE_CONTRACT.md`。与 `LIGHT2D_INTEGRATION.md`、`LIGHT2D_MATH_MODEL.md`、`LIGHT2D_PIPELINE_MAP.md` 交叉引用。

status labels（每条必须挂一个）：

- FROZEN：已有实现与公开承诺一致，改它要动基线，不许顺手改。
- CONTRACT：公开interface/文档承诺。
- CURRENT：已实现行为；未冻结为不可改的跨module承诺。
- CURRENT-LIMITED：行为明确但能力有限，限制写在同一条里。
- PROPOSED：未实现的目标规范；结构boundary。
- RETIRED：已移除；仅解释已移除的名称，不得当作可用 API。
- UNSUPPORTED：明确不支持。
- UNKNOWN：结构boundary未判定。


---

## 0. Two render paths coexist (read this before the following sections)

两条互不相同的 2D render submission pipeline并存，共享同一个线性工作空间：

- Path A — immediate sprite/UI pipeline：`modules/glrender/glrender_core.c` + `glrender_sprite.c` + `glrender_instanced.c`。
  屏幕像素空间，左上原点 dst rect（`include/zcsr/gl_render.h`）。texture在采样器
  decode到线性；主 tint 在 CPU 提交boundary按域decode（`zcsr_gl_set_path_a_tint_linear`
  声明调用方已给线性值），可选 recolor/glow/emissive 按各自固定域在 shader decode；
  shader 没有按对象选择 γ/线性的分支。按 painter order 写入 **RGBA16F 线性帧目标**，
  再按 straight-alpha 在线性域混合。**不进 Light2D G-buffer，不受lighting。**
- Path B — Light2D deferred lighting pipeline：`modules/glrender/glrender_l2d_geo.c` + `modules/light2d/light2d.c`
  + `glrender_light2d_ext.c`。世界空间凸四边形进 MRT G-buffer，blend/depth 全关，
  painter's order。composite result先写线性 composite（RGBA16F），再写同一个线性帧目标。

- [FROZEN] **LINEAR_HDR 统一线性工作空间**：Path A 和 Path B 都写入
  `zcsr_gl_renderer.frame_tex`（RGBA16F 线性）；`zcsr_gl_present` / `zcsr_gl_read_rgba`
  通过 `zcsr_color_pipeline` LUT 只encode一次到显示域。任何 LINEAR_HDR pipeline都不再直写默认
  framebuffer，也不在composite FS 里各自 encode。`DIRECT_SRGB` 是独立的编译期直写装配档，
  不满足本线性帧contract，不属于default/release pipeline，也不是第二套场景颜色公式。
  `glrender_core.c` `zcsr_gl_frame_bind/encode`、`glrender.c`
  `zcsr_gl_present/read_rgba`、`glrender_light2d_ext.c` composite 输出
  `vec4(mapped,1.0)`、`render_tier.h` 的 `DIRECT_SRGB`。
- [CURRENT-LIMITED] 统一线性帧要求设备能创建 `RGBA16F` 颜色附件；不满足时
  `zcsr_gl_create` 直接失败，不退回显示域直写。1.0 的最低 GPU contract因此包含
  float color buffer。
- [FROZEN] backend选择interface：`zcsr_render_backend_available(GPU)` 为 true，
  `zcsr_render_backend_available(CPU)` 为 false；
  `zcsr_gl_create_with_backend(..., CPU)` 返回 NULL 并输出诊断。
  1.0 只有 GPU 一个可用运行时；CPU 只是同名interface位，不做第二套软件光栅器。
  两者若都存在，也必须共用同一个 RGBA16F 线性帧和同一次最终 LUT encode。
  `gl_render.h` 的 `zcsr_render_backend`；`glrender.c`
  `zcsr_gl_create_with_backend`。

`modules/sprite/sprite.c` 的 `zcsr_sprite_draw` 是个桥：用 `const zcsr_camera_2d*`
把世界 (x,y) 经 typed `world_to_px` / `world_to_px_size` 投成屏幕像素后喂Path A；
`zcsr_sprite_draw_at_height` 用 `const zcsr_camera_2_5d*` 提交带高度精灵。所以**Path A
精灵画在composite result之上，不受点lighting射**。需要被lighting的精灵，
必须走Path B 的 `geo_tex_face`（或 `zcsr_sprite_draw_lit`）显式提交世界角点，不能指望
Path A 自动进 G-buffer。

---

## 1. Color space and material semantics

- [FROZEN] 默认texture上传 = `GL_SRGB8_ALPHA8`（`ZCSR_COLOR_SPACE_DISPLAY`），
  采样器硬件decode到线性；shader 不再对 DISPLAY texel 二次decode。需要线性数据时用
  `zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)` 上传为 `GL_RGBA8`；
  `ZCSR_COLOR_SPACE_SRGB` 同样使用 sRGB8 存储。
  `glrender_core.c` 的 `zcsr_gl_texture_create_ex` / `zcsr_gl_internal_format`。
- [CURRENT] renderer固定texture池为 256 个槽（`ZCSR_GL_MAX_TEXTURES`），texture handle→槽索引
  是 512 槽开放寻址表。池满时 `zcsr_gl_texture_create_ex` 返回 0；调用方必须显式处理上传失败。
  `glrender_internal.h`、`glrender_core.c`。
- [FROZEN] Light2D Path B 的 Albedo 线性化点 = 几何提交boundary：flat/tex 的
  display tint 由 CPU 在提交boundarydecode成线性；DISPLAY/SRGB texture由采样器硬件decode；
  LINEAR 数据不decode；`geo_tex_face_ex(..., ZCSR_L2D_TINT_LINEAR, ...)` 表示调用方
  已给线性 tint，CPU 原样上传；G0 是 `GL_RGBA16F` 线性附件，FS 只做线性
  `texel * tint`，没有 `u_tint_display` 分支。
  `glrender_l2d_geo.c` 的 `geo_linearize_tint` / `geo_fs` / `geo_tex_fs`。
- [FROZEN] 全帧输出encode = `zcsr_gl_present/read_rgba` 采样
  `zcsr_color_pipeline` 生成的 LUT，一次写显示域 RGBA8；采样 LUT 前先对 RGBA16F 做一次
  HDR tonemap（`m<=1` 时不改，`m>1` 时按最大通道归一压缩），再 encode。Light2D composite FS
  只输出线性结果 `vec4(mapped,1.0)`，不再自己 encode。
  `glrender_core.c` `zcsr_gl_frame_encode`、`glrender_light2d_ext.c`
  `zcsr_l2d_make_deferred_program` / `zcsr_l2d_make_bloom_program`。
- [FROZEN] Path B 的 tint 默认是显示域乘子（`zcsr_gl_l2d_geo_tex_face`），CPU
  在提交boundarydecode后上传；线性 tint 用
  `zcsr_gl_l2d_geo_tex_face_ex(..., ZCSR_L2D_TINT_LINEAR, ...)` 配 LINEAR 源texture。
  两种入口在 FS 里都是 `texel * tint`，没有显示/线性 uniform 分支。
  新增的可选 per-object 3x3 矩阵也在该 extended 入口，按行主序传入，在线性域应用。
  `glrender_l2d_geo.c` `geo_tex_fs` / `geo_tex_face_impl`。
- [FROZEN] flat albedo 仍按显示域常量接收，由 CPU 在提交boundarydecode；G0 支持 >1，
  但显示域输入decode后被 clamp 到 1.0。3x3 矩阵输出可超过 1 并由 RGBA16F 保留。
  G0 = `GL_RGBA16F`（`light2d.c` 的 `zcsr_l2d_gbuffer_formats`）；
  头文件 `gl_render_l2d_geo.h` 的 face 语义。
- [FROZEN] HDR>1 在 RGBA16F 附件上保留：G0 Albedo、G1 Position、G3 Emissive、
  光累积缓冲。
  `glrender_light2d_ext.c`（G1/G3 与光缓冲 RGBA16F）。
- [CURRENT-LIMITED] `zcsr_light.rgb` 头文件声明为 linear light 颜色，`a` 为逐光强度，允许 >1。
  `include/zcsr/light2d.h`。限制：进入光缓冲后仍走同一composite公式，
  不提供逐光 gamma 校正。
- [FROZEN] Emissive 语义：`lit = albedo_lin * (emissive + light + ambient)`——自发光先与lighting相加，
  **再被 albedo 逐通道调制**，不是教科书式独立加性 `albedo*light + emissive`。
  `glrender_light2d_ext.c` deferred 与 bloom pass：bloom 对 E 也做 9-tap 后放进同一括号。
- [PROPOSED] 独立加性自发光 `C = albedo_lin*(light+ambient) + emissive_lin`——未实现；结构boundary。见 `LIGHT2D_MATH_MODEL.md` §4.4。
- [CURRENT-LIMITED] normal map已有 `zcsr_gl_l2d_geo_nmap_face`（albedo + tangent-space
  normal，TBN 在 FS 内构建）；粗糙度/金属度/mask图仍未支持。
  `glrender_l2d_geo.c` `geo_nmap_*`。
- [FROZEN] texture存储格式由 `zcsr_gl_texture_create_ex` 显式选择：DISPLAY/SRGB →
  `GL_SRGB8_ALPHA8`（采样器decode），LINEAR → `GL_RGBA8`。Path A 只接受
  `ZCSR_COLOR_SPACE_DISPLAY`；Path B 可用 SRGB/LINEAR。默认
  `zcsr_gl_texture_create` 仍是 DISPLAY + alpha-capable，兼容既有调用。
  `glrender_core.c`、`gl_render.h`。
- [FROZEN] scene lighting parameters由 `zcsr_light2d_scene_lighting` 承载（ambient RGB、exposure、
  global AO、sun）；默认值 `zcsr_light2d_scene_lighting_default`，合法性
  `zcsr_light2d_scene_lighting_is_valid`，ctx 读写 `zcsr_light2d_set_scene_lighting` /
  `zcsr_light2d_get_scene_lighting`。ambient_occlusion 只乘ambient，exposure 在 tonemap
  前相乘。它是host输入参数，不是render environment contract所有者；render environment contract唯一归四个 `zcsr_linear_env`。
  `modules/light2d_scene_lighting/light2d_scene_lighting.c`、`light2d.c` composite uniform。
- [FROZEN] 太阳是 scene lighting 的一等parallel light，不占light slot；HIGH/ULTRA 消费，
  LOW/MEDIUM 明确忽略。parallel light影长由 `dir_z` 推导，`cast_shadow=false` 关闭其mask。
  `include/zcsr/light2d.h`、`light2d.c` `zcsr_l2d_draw_high`。

### 1.1 Color domain and transfer formula

color domain是**数据contract**，不是 shader 的运行时分支。每个入口在提交时确定域；
shader 不读取 `ZCSR_COLOR_SPACE_*`，也不按对象切换 γ/线性algorithm。

sRGB decode（显示域 → 线性域，逐通道）：

\[
D(c)=
\begin{cases}
\dfrac{c}{12.92}, & c \le 0.04045 \\[4pt]
\left(\dfrac{c+0.055}{1.055}\right)^{2.4}, & c > 0.04045
\end{cases}
\]

sRGB encode（线性域 → 显示域，逐通道）：

\[
E(l)=
\begin{cases}
12.92\,l, & l \le 0.0031308 \\[4pt]
1.055\,l^{1/2.4}-0.055, & l > 0.0031308
\end{cases}
\]

`zcsr_color_pipeline` 的 1D LUT 按 `LUT[i] = E(i/(N-1))` 生成（`N = 1024`），
采样时在相邻表项间线性插值；它是最终显示encode，不参与场景lighting calculation。

线性域composite：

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
ambient occlusion。乘法、加法、tonemap 都在线性域完成；只有最后的 `E` 在 present/readback
执行一次。

| 数据 | 域 | 转换点 |
|---|---|---|
| `ZCSR_COLOR_SPACE_DISPLAY` / `SRGB` texture | 显示域存储 | 采样器硬件decode到线性 |
| `ZCSR_COLOR_SPACE_LINEAR` texture | 线性 | passthrough，不得再decode |
| Path A instance/sprite/quad 的 `r,g,b` | 默认显示域乘子 | CPU 上传时固定 `D` decode一次；`zcsr_gl_set_path_a_tint_linear(true)` 表示已是线性，passthrough；`a` 不参与颜色decode |
| Light2D `geo_tex_face` 的 tint | 显示域乘子 | CPU 提交时固定 `D` decode，FS 只乘线性 tint |
| Light2D `geo_tex_face_ex` + `ZCSR_L2D_TINT_LINEAR` | 线性 | CPU passthrough，FS 不再decode |
| Light2D flat albedo | 显示域常量 | CPU 在提交boundary `D` decode，clamp 到 1.0 |
| `zcsr_light.rgb` | 线性光色 | passthrough；`a` 是强度，不是颜色 |
| G0/G1/G2/G3、光累积缓冲 | 线性 | 不 encode |
| `frame_tex` | 线性 | present/readback 时 LUT `E` 一次 |

boundary规则：

- shader 里允许出现的只有**固定域的固定转换**：可选效果（recolor/glow/emissive/rim）
  的 `D`、最终 LUT 的 `E`；tint 的显示/线性转换统一在 CPU 提交boundary完成，不允许
  `if (is_srgb)`、`u_tint_display`、按对象选择 γ/线性的分支。
- 新增 tint/常量入口必须声明域；线性入口走 `_linear`/`ZCSR_L2D_TINT_LINEAR`，
  不得让调用方猜测。
- `ZCSR_COLOR_TIER_DIRECT_SRGB` 是编译期直写默认帧的装配档，不是运行时域分支，
  也不是第二套颜色公式；默认是 `LINEAR_HDR`。任何档位都不得在场景着色阶段
  对已decode的线性值再 encode。
- 域规则：`zcsr_gl_instance.r,g,b` 的头文件只写“modulation color
  0..1”，没有写域；本表明确它默认是显示域乘子，由 CPU 在提交boundarydecode一次。
  线性值通过 `zcsr_gl_set_path_a_tint_linear(true)` 声明，不能复用同一字段而不
  声明域。

---

## 2. Units, coordinate axes, and camera

- [FROZEN] 世界系：X 东、Y 南、Z 上；地面 z=0。几何角点、G-buffer Position、light source、occluder同一世界系。
  `include/zcsr/camera_2d.h`、`camera_2_5d.h` 头文件；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] PPU = `px_per_unit`（像素/世界单位）；合法性要求 finite 且 > 0、视口 > 0。
  camera module不做 [8, 1024] 缩放钳位；`set_zoom` 无缩放钳位。
  `modules/camera_2d/camera_2d.c`、`camera_2_5d.c` 的校验门卫。
- [FROZEN] 参数权威：2D projection归 `zcsr_camera_2d`，2.5D projection归 `zcsr_camera_2_5d`；
  `height_shear` k 只由 `zcsr_camera_2_5d` 持有。geo VS 从camera View uniform 取
  中心/PPU/shear（2D k=0，2.5D k=height_shear），无硬encode剪切常量。projection formula实现
  归camera module，carrier不另写第二份；CPU forward 与 GLSL 片段取入generated artifact（见
  `docs/PROJECTION_SOURCE_CONTRACT.md` §2）。projection generator为
  `tools/gen_camera_projection.py`（见 `docs/PROJECTION_SOURCE_CONTRACT.md` §2）。
- [FROZEN] projection formula：
  `sx = W/2 + (x−cx)·ppu`；2D 分支 `sy = H/2 + (y−cy)·ppu`，2.5D 分支
  `sy = H/2 + (y−cy−k·z)·ppu`。公式由camera module各自的 `world_to_px` 实现；
  不保存第二份实现。
- [FROZEN] screen coordinates y-down。camera头文件；VS 输出 `1.0 - sy/view_h*2.0`（`glrender_l2d_geo.c`）。
- [FROZEN] inverse transform：`zcsr_camera_2d_px_to_world` 恒为地面 z=0 unprojection；
  `zcsr_camera_2_5d` 提供 `px_to_world_at_z`（已知高度 z）与 `px_to_world_ground`
  （地面 z=0）。灯高不来自鼠标，独立设置。`camera_2d.h` / `camera_2_5d.h`。
  已知高度 z 的通用inverse transform公式见 `LIGHT2D_MATH_MODEL.md` §1.3。
- [FROZEN] 视口尺寸取调用时 GL viewport（render target权威），不是camera view 字段。
  `glrender_l2d_geo.c` 读 `GL_VIEWPORT` 后喂 u_view；`light2d.h` camera头文件。
- [FROZEN] camera活指针contract：`zcsr_light2d_set_camera_2d` / `set_camera_2_5d` 存指针
  不拷贝，host struct 必须活到下次 setter 或 destroy。`light2d.h` camera段。
- [FROZEN] UI/immediate pipelinecoordinate = 屏幕像素、左上原点，不过camera。`gl_render.h`（dst top-left origin）。
  `zcsr_gl_draw_text` 也是屏幕像素。
- [CURRENT-LIMITED] "Tile 尺寸"不是引擎概念；唯一参考量是 PPU。
  没有 Tilemap、没有 tile-pixels-per-unit 配置；无 tile module。
- [FROZEN] GL 精灵入口：`zcsr_sprite_draw` 带 `const zcsr_camera_2d*`（地面 height 0）；
  `zcsr_sprite_draw_at_height` 带 `const zcsr_camera_2_5d*` 与显式 `ground_z`。
  两者分别走 typed `world_to_px` / `world_to_px_size`。`sprite.h`、`sprite.c`。
- [UNSUPPORTED] 2D/2.5D camera不提供camera旋转、透视或矩阵栈；3D projection独立归
  `zcsr_camera_3d_ortho` / `zcsr_camera_3d_persp` 两个strongly typed camera。`zcsr_camera` /
  `zcsr_scene_camera` / `zcsr_camera3d` 不是类型；状态见 `docs/SPACE_CONTRACT.md`。

---

## 3. Pivot, anchor, and transform

- [FROZEN] `zcsr_transform`：x/y = 世界位置 = 旋转中心；rotation 弧度逆时针；scale_x/scale_y 独立。
  `include/zcsr/transform.h`。
- [FROZEN] GL 精灵 pivot = **中心**：`dst.x = px - pw*0.5; dst.y = py - ph*0.5`。
  `sprite.c`（整texture与atlas子矩形）。transform 的 x/y 就是精灵中心。
- [FROZEN] 软件 sprite pipeline `zcsr_rectf` = 左上原点。`include/zcsr/sprite.h`。
  two pipelines' origins不同，不要混用。
- [FROZEN] Light2D geo interface不收 pivot/局部原点——host自己把精灵局部coordinate乘缩放旋转换成**世界角点**
  `corners_xyz[12]` 再提交。`gl_render_l2d_geo.h`；geo_face 直接吃世界角点（`glrender_l2d_geo.c`）。
- [FROZEN] 旋转：整texture pipeline绕中心旋转；atlas子矩形用
  `zcsr_gl_queue_atlas_sprite_rot`，与整texture pipeline同一旋转语义。
  `sprite.c`、`glrender_sprite.c`。
- [FROZEN] 镜像/翻转：负 `scale_x/scale_y` 由 `zcsr_sprite_draw*` 转成显式
  `flip_x/flip_y`，renderer只交换 UV，不向 GL 传负宽高；直接提交
  `zcsr_gl_sprite/atlas_sprite` 时负 dst.w/h 也按同规则归一化。
  `glrender_sprite.c` `zcsr_gl_normalize_sprite_rect`。
- [UNSUPPORTED] 父子transform / 节点层级：transform 是扁平组件数组，无矩阵栈、无 ECS。
  `transform.h` "No manager, no ECS — callers own the arrays"。
- [UNSUPPORTED] 九宫格（9-slice）拉伸：无 nine/slice 相关约定；atlas region 只有单矩形 uv0/v0/u1/v1
  （`sprite.h`、`texture_atlas.h`），没有可拉伸边/中心区域字段。
- [PROPOSED] Sprite Pivot boundary：局部原点=transform.x/y（中心），脚底/左上角等anchor由host在
  提交角点前自己偏置；引擎不引入 pivot 枚举。理由：geo interface只认世界角点，再加 pivot 字段会出现两处
  负责同一换算。

---

## 4. Geometry and normals

- [FROZEN] 面 = 4 个世界角点（boundary顺序），内部拆 (0,1,2)+(0,2,3) 两个三角形。
  `glrender_l2d_geo.c`（flat color与texture idx）；头文件 `gl_render_l2d_geo.h`。
- [FROZEN] v1 只承诺简单凸平面四边形；非凸/曲面不是contract。`gl_render_l2d_geo.h`。
- [FROZEN] 一个面一个世界normal（整面常量），不做 per-vertex normal。`glrender_l2d_geo.c`。
- [FROZEN] Normal 写入encode `enc = n*0.5+0.5`（z 分量有值）。
  flat color FS 与texture FS `glrender_l2d_geo.c`。
- [FROZEN] lightingdecode只读 xy：`xy = enc.xy*2-1`；xy==(0,0) → 朝上 (0,0,1)；否则 `normalize(nx,ny,0)`。
  contract头文件 `gl_render_light2d_ext.h`；`LIGHT2D_MATH_MODEL.md` §2.3。
- [CURRENT-LIMITED] D2：Normal.z 写进 G2 但lighting时被忽略。正确支持 = 朝上面 + 平面内轴对齐立面；
  slope/曲面会按in-plane projection算 N·L，方向错。`glrender_light2d_ext.h`；`LIGHT2D_PIPELINE_MAP.md` §5 D2 结论。
- [PROPOSED] 完整 3D normaldecode `n = normalize(2*enc-1)`：G2 格式不用变（z 已写入）；boundary：改 light FS decode + 放开 geo normal 校验。见 `LIGHT2D_MATH_MODEL.md` §2.3 末段。
- [CURRENT-LIMITED] 切线空间normal map：`zcsr_gl_l2d_geo_nmap_face` 走独立 nmap program，VS 声明
  a_pos/a_norm/a_tan/a_uv，FS 经 Gram-Schmidt 重正交化构造 TBN 基，把 tangent-space normal扰动成世界
  normal写入 G2；albedo 在 unit 0、normal map 在 unit 1。normal map按纯数据处理，不做 sRGB 颜色管理；
  尚无 nmap `_ex` 显式域入口。
- [FROZEN] G-buffer Position = 世界 XYZ 直传 varying，禁止 `gl_FragCoord` 反推。
  `glrender_l2d_geo.c`；`LIGHT2D_INTEGRATION.md` §4。
- [FROZEN] shadowoccluder geometry与渲染几何完全分离：occluder走 `zcsr_light2d_add_occluder` 注册凸多边形 footprint+height，
  不从渲染面/texture alpha 自动生成。`light2d.h`；`gl_render_l2d_geo.h`。
- [CURRENT-LIMITED] ray shadow pipeline消费 footprint+height（棱柱高度真实参与影子长度）；
  factor/distance/reverse/self_shadow 只被 2D shadow-mask pipeline消费，ray traversal pipeline硬 1.0。
  `light2d.h` ray_shadows 头文件；`LIGHT2D_PIPELINE_MAP.md` §7。

---

## 5. Vertex format and render submission

- [FROZEN] Light2D flat colorvertex：6 float/vert = pos3 + normal3，stride `6*sizeof(float)`，无索引缓冲。
  VBO 大小 `6*6*sizeof(float)`（`glrender_l2d_geo.c`）；attrib pointer 见同文件。
  每面一次 `glDrawArrays(GL_TRIANGLES,0,6)`。
- [FROZEN] Light2D texturevertex：8 float/vert = pos3 + normal3 + uv2，stride `8*sizeof(float)`。
  attrib 与 draw 见同文件。
- [FROZEN] Light2D normal mapvertex：11 float/vert = pos3 + normal3 + tangent3 + uv2，stride
  `11*sizeof(float)`。`glrender_l2d_geo.c`。
- [FROZEN] attribute location 固定：0=vec3 a_pos，1=vec3 a_norm；texture程序 2=vec2 a_uv，
  normal map程序 2=vec3 a_tan、3=vec2 a_uv。
  `glrender_l2d_geo.c`（flat color/texture/nmap VS）。
- [FROZEN] Light2D geo pipeline**无 per-vertex color**：颜色走 uniform u_albedo 或 u_tint（`glrender_l2d_geo.c`）。
- [FROZEN] immediate sprite pipelinevertex format是另一套：x2 + uv2 + rgba4 + mode2（`glrender_core.c`），
  与 Light2D geo 不共享 VAO/VBO/attrib 布局。two pipelines are independent，不要在contract里强行统一。
- [FROZEN] 实例化vertex `zcsr_gl_instance` = 39 float + uint32 tex + float z + bool has_alpha = 168 字节，
  tex/z/has_alpha 是 CPU-only sorting key。其中 `recolor` 为 `zcsr_color_transform`（hue、ramp、
  S/V、glow、emissive、rim 六组标量），零初始化时为默认行为。
  `include/zcsr/gl_render.h` 的 `zcsr_gl_instance`、`include/zcsr/color.h` 的 `zcsr_color_transform`。
- [FROZEN] Path A 实例的着色顺序固定为：原有 tint/mode（MULTIPLY/MIX/ADD）→ selective HSV hue
  remap → shared 1D ramp（按线性 luma，只对 hue 源族命中的像素加权；mode 1 只替换 OKLab a/b，
  保留源 L）→ chroma/value conditioning（S boost/floor、V gain/contrast，同样只对 hue 源族命中的像素加权）
  → additive glow → HDR emissive core → alpha-rim shell。
  hue/ramp/chroma/glow/emissive/rim 只在显式 amount>0 时参与；任一阶段开启都不得走
  multiply-only fast path。`modules/glrender/glrender_instanced.c` 的实例 fragment shader。
- [FROZEN] ramp 有两种模式：mode 0 是整个 RGB 行替换（legacy）；mode 1 是materialmask的
  OKLab 色度梯度，只替换 a/b 并按 `ramp_luma` 可选混合 L。全 RGB 替换会覆盖图层明暗，
  不能用于“保留原画渐变”的material。ramp 权重额外乘以 hue 命中权重，避免把非同色系的
  绿叶/茎一起洗成目标色；chroma/value 同样按命中权重混合。ramp binding是 `zcsr_gl_set_color_ramp`，
  必须是 Path A DISPLAY texture，`rows` 读取atlas高度内的行。
  同上的 `apply_recolor` 与 `zcsr_gl_set_color_ramp`。
- [FROZEN] HDR 只在最终显示encode点收一次：Path A 的 emissive 允许写入 >1 的 RGBA16F，
  `zcsr_gl_frame_encode` 在采样颜色 LUT 前做 `max(0)` + 单次 HDR tonemap，
  不再在各 sprite shader 里 clamp。`glrender_core.c` 的 `display_encode`。
- [CURRENT-LIMITED] Light2D geo pipeline = 每面一次 draw call，无合并、无实例化、无跨面batching。
  `glrender_l2d_geo.c` 每面独立 draw。
- [FROZEN] immediate sprite pipelinebatching：同textureatlas sprite 合并成一次 draw；instancing pipeline按texture run 分组。
  `gl_render.h`（`zcsr_sort_instances`）。
- [UNSUPPORTED] Sprite/Instance 直接进 G-buffer——geo program 是单输出 MRT program，
  没有"立即精灵顺手写四附件"的入口。`LIGHT2D_INTEGRATION.md` §7；`glrender_l2d_geo.c` 只写 Light2D 四附件。
- [FROZEN] batching拆批规则（Light2D 侧）：换texture → 必须rebind unit0；换camera uniform 在 `geo_begin_2d` / `geo_begin_2_5d` 一次性设好，
  期间不动。`glrender_l2d_geo.c`（binds texture per face；begin 设各 program uniform）。

---

## 6. UV, atlas, and texture sampling

- [FROZEN] UV 原点：(u0,v0) = 子矩形**图像左上**，v 向图像底增长；角点 0 收 (u0,v0)。
  `gl_render_l2d_geo.h`；vertexpacking `glrender_l2d_geo.c`。
- [FROZEN] 不翻转 V。见 `LIGHT2D_INTEGRATION.md` §5、§8。
- [FROZEN] atlaspacking = CPU shelf-pack（next-fit decreasing height），图间留 1px gutter 防 bilinear bleed。
  `include/zcsr/texture_atlas.h`。
- [FROZEN] atlas region = 归一化 uv0/v0/u1/v1（0,0,1,1 = 整张图）。
  `sprite.h`；`texture_atlas.h`。
- [UNSUPPORTED] 旋转图块（atlas 内 90° 旋转packing）：atlas packing只做轴对齐 shelf placement，无旋转位。
  `texture_atlas.h` placement 只有 x/y/w/h。
- [FROZEN] atlas子矩形 + 旋转：`zcsr_gl_queue_atlas_sprite_rot(..., rotation, ..., flip_x, flip_y)`
  与整texture `zcsr_gl_submit` 同语义；`zcsr_gl_queue_atlas_sprite` 是 rotation=0、无 flip 的兼容包装。
- [FROZEN] 过滤：创建默认 NEAREST，`zcsr_gl_texture_filter` 可切 LINEAR。
  `glrender_core.c`（默认创建与 filter interface）。
- [FROZEN] Wrap：全部 `GL_CLAMP_TO_EDGE`，无 REPEAT/MIRROR。
  `glrender_core.c`、`glrender_light2d_ext.c`。
- [CURRENT-LIMITED] mipmap：`zcsr_gl_texture_create_ex` 在 `tex_quality >= 2` 时生成
  mip 链并用 `GL_LINEAR_MIPMAP_LINEAR`；`zcsr_gl_texture_upload` 重传后会重建，
  生成失败则回退双线性而不是读取原有链。`zcsr_gl_texture_filter` 仍可显式切 NEAREST/LINEAR。
  `glrender_core.c` `zcsr_gl_generate_mips`。
- [UNKNOWN] 像素对齐（pixel snapping / 整数 PPU 对齐）：无 snap 约定；未纳入contract。
- [UNSUPPORTED] 九宫格多区域 UV：见 §3。
- [CURRENT-LIMITED] atlas padding 只有 1px gutter（packing期固定），不支持运行时可调 inset。
  `texture_atlas.h`。
- [UNSUPPORTED] 引擎不提供 `GL_TEXTURE_2D_ARRAY` / bindless / 多texture数组sampling branch。atlas页（atlas page）
  是资产pipeline责任：同一页的所有 clip 共用一个 `zcsr_gl_texture`，`zcsr_gl_instance` 的 u0/v0/u1/v1
  直接指向页内子矩形；这样 `zcsr_gl_submit_sorted_runs` 只需一次共享状态设置，binds texture per run并 draw。
  独立动画texture减少 draw call 应在资产侧打成atlas页；引擎不提供 texture array。

---

## 7. Texture resources and data-map semantics

- [FROZEN] 默认texture上传 = 8-bit RGBA 源数据，DISPLAY 内部格式
  `GL_SRGB8_ALPHA8`，采样器decode；LINEAR 内部格式 `GL_RGBA8`，原样采样。
  需要显式色彩空间时使用 `zcsr_gl_texture_create_ex`，不能靠默认入口猜。
  **Path A 与 Path B 共享这套decodecontract；区别只在提交模型和lighting。**
  `glrender_core.c` `zcsr_gl_texture_create_ex` / `zcsr_gl_internal_format`。
- [CONTRACT] “0 堆”范围：引擎 renderer 状态、实例/vertex批、arena 都在调用方提供的固定缓冲区；
  `zcsr_arena_alloc_count` 只统计引擎 arena 的成功分配，不统计 libc malloc、GL 驱动或操作系统内部分配。
  需要严格拆 CPU/GPU 时用 `zcsr_gl_gpu_timer_begin/end/last_ms`（桌面 GL 3.3 Core 测量；Android backend GPU timer 未接入，返回 false）。
- [FROZEN] 全引擎颜色图处理：Path A 和 Path B 都写入 RGBA16F 线性帧；
  texture在采样器完成唯一次decode（DISPLAY/SRGB 用 sRGB8 sampler，LINEAR passthrough），
  DISPLAY tint/常量统一在 CPU 提交boundarydecode；可选效果按固定域在 shader decode。
  最终由 `zcsr_gl_present/read_rgba` 的 LUT 一次encode。Path A 的立即 Sprite/UI
  也遵守这条，不再直写显示域。
  上传入口用 `zcsr_gl_texture_create_ex` 显式区分 DISPLAY/SRGB/LINEAR；数据图
  （normal等）必须用 LINEAR，不能当颜色图。
  `zcsr_gl_texture_create_ex`、`glrender_core.c` `zcsr_gl_frame_encode`。
- [FROZEN] G-buffer 附件格式表：
  - G0 Albedo = `GL_RGBA16F`（线性写入，采样无隐式decode）
  - G1 Position = RGBA16F
  - G2 Normal = RGBA8
  - G3 Emissive = RGBA16F
  枚举同步在 `gl_render_light2d_ext.h`；实际创建在 `light2d.c` 的
  `zcsr_l2d_gbuffer_formats`。
- [FROZEN] shadow mask = R8 单通道；光累积 = RGBA16F。`glrender_light2d_ext.c`。
- [FROZEN] 清屏值：Albedo/Emissive=0；Position=(0,0,65504,1) 远哨兵（空气不受光）；Normal=(0.5,0.5,0,1) 中性朝上。
  `glrender_light2d_ext.c`。
- [UNSUPPORTED] 普通texture pipeline的浮点格式 / 压缩格式（BC/ETC/ASTC）：上传入口只接受 uint8 RGBA
  （`gl_render.h`）。
- [FROZEN] texture handle所有权：host `zcsr_gl_texture_create`/`destroy` 拥有；geo 调用期间只borrows the unit0 binding，不持有。
  `gl_render_l2d_geo.h`；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] 无效handle（0 或已销毁）→ `tex_face` 在任何 GL 调用前返回 false，无崩溃无副作用。
  `glrender_l2d_geo.c`（`zcsr_gl_find_tex` 返回 NULL/0 → false）。
- [RETIRED] CPU 侧 PNG loading path缓存 `zcsr_texture_cache` / `zcsr_texture_load` 与 `zcsr_texture` CPU 像素描述已移除；`include/zcsr/texture.h` 只保留textureencode枚举 `zcsr_texture_color_space`（`ZCSR_COLOR_SPACE_DISPLAY`/`ZCSR_COLOR_SPACE_SRGB`/`ZCSR_COLOR_SPACE_LINEAR`），不提供deduplicate by path的缓存或 CPU 像素结构体。运行时texture走 `zcsr_gl_texture` handle。
- [FROZEN] 子区域上传 `zcsr_gl_texture_upload_region`（公开头文件 `gl_render.h` 有声明）。实际 GL 状态行为（`glrender_sprite.c`）：
  上传前 `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)`、`GL_UNPACK_ROW_LENGTH = src_stride/4`；
  上传后把 `GL_UNPACK_ROW_LENGTH` 设回 0——**不保存、也不恢复调用前原值**；
  `GL_UNPACK_ALIGNMENT=1` 也不还原。`src_stride % 4 != 0` 或平台无 `GL_UNPACK_ROW_LENGTH` 时退化为
  逐行 `glTexSubImage2D`，不碰 ROW_LENGTH。调用方设置过的非零 ROW_LENGTH 或
  非 1 ALIGNMENT，本函数不恢复。
- [FROZEN] 线性数据texture已有受支持入口：`zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)`
  上传为 `GL_RGBA8` 线性数据；`zcsr_gl_l2d_geo_nmap_face` 可按切线空间normal图提交到 G2。
  `gl_render.h` 的 `ZCSR_COLOR_SPACE_LINEAR`；`gl_render_l2d_geo.h` 的 `nmap_face`。
- [PROPOSED] normal图之外的额外线性数据texture（粗糙度/mask/分层material）未定义独立
  G-buffer 通道或上传约定。

---

## 8. Depth, sorting, and transparent blending

- [FROZEN] G-buffer 无depth attachment；geo 阶段 `GL_DEPTH_TEST` 强制关闭。
  `glrender_l2d_geo.c`（disable 与恢复）；头文件 `gl_render_l2d_geo.h`。
- [FROZEN] geo 阶段 `GL_BLEND` 强制关闭——写 G-buffer 是覆盖写，不混合。
  `glrender_l2d_geo.c`。
- [FROZEN] geo 阶段 `GL_CULL_FACE` 关闭，绕序由host负责。
- [FROZEN] Painter's order 责任在host：远到近提交不穿插凸面。
  `gl_render_l2d_geo.h`。
- [FROZEN] sorting参考键 `q = height_shear*(y-cy) + z`，升序提交；`world_z` 单独不是通用depth。
  该键的唯一 CPU helper 是 `zcsr_camera_2_5d_sort_key`（`camera_2_5d` module），scene submission pipeline直接调用它，不另写第二份sorting公式。
  scene pipeline先把 scene(x,y,z) 映射为 Light2D(x,z,y)：scene `y` 是高度、scene `z` 是地面轴，
  `zcsr_scene_build_lit_order` 用四角平均 q；`zcsr_scene_build_order` 的 Path A 键是四角
  平均camera眼距，降序提交。
  `gl_render_l2d_geo.h`；`scene_submit.c` 的 `scene_entity_lit_q` /
  `entity_camera_depth`。
- [FROZEN] alpha-cutout 唯一规则：`if (rgba.a < 0.5) discard;`（严格小于；作用于 texel*tint 乘积）。
  `glrender_l2d_geo.c`。阈值 0.5、比较符 `<`、先 discard 再写四附件——被丢fragment对所有附件零写入。
- [UNSUPPORTED] Light2D G-buffer pipeline的任意半transparent blending / sorting：cutout 之外没有半透明通道。
  `glrender_l2d_geo.c` blend 关；`LIGHT2D_INTEGRATION.md` §7。
- [FROZEN] Path A（立即精灵）有 straight alpha 混合：
  `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`，混合发生在 RGBA16F
  线性帧内，因此 50% 黑叠白得到线性 0.5、显示域约 188，而不是显示域的 128。
  `glrender_core.c` 初始化 blend + `zcsr_gl_frame_bind`。
- [FROZEN] 实例透明分类只看 instance 字段：alpha<1.0 或 mode=MIX/ADD 视为透明；**不读 GPU texture像素 alpha**。
  texture带透明像素时host必须自己把实例标透明。`gl_render.h`。
- [FROZEN] 实例sorting：opaque 按texture run 合并 draw；translucent 按 z 远到近（大 z=远=先画）。
  `gl_render.h`（`zcsr_sort_state`）。
- [UNSUPPORTED] Premultiplied alpha：混合公式是 straight `SRC_ALPHA, ONE_MINUS_SRC_ALPHA`，
  无 `ONE, ONE_MINUS_SRC1_ALPHA` 之类 premultiplied blending branch。`glrender_core.c`。
- [FROZEN] 光累积混合 = `GL_ONE, GL_ONE`（真加，即使 app 留了别的 equation 也强制 FUNC_ADD）。
  `glrender_light2d_ext.c`。
- [FROZEN] shadow mask混合 = `GL_MAX`。`glrender_light2d_ext.c`。
- [FROZEN] render phases固定顺序：
  begin_geometry → host提交世界几何 → begin_lighting → add_light×N → end_lighting
  （composite到线性 frame）→ host HUD/Path A 精灵（同一个线性 frame）→ flush →
  present/read_rgba（唯一一次 LUT encode）。
  `light2d.h`；`glrender_light2d_ext.c` `zcsr_gl_l2d_finalize_composite`；
  `glrender.c` `zcsr_gl_present`。
- [CURRENT-LIMITED] UI 没有独立层概念：HUD 就是 end_lighting 之后用Path A
  在同一个线性帧上画的屏幕像素，最后统一 encode。`glrender_core.c`
  `zcsr_gl_frame_encode`。

---

## 9. Lifetime, state, and batching

- [FROZEN] renderer 本体住在host caller buffer 里（无堆），`zcsr_gl_create`/`zcsr_gl_destroy` 成对。
  buffer 大小由contract常量 `ZCSR_GL_RENDERER_BYTES`（16 MiB）给出；`glrender.c` 用
  `_Static_assert(sizeof(struct zcsr_gl_renderer) <= ZCSR_GL_RENDERER_BYTES)` 守住，
  renderer 再增长时在编译期失败，而不是运行时让 `zcsr_gl_create` 静默返回 NULL。
  `gl_render.h`。
- [FROZEN] G-buffer MRT 由 zcsr_light2d ctx 拥有，resize 必须事务式：失败保留原目标可用。
  `light2d.h`；`gl_render_light2d_ext.h`。
- [CURRENT-LIMITED] resize/FBO 重建回退：interface承诺事务式；运行行为未保证。
- [FROZEN] geo program/VAO/VBO×6（2D / 2.5D × flat color / texture / normal map）是 renderer 内部资源，首次 `geo_begin_2d` / `geo_begin_2_5d` 惰性创建，
  `zcsr_gl_core_destroy` 统一释放，host不创建不销毁。各套 VS 嵌入对应camera的生成 GLSL 宏（`ZCSR_GLSL_CAMERA_2D_PROJECTION` / `ZCSR_GLSL_CAMERA_2_5D_PROJECTION`）。
  `glrender_l2d_geo.c`（生成头、注册表、ensure 门卫、cleanup）；`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] 惰性初始化要求 6 套 program（2D / 2.5D × flat color / texture / normal map）同时成功，任一失败整组 cleanup 回滚、
  下次 begin 重试，杜绝"部分初始化后 tex_face 静默无渲染"。`glrender_l2d_geo.c`。
- [FROZEN] GL 状态保存/恢复精确配对：begin 存 program/VAO/ARRAY_BUFFER/blend/depth/cull/ACTIVE_TEXTURE/unit0 bind，
  end 逐项还原。保存与恢复见 `glrender_l2d_geo.c`。
- [FROZEN] geo begin/end 不碰 FBO、不改 draw-buffer、不写 viewport（只读 viewport 喂 uniform）。
  `gl_render_l2d_geo.h`；`glrender_l2d_geo.c` 只读。
- [FROZEN] 失败语义：begin 惰性失败/嵌套 begin/camera parameters非法 → 返回 false 且不置 active；
  非 active 时 face/tex_face/end 一律 false；顺序错误不破坏 GL 状态。
  `glrender_l2d_geo.c`（门卫与非 active false 分支）。
- [CURRENT-LIMITED] "只在 zcsr_light2d geometry 阶段内调用 geo API" 是文档contract，**无机制强制**——
  错相位调用会画进当时bound arbitrary FBO。接入者自律。`LIGHT2D_INTEGRATION.md` §3。
- [FROZEN] camera所有权：host栈/成员变量持有，活指针，lifetime须覆盖 ctx 使用期。
  `light2d.h`。
- [FROZEN] occluder数据：host调用方缓冲持有，`add_occluder` 期间拷贝进 ctx 列表，
  `clear_occluders`/ctx destroy 释放。容量由 `zcsr_light2d_limits::max_occluders`
  与 `max_occluder_verts` 指定；没有引擎固定 64×16 上限。
  `light2d.h` 的 limits / create_ex。
- [FROZEN] 质量档位：LOW/MEDIUM 走 forward 叠加，HIGH/ULTRA 走 G-buffer deferred；
  档位只选algorithm branch和默认光/影缓冲分辨率，不改变调用方容量。
  `light2d.c` 的 `zcsr_l2d_quality_implemented` 与 `set_quality`。
- [FROZEN] 光容量由 `zcsr_light2d_limits::max_lights` 指定；多光 ADD 交换律无sorting问题。
  `light2d.h` 的 limits / create_ex。
- [PROPOSED] Sprite/Tilemap 与 Light2D 的桥接应放在显式适配层（host或独立module），
  不改写 geo/light2d 核心contract。

---

## 10. Cross-module boundary (which layer performs which conversion; no duplication)

- 局部 → 世界：host/适配层负责（pivot/scale/rotate 全在这一层做完），提交世界角点。§3 FROZEN 条。
- 世界 → 屏幕：参数权威 = 对应strongly typed camera（`zcsr_camera_2d` / `zcsr_camera_2_5d`）；
  projection formula实现归camera module，geo VS 只消费camera View uniform；CPU forward 与 GLSL 片段
  generated artifact、不另写第二份projection arithmetic。ownership见 `docs/PROJECTION_SOURCE_CONTRACT.md`。
- UV ↔ 翻转/atlas：atlas region 是归一化子矩形，uv 直接交给 FS；翻转靠host改 uv 角点顺序，引擎不做。
  `gl_render_l2d_geo.c` 直接透传 uv_st。
- normal空间：只在世界空间；局部→世界normal transform、切线空间都没有。§4。
- 颜色图/数据图 → G-buffer：geo FS 写四附件；数据图走独立入口，不混 G0 gamma pipeline。§7。
- G-buffer → lighting → composite：light FS 采 G1/G2/Shadow 进光缓冲，deferred/bloom FS 采 G0/G3/光缓冲出窗口。
  `glrender_light2d_ext.c`。
- 世界几何 / 透明特效 / UI：世界几何走 G-buffer（Path B）；透明特效与 UI 走Path A 屏幕像素，
  **不自动混入 G-buffer**。§0、§8。
- 所有权：texture=host；camera=host；occluder=host缓冲；geo 内部 program/VAO/VBO=renderer；G-buffer=ctx。
  §9 各条。

---

## 11. Minimum supported baseline

最小基线只允许依赖下列已支持项：

1. strongly typed camera：2D 用 `zcsr_camera_2d`（center/ppu），2.5D 用 `zcsr_camera_2_5d`
   （center/ppu/height_shear），世界系 X 东 Y 南 Z 上、地面 z=0。
2. flat color凸四边形（`geo_face`）+ texture凸四边形（`geo_tex_face`）进 G-buffer，轴对齐normal。
3. 颜色语义：Path A/B 都写 RGBA16F 线性帧；texture在采样器decode，tint/常量按域decode，
   最终 `present/read_rgba` 用 `zcsr_color_pipeline` LUT 一次encode；alpha-cutout <0.5。
4. point light（高度/半径/decay/逐光强度）+ ray shadow。
5. Painter's order：host按 q 键远到近提交，不穿插。
6. 固定render target 1280×720；动态 resize 不做保证。
7. HUD/屏幕 UI/透明精灵走Path A（straight alpha，屏幕像素），写入同一线性帧，
   不要求lighting；最终与 Path B 一起 encode。

**不要依赖**（不支持或未保证，详见各节标签）：

- parallel light完整场景运行；2D shadow maskshadow。
- 任意半transparent blending进入 Light2D G-buffer。
- slope/曲面normal、normal map、切线空间。
- Sprite 实例直进 G-buffer、atlas旋转、九宫格、mipmap、premultiplied alpha。
- 动态 resize / FBO 失败回退的实际行为。

扩展规则：Sprite/Tilemap/新material格式一律**扩本contract**，由显式适配层接入，不改 Light2D 核心约定。

---

## 12. Status labels

各节条目自带 `FROZEN` / `CURRENT-LIMITED` / `PROPOSED` / `UNSUPPORTED` / `UNKNOWN` 标注；状态以条目标注为准。

---

## 13. Light2D shader path details

本节定义 light FS 的实现细则。

- [FROZEN] 径向decay按 env kind 分支：ENV_2D 用 2D 距离 `d2 = length(to_light.xy)`，
  ENV_2_5D 用 3D 距离 `dist = length(to_light)`；半径门卫 `r = dist / max(u_radius, 1e-4)`，
  decay `atten = pow(clamp(1−r, 0, 1), decay) / (dist + 1.0)`。`u_dist_scale`
  uniform 已移除；未知 env kind 不产生decay（atten = 0），fail-closed。`u_radius` 为 0
  时不会除零。
- [FROZEN] dist=0 保护：`ldir = (tl < 1e-6) ? vec3(0,0,1) : to_light/tl`；
  normal零长保护 `n = (dot(n_raw,n_raw) < 1e-6) ? up : normalize(n_raw,0)`。
  两个除零点在 shader 内保护，不会出 NaN。
- [FROZEN] normaldecode口径：`n_raw = texture(u_Normal).xy * 2.0 - 1.0`。
  "xy=(0,0) 取朝上"指的是**decode后**的 n_raw=(0,0)，对应 G2 存储值 (0.5,0.5)（=清屏值）。
  不是存储值 (0,0)。
- [FROZEN] ray slab 测试完整式：d = P - L（光→fragment方向）；逐轴 t_enter/t_exit 取 max/min，
  z slab 范围是 `[0, hgt]`（地面到occluder top，不是 `[L.z, L.z+H]`）；
  某轴 |d|<1e-6 时判 L 是否落在该轴 slab 内，不在则 `continue` 跳过该盒；
  相交criterion `t0 < t1`。t 初值窗口 `(1e-4, 1-1e-4)`。
- [FROZEN] ray traversal pipelineocclusion盒容量由调用方 `zcsr_light2d_limits::max_occluders` 决定：
  renderer 持有 RGBA32F texture，每盒 2 texel，shader 用 `u_BoxCount` 控制循环；
  上传时检查 `GL_MAX_TEXTURE_SIZE`，超限返回 false；shader 循环只受已上传
  `u_BoxCount` 限制，没有隐藏截断。
- [FROZEN] 2D shadow mask 5-tap：`bias = vec2(1.5,1.5) / shadow_res`，中心 + 4 个对角偏移 ±bias 取 MAX
  不是 5-tap 网格，是中心+四角。- [FROZEN] shadow可见性怎么进光：`o_light = u_color * (u_gain * atten * nl * (1.0 - shadow))`。
  ray 命中时 shadow=1；mask pipeline shadow=R8 采样值。`u_use_shadow=0` 时整段跳过，shadow=0。
- [FROZEN] pipeline selection精确表：
  `u_parallel != 0` → 无decay、to_light=-u_dir3、走mask（5-tap）；
  point light + `u_ray_shadows != 0` → slab ray、不走 5-tap；
  point light + `u_ray_shadows == 0` → mask 5-tap。
- [FROZEN] height_shear k 量纲：projection equation `sy = H/2 + (y-cy-k*z)*ppu`，k*z 与 y-cy 同量纲（世界 y 单位），
  所以 k 是**无量纲比值**（世界 y 单位 / 世界 z 单位），k*ppu 才是每世界 z 的屏幕像素位移。
  不是 PPU 单位、不是像素。`modules/camera_2_5d/camera_2_5d.c` 的 `height_shear` 字段与forward projection。
- [FROZEN] G-buffer UV 采样翻转：light FS 用 `gb_uv = (v.x/view.x, 1.0 - v.y/view.y)` 采样，
  因为屏幕 y-down 而 G-buffer texture顶行在 v=1。这条不影响host提交 UV，
  是引擎内部采样约定，§6 UV 条对host仍然成立。

仍保持 UNKNOWN 的：负 scale 镜像、pixel snapping（§3/§6）。

---

## 14. Render three-layer model and Sprite→G-buffer adapter interface

本节按"游戏能改什么 / 游戏不能改什么 / 游戏自己要做什么"分三层。

### 14.1 Three-layer definition

- **CORE（定死，游戏不可改）**：跨module共同规则。默认 2.5D space 内换个值可以，换公式不行；换 space 必须走 `docs/SPACE_CONTRACT.md` 的 bundle，不得静默替换。
- **MODULE-CFG（游戏可调knob）**：公开 API 已暴露的参数。改值不改规则。
- **ADAPTER（host自己负责）**：把游戏对象换算成引擎认识的数据。引擎不替你做这步。

### 14.2 CORE frozen list (game cannot change)

1. 默认 2.5D space 的唯一projection formula：X 东/Y 南/Z 上、`zcsr_camera_2_5d` 活指针、PPU、
   height_shear、viewport 取 GL viewport；2D pipeline corresponds `zcsr_camera_2d`。§2。此条
   冻结的是 **默认 2.5D render path**；alternate space 必须作为 bundle 携带自己的 GPU
   carrier id（不携带 shader 文本）与 `depth / depth_sort / clip`，host不满足时
   fail-closed，不得复用本公式静默降级。各 space 的boundary见 `docs/SPACE_CONTRACT.md`。
2. G-buffer 四附件布局：G0 RGBA16F 线性 albedo / G1 RGBA16F 世界XYZ /
   G2 RGBA8 encodenormal / G3 RGBA16F emissive + 清屏值。§7。
3. 帧序与 GL 状态配对：begin_geometry→geo→begin_lighting→add_light→end_lighting→HUD；
   geo begin/end 精确保存恢复。§9。
4. Path A/B boundary：Path A 屏幕像素 straight-alpha 不受光，Path B 世界几何进 G-buffer 受光；
   两者都写同一个 RGBA16F 线性帧，但提交模型不互通。§0、§8。
5. 全帧颜色语义：Path A/B 都只写线性值；texture sampling器decode，tint/常量在 CPU 提交boundary
   按域decode（线性入口passthrough）；`present/read_rgba` 通过 `zcsr_color_pipeline` 的 LUT
   一次 encode。Light2D composite FS 不再单独 encode。§1。

### 14.3 MODULE-CFG knobs (values come from existing API)

- camera：2D `zcsr_camera_2d`（center_x/center_y、px_per_unit）；2.5D `zcsr_camera_2_5d`
  （center_x/center_y、px_per_unit、height_shear / pitch）。合法性要求 finite 且 > 0；
  无 [8,1024] 缩放钳位。`camera_2d.h`、`camera_2_5d.h`。
- 光：x/y/height/radius/decay/r/g/b/a、type(POINT/PARALLEL)、dir_xyz。`light2d.h`。
- shadow/质量：shadows/normals/gain/light_scale_pct/bloom/ray_shadows。`light2d.h`。
- texture：`zcsr_gl_texture_filter` 切 NEAREST/LINEAR。`gl_render.h`。
- tint：`geo_tex_face` 的 tint_rgba（显示域乘，CPU decode）；`_ex` 的
  `ZCSR_L2D_TINT_LINEAR` 表示线性passthrough。`gl_render_l2d_geo.h`。
- Path A tint 域：`zcsr_gl_set_path_a_tint_linear(r, bool)`，默认 false（display
  sRGB，CPU decode），true 表示调用方已给线性值。`gl_render.h`。
- occluder：add/clear_occluder；容量由调用方 limits 指定；ray 模式覆盖全部已注册
  occluder，上传/texture容量由 `zcsr_gl_l2d_set_ray_boxes` 报告。§13。
- 注意：上述knob里 PARALLEL、ray shadow、2D shadow mask、resize 不构成完整运行保证（§11）。

### 14.4 ADAPTER: Sprite→G-buffer adapter interface (contract only)

输入（全部用既有类型，不新造结构）：
- `zcsr_transform t`：x/y 世界位置、rotation 弧度、scale_x/scale_y。`transform.h`。
- `zcsr_sprite_asset a`：tex、u0/v0/u1/v1、w/h（**世界单位 @scale=1**）。`sprite.h`。
- `tint_rgba[4]`：显示域乘子。
- `ground_z`：精灵平面离地高度（世界单位）。**该值由游戏侧传入，不应硬encode为 0**。

尺寸：
```
half_w = a.w * t.scale_x * 0.5
half_h = a.h * t.scale_y * 0.5
```
单位=世界单位。不读texture像素宽高做尺寸——尺寸只能来自 asset.w/h × scale。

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
拆三角 (0,1,2)+(0,2,3)，正好对上 `geo_tex_face` boundary序。`glrender_l2d_geo.h`。

UV 透传（按角点顺序，不翻转）：
```
uv_st[8] = (a.u0,a.v0), (a.u1,a.v0), (a.u1,a.v1), (a.u0,a.v1)
```

normal：无 normal map 时地面/水平精灵统一 `(0,0,1)`；立面/slope可通过
`zcsr_gl_l2d_geo_nmap_face` 提交切线空间normal，逐material额外 normal 覆盖层仍在 §14.5。

提交：
- 受光精灵（常量normal）→ `zcsr_gl_l2d_geo_tex_face(r, a.tex, corners_xyz, uv_st, tint, (0,0,1), emissive)`。
- 受光精灵（normal图）→ `zcsr_gl_l2d_geo_nmap_face(...)`，输入切线空间normal图。
- HUD、屏幕 UI、不透明背景 → 继续走Path A（`zcsr_sprite_draw`/`zcsr_gl_submit`），不进 G-buffer。
- 透明特效（半透明叠加）→ Path A；Path B 不支持半透明。§8。
- sorting：受光精灵之间仍由host按 q 键远到近提交（§8）。

### 14.5 Extension slots (CORE unchanged)

这些位置保留为结构boundary，未实现；在 ADAPTER 层扩展，不动 §14.2 的 CORE：

- normal 覆盖：基础normal图已由 `zcsr_gl_l2d_geo_nmap_face` 支持（见 §1）；本slot
  仅指逐material额外 normal 覆盖层，未定（PROPOSED）。
- emissive material参数：除 uniform emissive 外的逐精灵发光（PROPOSED，G3 是逐 draw uniform）。
- tint 模式：MIX/ADD 闪烁（Path A 已有 `zcsr_color_mode`，Path B 未接；PROPOSED）。
- texture样式扩展：normal map 已存在；mask图/粗糙度图等额外数据texture仍走独立上传入口，
  不混 G0 gamma pipeline（§7）。
- ground_z 非 0 悬浮精灵：interface已留，几何上和贴地等价，不需要特殊处理。

**不开放的扩展**：tilemap、动画帧、九宫格、atlas旋转、premultiplied alpha、
Sprite 实例化直进 G-buffer。这些保持 UNSUPPORTED（§1-§9），不在本interface预留slot。

---

## 15. Customization boundary

游戏层可通过下列interface定制引擎行为。原则：核心稳定，扩展按需；既有interface优先；回调必须定义调用时机、
资源所有权、失败处理和 GL 状态恢复责任，否则不进公共 API。

### 15.1 Game-layer customization (SUPPORTED)

- texture：host 自己 `zcsr_gl_texture_create` 创建/上传/销毁，引擎只持有handle。
- 几何：`geo_face` / `geo_tex_face` / `geo_nmap_face` 提交任意世界空间凸四边形。
- lighting：每盏光的位置/半径/decay/颜色/高度独立填，类型 POINT/PARALLEL；SPOT 在 Tier 0 已关闭，validator 与 `zcsr_light2d_add_light` 都 fail-closed 拒绝。
- 质量：`zcsr_light2d_set_options` 独立开关 shadows/normals/ray_shadows/bloom/gain/scale_pct。
- camera：`zcsr_camera_2d_init` / `set_viewport` / `set_zoom` / `move_to` /
  `view_make`；`zcsr_camera_2_5d_init` / `set_viewport` / `move_to` /
  `set_pitch_deg` / `get_pitch_deg` / `view_make`。
- 后处理：`zcsr_gl_l2d_set_post_process_hook` 注册全屏回调（见 15.2-1）。
- Sprite 进 G-buffer：`zcsr_sprite_draw_lit`（§14.4）。
- HUD/透明：Path A `zcsr_sprite_draw` / `zcsr_gl_submit`。
- 资源组织：文件/atlas/包加载完全在引擎外，引擎不关心数据从哪来。

### 15.2 Status of the four candidate extension points

**1. 自定义后处理 hook（CRT/色偏/扫描线）—— SUPPORTED**
- interface：`zcsr_gl_l2d_set_post_process_hook(ctx, callback, userdata)`。
- composite先写进引擎拥有的composite FBO（`l2d_comp_tex`，GL_RGBA16F 线性），再写
  统一线性帧；不再直写默认 framebuffer 0。回调触发时this texture is bound to unit 9，
  回调从它采样做全屏效果，输出写回线性帧。
- 责任boundary：
  - 调用时机：composite完成、写线性帧之前，每帧至多一次。
  - 资源所有权：compositetexture由引擎创建/持有/销毁，回调不得删除或重分配。
  - 输出目标：回调负责把线性结果写回当前bind的线性帧；不得做 display encode。
  - GL 状态：回调可改 shader/texture单元/framebuffer，返回后引擎不依赖其状态；
    回调必须自己保证输出已写入线性帧。
  - 失败处理：回调返回 false 或未注册时，引擎用 blit program 直复制原始linear compositing。
  - 线程：仅在渲染线程、GL current 时调用，不可重入。
- 限制：compositetexture是线性 RGBA16F，保留 HDR；最终显示encode由 present/read_rgba
  统一执行。视口尺寸随引擎 viewport，window resize 由引擎重建。

**2. 自定义光类型（spot/area light）—— SPOT 已关闭，其余 PROPOSED**
- Light2D Tier 0 仅支持 POINT / PARALLEL；`ZCSR_LIGHT_SPOT` 已从公共枚举与 `zcsr_light`
  删除，不再有 `inner_angle/outer_angle` 或 shader 锥角分支。`zcsr_light2d_add_light`
  对未知/已关闭类型 fail-closed 返回 false；`allow_spot` 仅作为恒 false 的 ABI/JSON
  往返字段保留，不重新打开 SPOT。
- 未支持（spot 重开、area/圆柱光等）：PROPOSED，不预留高位枚举，不加 custom_light_cb。
  新光类型若需要不同 shader/shadowalgorithm，须另行定义数据结构与 pass 后按最小扩展新增。
  能由既有 POINT/PARALLEL 光组合表达的，游戏层自己组合。

**3. 自定义几何（normal map quad）—— SUPPORTED**
- interface：`zcsr_gl_l2d_geo_nmap_face`（albedo + normal 两张texture + 面normal + 切线）。
- vertex format 11 float：pos3 + normal3 + tangent3 + uv2，独立 program/VAO/VBO，
  `geo_face` / `geo_tex_face` 行为完全不变。
- FS 对 tangent 做 Gram-Schmidt 重新正交化，构建 TBN，把切线空间normal
  （`tex*2-1`）transform到世界空间写 G2。
- 切线约定：调用方给的 `tangent_xyz` 是单位世界向量，与normal map +U 方向对齐。
- normal map是数据texture不是颜色：按普通 GL_RGBA 创建、shader 原样采样，
  不走 sRGB decode。alpha cutout 规则与 `geo_tex_face` 相同（<0.5 discard）。

**4. 资源加载回调（zip/网络流texture）—— UNSUPPORTED（不进 Light2D API）**
- 原因：文件/zip/网络读取是资源层职责，不是renderer职责。
  游戏层读文件→decode成像素→调既有 `zcsr_gl_texture_create`，这条路可用。
- 统一资源流须在资源层定义 Reader/Stream contract，
  不为 Light2D 单独做混合入口。

### 15.3 Explicit non-goals

- 脚本语言运行时（Lua/Woolang）
- material节点编辑器
- 通用插件注册/动态加载
- 原生backend（D3D12 / Vulkan / Metal）：均为contract层预留slot，本树无适配器代码；GL/GLES 是已实现基线
- 自定义 shader 图
- 空函数指针占位

## 16. Render ownership of UI / text / HUD

- UI、文字、HUD 永远走Path A immediate forward batch（zcsr_gl_fill_rect /
  zcsr_gl_draw_text），由host在 zcsr_light2d composite到
  统一线性帧之后提交，最后统一 flush + present/read_rgba（一次 encode）。
- 禁止把 UI / 文字 / HUD 提交进 zcsr_light2d 的 G-buffer（G0/G1/G2/G3）或lighting pass。
  它们不参与deferred lighting，也不该被光线调制。
- 重开销项（ray_shadows、bloom、light_scale_pct=100、高 gain）只挂在 HIGH / ULTRA
  档；LOW 档默认全关、走high-performance pipeline。切档时这些项随之开关，不是永久开。
- 文本默认走内置 8x8 bitmap font；bind TTF atlas（`zcsr_gl_set_font_atlas`，
  atlas 入口 `zcsr_font_draw_text`）后，`zcsr_gl_draw_text` 改走 atlas 字形。UI v2
  backend在绘制期直接调 `zcsr_gl_draw_text`；unbound atlas 时回退内置 bitmap font，
  不依赖独立的 UI backend字体注入。

## 17. Unmerged structural boundaries

以下是明确不做假统一的结构boundary：

- **camera type不互相冒充**：四个独立strongly typed camera `zcsr_camera_2d`、
  `zcsr_camera_2_5d`、`zcsr_camera_3d_ortho`、`zcsr_camera_3d_persp` 各自成立，
  各自有完整计算过程与自己的 View，分别对应自己的封闭 env（见
  `CAMERA_ARCHITECTURE.md` §1、§3、§5）。没有隐式转换；混用必须由调用方显式
  换算并写清轴映射。Path B 的几何入口按类型接收指针：`zcsr_gl_l2d_geo_begin_2d`
  只接受 `const zcsr_camera_2d*`，`zcsr_gl_l2d_geo_begin_2_5d` 只接受
  `const zcsr_camera_2_5d*`。`zcsr_camera` / `zcsr_scene_camera` /
  `zcsr_camera3d` 不是类型。
- **Pivot 仍按respective pipeline定义**：屏幕 sprite 以矩形中心为anchor；scene entity 用
  `pivot_x/pivot_y`；instancing pipeline用中心 + 宽高；L2D face 用显式四角。cross-pipeline migration
  必须重算anchor，不能假设同一个 pivot 语义。
- **Path B 没有 lit instancing**：`geo_tex_face*` 是一面一次提交，没有跨面
  batch。大量受光实体的实例化 lit batch 未提供；不能直接拿Path A 的实例
  数量去压Path B。
- **存在统一入口但不automatically select a pipeline**：`zcsr_scene_submit` 是 scene 的唯一统一提交入口，
  调用方必须显式选择 `ZCSR_SCENE_SUBMIT_DISPLAY` 或 `ZCSR_SCENE_SUBMIT_LIT`。
  DISPLAY 复用 `scene_render` 的矩形/四角桥；LIT 复用 `zcsr_gl_l2d_geo_*`，并按
  §8 的 q 键远到近提交。没有“自动根据 scene 内容select a pipeline”的隐式行为，也不能用
  `scene_render` 的桥冒充 LIT 提交。
- **Path A 不做自动 alpha sorting**：`zcsr_gl_submit` 是 painter order；需要
  透明sorting时用 `zcsr_gl_instance` + `has_alpha` + `zcsr_sort_state`。
- **Light2D 只有 1D per-channel LUT + per-face 3x3 矩阵**：没有全局 3D LUT；
  per-object 色彩分级用 `zcsr_gl_l2d_geo_tex_face_ex` 的矩阵入口。
