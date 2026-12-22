# LIGHT2D_MATH_MODEL.md — mathematical and design basis

本文规定 zcsr_light2d 这条 2.5D pipeline 的 coordinate、projection、material、lighting、shadow 统一数学约定。
这里的“统一”不覆盖 3D orthographic 或 perspective；各 projection space 的
定义与实现状态见 `SPACE_CONTRACT.md`。接入文档=LIGHT2D_INTEGRATION.md，
结构地图=LIGHT2D_PIPELINE_MAP.md。

状态等级：**CURRENT**=已实现的实际行为；**CONTRACT**=公开 interface/文档承诺；
**PROPOSED**=建议目标模型（不代表实现）；**UNSUPPORTED**=明确不支持。
同一约定可同时标多个等级并说明差异。

---

## 1. Coordinate system and projection

### 1.1 World coordinates [CURRENT]

X 东、Y 南、Z 上；地面 z=0。几何角点、G-buffer Position、light source 位置、
occluder 全部同一世界系（`gl_render_l2d_geo.h`、`light2d.h`；地面 z=0 往返见 §1.4）。

### 1.2 Height-shear projection [CURRENT]

2D（`zcsr_camera_2d`，k = 0）：
```
s_x = W/2 + (x − c_x)·p
s_y = H/2 + (y − c_y)·p
```
2.5D（`zcsr_camera_2_5d`，k = height_shear）：
```
s_x = W/2 + (x − c_x)·p
s_y = H/2 + ((y − c_y) − k·z)·p
```
- 实现：2D 公式归 `camera_2d` module，2.5D 公式归 `camera_2_5d` module；
  两个 module 互不 include 对方头、不复用共享公式。geo VS 只消费 camera View
  uniform（2D k=0，2.5D k=height_shear），不定义第二份 projection arithmetic。
- projection round-trip 与 k-shift 定律：`ay − by = Δk·z·ppu`（k 增大→屏幕上移）；地面 projection consistency
  容差 1e-4（2D/2.5D 与解析式），CPU forward 与 GLSL 片段不维护手写副本。
- 参数权威：k = `zcsr_camera_2_5d.height_shear`；PPU、viewport 同理归 camera 与
  调用时 GL_VIEWPORT；shader 内无剪切常量（公式中的 0.5 是 viewport 居中，
  不是场景常量）。
- viewport W/H 取调用时 GL_VIEWPORT——render target 为权威，camera view 字段仅咨询。
- p（PPU）来自 camera，任何 module 不硬 encode。

### 1.3 Inverse transform [CURRENT]

2D：`x = c_x + (s_x−W/2)/p`，`y = c_y + (s_y−H/2)/p`
（`zcsr_camera_2d_px_to_world`，恒为地面 z=0 unprojection；灯高独立于鼠标）。
2.5D：已知高度 z 用 `px_to_world_at_z`：`x = c_x + (s_x−W/2)/p`，
`y = c_y + (s_y−H/2)/p + k·z`；地面 z=0 用 `px_to_world_ground`
（k·z 项消失）。

单凭 screen coordinates 不能同时定 x/y/z——inverse transform 必须指定 z。

### 1.4 Projection invariants [CURRENT]

projection invariant：z=0 往返、已知 z 往返、k-shift 定律、view_rect、sorting key 序、slab boundary。
合法性门卫要求 finite 中心/PPU > 0、viewport > 0；
2.5D 另要求 shear >= 0（现行 camera module 不做 [8,1024] 缩放钳位）。
G-buffer 对 k 不变（世界数据不随 projection 改写）：Position/Normal 数据与 projection
参数解耦。

## 2. Geometry input and G-buffer

### 2.1 Face data [CURRENT]

`G = (P0..P3 world-space corner points in boundary order, [UV×4], tint RGBA, N world-axis normal, E RGBA)`；
四边形拆 (0,1,2)+(0,2,3)。v1 限简单凸平面四边形（contract，`gl_render_l2d_geo.h`）。

### 2.2 G-buffer attachments [CURRENT]

| 附件 | 格式 | 数学职责 | 写入 | 读取 |
|---|---|---|---|---|
| G0 Albedo | RGBA16F | 线性 material 色（submit boundary decode 一次，见 §3.2） | geo FS | composite FS |
| G1 Position | RGBA16F | 世界 XYZ（清屏远哨兵=空气） | geo FS（varying 直传） | light FS |
| G2 Normal | RGBA8 | 表面朝向（encode 见 §2.3） | geo FS | light FS（仅 xy） |
| G3 Emissive | RGBA16F | 线性自发光 | geo FS（uniform） | composite FS |

禁止 `gl_FragCoord` 反推 Position（会丢 z）。

### 2.3 Normal [CURRENT + UNSUPPORTED boundary]

写入：`enc = n*0.5+0.5`（z 分量有值）。lighting decode（light FS）：
`xy = enc.xy*2−1`；xy=(0,0)→**朝上 (0,0,1)**；否则 `normalize(nx,ny,0)`。
**z 在 lighting 时被忽略**（D2）→ 支持：朝上面、平面内轴对齐立面；
不支持：slope/曲面（其 z 贡献丢失，diffuse 按 in-plane projection 错误计算）。
完整 3D encode/decode（`n = normalize(2·enc−1)` 全 RGB）= PROPOSED，
触发条件=真实 slope 需求；届时改 light FS decode+geo contract，G2 格式不变
（z 通道已在写）。

## 3. Texture, alpha, and color space

### 3.1 Sampling and cutout [CURRENT]

`C = decode(texture(UV)) ⊙ decode(tint)`（按各自色彩空间，逐通道，decode 一次）；
**`C.a < 0.5 → discard`**（严格小于；geo FS 的 cutout 分支）。丢弃 fragment 不写任何
attachment；通过者按表面写入。
UV：(u0,v0)=子 rectangle 图像左上，v 向图像底（与 sprite pipeline 一致）。
UNSUPPORTED：任意 semi-transparent blending/sorting；alpha→occluder。

### 3.2 Color space [CONTRACT: unified linear frame]

默认源 texture 以 `GL_SRGB8_ALPHA8`（`ZCSR_COLOR_SPACE_DISPLAY`）上传，采样器
自动 decode 到线性。需要线性数据时，调用方必须用
`zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)` 上传为 `GL_RGBA8`；
颜色图与数据图不能靠同一个默认入口猜。

G0 固定为 `GL_RGBA16F` **线性 albedo**：DISPLAY 常量/tint 在 CPU submit boundary
通过 renderer 的 `zcsr_color_pipeline` decode，DISPLAY/SRGB texture 由采样器 decode，
LINEAR 数据 passthrough。`GL_FRAMEBUFFER_SRGB` 在 G-buffer/线性帧上关闭；composite FS
采样 G0 时没有隐式 decode。输出：

```
C_lin = albedo_lin ⊙ (E_lin + Σ light_lin + ambient_lin * ambient_scale)
C_exp = C_lin * exposure
C_mapped = C_exp/(C_exp+1)
```

`C_mapped` 作为线性值写入统一 `frame_tex`（RGBA16F），最后由
`zcsr_gl_present/read_rgba` 通过 `zcsr_color_pipeline` 的 LUT encode 一次。
tonemap 在 composite FS，显示 encode 不在 shader 内写死公式。该 LUT **作用于整个
线性帧（Path A + Path B）**，不是只作用于 Path B。

**tint / albedo 的实际乘法空间**：tint 域由入口选择。DISPLAY tint 先 decode 到
线性，LINEAR tint passthrough；texture 按其自身 `color_space` decode；二者在线性域逐通道
相乘，再应用可选 3x3 矩阵。每个颜色通道只允许一次 decode。

**HDR >1 的适用范围**：G0 是 16F，能保存 >1 的线性 albedo；但 DISPLAY 输入
decode 后 clamp 到 [0,1]。3x3 矩阵输出可超过 1。G3/光缓冲同为 RGBA16F。


## 4. Lighting model

### 4.1 Point light geometry [CURRENT]

光位 L_p=(lx,ly,lz)（世界，lz=height）；受光面 P 来自 G1（世界 XYZ）。
`D = L_p − P`；`dist = |D|`（**3D 含高度**）；`L̂ = D/max(dist,1e-6)`
（shader 内 dist<1e-6 时取 (0,0,1) 保护）。

### 4.2 Diffuse [CURRENT]

`d = max(0, N·L̂)`，N 按本文 §2.3 decode（纯项，无底薪）。朝上面受光完全来自光高的仰角贡献：
`N=(0,0,1)` 时 `d = lz/dist`。

### 4.3 Decay [CURRENT]

按 env kind 分支：
- ENV_2D：`d2 = |to_light.xy|`，`r2 = d2/R`，
  `a = pow(clamp(1−r2,0,1), decay) / (d2+1)`。
- ENV_2_5D：`dist = |to_light|`（3D 含高度），`r = dist/R`，
  `a = pow(clamp(1−r,0,1), decay) / (dist+1)`。

`R = light.radius`（世界单位）；半径门卫 `r = dist / max(u_radius, 1e-4)`。
r≥1 时第一项为 0（半径外无光）。未知 env kind 不产生 decay（atten = 0），
fail-closed；不使用 `u_dist_scale` uniform。
PROPOSED 候选（未来统一用，当前不用）：`a = max(0,1−r²)²`——平滑 boundary
变体；更换=视觉变更，需真实需求。

### 4.4 Accumulation and composite [CURRENT]

每光一次 ADD quad（parallel light=全屏）：贡献 = `color.rgb × a × d × V × gain`
（gain=全局 options.gain；逐光强度=a 已乘进 color——`light2d.c` draw_high）。
composite（deferred/bloom FS 直查）：
```
C_lin = decode_srgb(G0) ⊙ (E_lin + Σ light_lin + ambient_lin · ambient_scale)  （ambient 来自 zcsr_light2d_scene_lighting）
C_out = DisplayEncode(C_lin/(C_lin+1))                         （zcsr_color_pipeline LUT）
```
**Emissive 语义**：E_lin 在 composite 中**先与 lighting/
ambient 相加，再被 albedo_lin 逐通道调制**——即发光面的颜色也受其
albedo 染色。这**不是**教科书式的独立加性自发光
`C_lin = albedo_lin ⊙ (Σ light_lin + amb) + E_lin`；后者在当前
pipeline 中不成立（Bloom pass 同样把 bloom9(E) 放入 albedo_lin 的括号内）。
该行为为 v1 现行实现；独立加性自发光属 PROPOSED 候选，触发条件为真实需求。
semi-transparent blending = UNSUPPORTED（无逐层混合项）。

### 4.5 Parallel light [CONTRACT]

方向 = 归一化 (dir_x,dir_y,dir_z)（默认语义对齐参考引擎 (0,−1,1).unit）；
无距离 decay（全屏）；`d = max(0,N·(−dir̂))`；shadow 沿 dir 的平面 projection 挤出
（2D shadow mask，含全部 occluder properties）。LOW 档跳过 parallel light。

## 5. Ray shadow

### 5.1 Segment test [CURRENT]

`V(P,L_p)=0 ⟺ ∃occluder: 线段 L_p→P 与棱柱 footprint×[0,H] 相交`。
实现=light FS `zcsr_ray_blocked`（AABB 三轴 slab，t∈(1e-4,1−1e-4)；
某轴 |D_j|<1e-6 时退化为原点在 slab 内判定）。数值 boundary：端点 ε 使
光点/接收面不自 occlusion；退化线段（P=L_p）判定不受 occlusion。
CPU 镜像入口 `seg_blocked` 的 criterion boundary：密封多边形、平行 ray、影子尖端公式
（§5.2，含 Lz=3/5 双光高与 near-H 长影 boundary）、退化段（P=L_p 不判 occlusion）。

### 5.2 Occluder parameter semantics

- ray traversal pipeline 消费：footprint AABB + height（棱柱高度真实参与：光越低影越长。
  地面接收点（z=0）的 shadow 尖端由 similar triangles 给出。
  **coordinate 假设**：特例场景 light source 水平位置在 x_L=0，occluder 远边在 x_max、
  高度 H。此特例下：
  `x_tip = x_max · L_z / (L_z − H)`，适用条件 `L_z > H`。
  **通用式**（light source 不在 x=0 时）：
  `x_tip = x_L + (x_max − x_L) · L_z / (L_z − H)`。
  数值：H=2、x_max=3、x_L=0 时，L_z=3 → x_tip=9、L_z=5 → x_tip=5、
  L_z=2.1 → x_tip=63。boundary：x=62.9 在内、x=63.1 在外。
  **勿把 x_L=0 特例误当通用式使用。**
- `factor/distance/reverse/self_shadow`：2D extruded shadow-mask pipeline 消费
  （浓度/有限带/反向/自 shadow 填充）；ray traversal pipeline 不消费（硬 1.0/无限楔）。
  parallel light 无论 ray 开关都走 mask pipeline。
- alpha 与 occlusion 分离：cutout 只决定 G-buffer fragment 生死（§3.1），
  永不生成/裁剪 occluder geometry。UNSUPPORTED：texture alpha 自动 occlusion。

### 5.3 Sorting [CURRENT limit]

无 depth attachment → painter's order（host 远到近）。参考键
`q = k·(y−c_y) + z`（升序）仅适用于当前支持的简单非穿插几何；
`world_z` 单独不是通用 depth；任意 2.5D sorting = UNSUPPORTED。
（projection formula 定屏幕位置，不定 occlusion 次序——两者不可混用。）

## 6. Phase contract (Input→Transform→Output)

| 阶段 | 输入 | 输出 | 责任 module/符号 | 失败行为 |
|---|---|---|---|---|
| projection | 世界点+typed camera | gl_Position / 屏幕像素 | `camera_2d` / `camera_2_5d`、geo VS | 参数非法=false |
| G-buffer 写入 | 面+material | 四附件 | `glrender_l2d_geo` | 校验失败=false，无写入 |
| shadow | G1+光+occluder | V 因子 | light FS `zcsr_ray_blocked` / `zcsr_light2d` | 盒数由 max_occluders 与 GL texture 上限约束，无固定截断 |
| 光累积 | G-buffer+光 | 光缓冲 RGBA16F | light program | emit 失败=false |
| composite | 光缓冲+G0+G3 | RGBA16F 线性 frame（present 再 LUT encode） | deferred/bloom FS | 目标 bind 失败=false |

zcsr_light2d pipeline 的参数权威：camera parameters（center/PPU，2.5D 另含 height_shear）→
本文 §1 + 对应 camera 头；alpha→§3.1 + geo 头注释；occlusion 语义→§5.2 + `light2d.h`。
projection/inverse transform 公式实现归 camera module，geo VS 只消费 camera View；CPU forward 与 GLSL 片段
取入树 generated artifact、不另写第二份；CPU/GL projection consistency 与 generated artifact 同步属本 contract 约束
（对应校验入口：`zcsr_gl_l2d_geo_readback`、`generated_projection_sync`；projection source /
artifact ownership 见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
其余 projection space（含 3D ortho / perspective）不在这条 zcsr_light2d 公式链内，
见 `SPACE_CONTRACT.md`。

## 7. Invariants and acceptance criteria

| 条目 | 不变量 | criterion / 约束位置 | 状态 |
|---|---|---|---|
| projection round-trip | 已知世界点恢复原 coordinate | z=0 与已知 z 往返；校验入口 `light2d_math` | CURRENT |
| k-shift | Δk 只动屏幕（ay−by=Δk·z·p），世界不动 | k 增大→屏幕上移；校验入口 `light2d_math` | CURRENT |
| G1 Position | 世界 XYZ 非 gl_FragCoord | Position 由 geo FS 世界 varying 直传，禁止 `gl_FragCoord` 反推（§2.2） | CURRENT |
| Normal | encode/decode 一致；支持域=朝上+轴对齐 | 支持域 boundary 见 §2.3（D2：z 写而不读） | CURRENT |
| Alpha-cutout | <0.5 丢；=0.5 过（严格小于） | 阈值 0.5，严格小于；分支见 §3.1 | CURRENT |
| UV | 全区域/子 rectangle 采样正确 | UV 约定见 §3.1 | CONTRACT |
| lighting direction | max(0,N·L̂) 逐样例 | 公式见 §4.2，纯项无底薪 | CURRENT |
| decay | r≥1 无第一项 | boundary 见 §4.3；未知 env kind atten=0 fail-closed | CURRENT |
| ray intersection | 密封多边形 + boundary + 尖端双光高 + near-H 两侧 | boundary 见 §5.1–§5.2（Lz=3/5、near-H 长影）；校验入口 `light2d_math` | CURRENT |
| color space | Path A/B 都写 RGBA16F 线性帧；texture sampling 器 decode；tint 在 CPU submit boundary 按域 decode（线性入口 passthrough）；present 仅一次 LUT encode | 约束见 §3.2；contract 入口 `light2d_scene_lighting` / `scene_submit` | CURRENT |
| composite target | 结果落统一线性 frame，不直写默认目标 | 约束见 §6 compositing phase | CURRENT |
| parallel light | sun 一等 scene lighting parameters，`dir_z` 推影长 | 约束见 §4.5 | CONTRACT |

### 7.1 Acceptance boundary

CPU 镜像 `seg_blocked` 与 GLSL `zcsr_ray_blocked` 是两份实现，适用 boundary 各自独立：

- CPU 镜像保证公式与 boundary 关系成立；不构成与 GLSL `zcsr_ray_blocked` 逐行一致的证明。
- GLSL slab 公式、t 区间 `(1e-4, 1−1e-4)`、平行退化处理与 CPU 镜像按同一 contract 约束；
  GPU 落影区的直接像素 criterion 不在当前 contract 范围内。

## 8. Contract essentials

1. 世界→屏幕：§1.2（typed camera module 持有实现，CPU forward / GLSL 片段取入树
   generated artifact；见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
2. 几何→四附件：§2.2 producer/consumer 表。
3. Normal 支持域：§2.3（朝上+轴对齐；slope=PROPOSED 触发条件）。
4. 线性化点：§3.2（几何 submit boundary 唯一 decode，G0 RGBA16F 线性）；输出 encode：composite FS 的
   `zcsr_color_pipeline` LUT，不是写死 `^(1/2.2)`。
5. 光方向/decay/可见性/emissive：§4.2-4.4（compositing expression 逐因子）。
6. ray=线段（非无限 ray）；occluder=footprint×[0,H] 棱柱（§5.1-5.2）。
7. sorting=painter's order（无 depth 测试），q 仅参考键（§5.3）。
8. host 接入约定：世界系、2.5D height_shear 参数归 `zcsr_camera_2_5d`、
   G-buffer 四通道、alpha-cutout 阈值、painter sorting 责任、地面鼠标 unprojection。
