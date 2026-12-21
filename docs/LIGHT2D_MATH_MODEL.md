# LIGHT2D_MATH_MODEL.md — 数学与设计基准

本文规定 Light2D 这条 2.5D 路径的坐标、投影、材质、光照、阴影统一数学约定。
这里的“统一”不覆盖 3D orthographic 或 perspective；各 projection space 的
定义与实现状态见 `SPACE_CONTRACT.md`。接入文档=LIGHT2D_INTEGRATION.md，
结构地图=LIGHT2D_PIPELINE_MAP.md。

状态等级：**CURRENT**=已实现的实际行为；**CONTRACT**=公开接口/文档承诺；
**PROPOSED**=建议目标模型（不代表实现）；**UNSUPPORTED**=明确不支持。
同一约定可同时标多个等级并说明差异。

---

## 1. 坐标系统与投影

### 1.1 世界坐标 【CURRENT】

X 东、Y 南、Z 上；地面 z=0。几何角点、G-buffer Position、光源位置、
遮挡体全部同一世界系（`gl_render_l2d_geo.h`、`light2d.h`；地面 z=0 往返见 §1.4）。

### 1.2 Height-shear 投影 【CURRENT】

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
- 实现：2D 公式归 `camera_2d` 模块，2.5D 公式归 `camera_2_5d` 模块；
  两个模块互不 include 对方头、不复用共享公式。geo VS 只消费相机 View
  uniform（2D k=0，2.5D k=height_shear），不定义第二份投影算术。
- 投影往返与 k-shift 定律：`ay − by = Δk·z·ppu`（k 增大→屏幕上移）；地面投影一致性
  容差 1e-4（2D/2.5D 与解析式），CPU forward 与 GLSL 片段不维护手写副本。
- 参数权威：k = `zcsr_camera_2_5d.height_shear`；PPU、视口同理归相机与
  调用时 GL_VIEWPORT；shader 内无剪切常量（公式中的 0.5 是视口居中，
  不是场景常量）。
- 视口 W/H 取调用时 GL_VIEWPORT——渲染目标为权威，相机 view 字段仅咨询。
- p（PPU）来自相机，任何模块不硬编码。

### 1.3 逆变换 【CURRENT】

2D：`x = c_x + (s_x−W/2)/p`，`y = c_y + (s_y−H/2)/p`
（`zcsr_camera_2d_px_to_world`，恒为地面 z=0 反投影；灯高独立于鼠标）。
2.5D：已知高度 z 用 `px_to_world_at_z`：`x = c_x + (s_x−W/2)/p`，
`y = c_y + (s_y−H/2)/p + k·z`；地面 z=0 用 `px_to_world_ground`
（k·z 项消失）。

单凭屏幕坐标不能同时定 x/y/z——逆变换必须指定 z。

### 1.4 投影不变量 【CURRENT】

投影不变量：z=0 往返、已知 z 往返、k-shift 定律、view_rect、排序键序、slab 边界。
合法性门卫要求 finite 中心/PPU > 0、视口 > 0；
2.5D 另要求 shear >= 0（现行相机模块不做 [8,1024] 缩放钳位）。
G-buffer 对 k 不变（世界数据不随投影改写）：Position/Normal 数据与投影
参数解耦。

## 2. 几何输入与 G-buffer

### 2.1 面数据 【CURRENT】

`G = (P0..P3 世界角点边界序, [UV×4], tint RGBA, N 世界轴法线, E RGBA)`；
四边形拆 (0,1,2)+(0,2,3)。v1 限简单凸平面四边形（契约，`gl_render_l2d_geo.h`）。

### 2.2 G-buffer 附件 【CURRENT】

| 附件 | 格式 | 数学职责 | 写入 | 读取 |
|---|---|---|---|---|
| G0 Albedo | RGBA16F | 线性材质色（提交边界解码一次，见 §3.2） | geo FS | 合成 FS |
| G1 Position | RGBA16F | 世界 XYZ（清屏远哨兵=空气） | geo FS（varying 直传） | light FS |
| G2 Normal | RGBA8 | 表面朝向（编码见 §2.3） | geo FS | light FS（仅 xy） |
| G3 Emissive | RGBA16F | 线性自发光 | geo FS（uniform） | 合成 FS |

禁止 `gl_FragCoord` 反推 Position（会丢 z）。

### 2.3 法线 【CURRENT + UNSUPPORTED 边界】

写入：`enc = n*0.5+0.5`（z 分量有值）。光照解码（light FS）：
`xy = enc.xy*2−1`；xy=(0,0)→**朝上 (0,0,1)**；否则 `normalize(nx,ny,0)`。
**z 在光照时被忽略**（D2）→ 支持：朝上面、平面内轴对齐立面；
不支持：斜面/曲面（其 z 贡献丢失，漫反射按平面内投影错误计算）。
完整 3D 编码解码（`n = normalize(2·enc−1)` 全 RGB）= PROPOSED，
触发条件=真实斜面需求；届时改 light FS 解码+geo 契约，G2 格式不变
（z 通道已在写）。

## 3. 纹理、Alpha 与颜色空间

### 3.1 采样与 cutout 【CURRENT】

`C = decode(texture(UV)) ⊙ decode(tint)`（按各自色彩空间，逐通道，解码一次）；
**`C.a < 0.5 → discard`**（严格小于；geo FS 的 cutout 分支）。丢弃片元不写任何
attachment；通过者按表面写入。
UV：(u0,v0)=子矩形图像左上，v 向图像底（与 sprite 管线一致）。
UNSUPPORTED：任意半透明混合/排序；alpha→遮挡体。

### 3.2 颜色空间 【CONTRACT：统一线性帧】

默认源纹理以 `GL_SRGB8_ALPHA8`（`ZCSR_COLOR_SPACE_DISPLAY`）上传，采样器
自动解码到线性。需要线性数据时，调用方必须用
`zcsr_gl_texture_create_ex(..., ZCSR_COLOR_SPACE_LINEAR, ...)` 上传为 `GL_RGBA8`；
颜色图与数据图不能靠同一个默认入口猜。

G0 固定为 `GL_RGBA16F` **线性 albedo**：DISPLAY 常量/tint 在 CPU 提交边界
通过 renderer 的 `color_pipeline` 解码，DISPLAY/SRGB 纹理由采样器解码，
LINEAR 数据直通。`GL_FRAMEBUFFER_SRGB` 在 G-buffer/线性帧上关闭；合成 FS
采样 G0 时没有隐式解码。输出：

```
C_lin = albedo_lin ⊙ (E_lin + Σ light_lin + ambient_lin * ambient_scale)
C_exp = C_lin * exposure
C_mapped = C_exp/(C_exp+1)
```

`C_mapped` 作为线性值写入统一 `frame_tex`（RGBA16F），最后由
`zcsr_gl_present/read_rgba` 通过 `zcsr_color_pipeline` 的 LUT 编码一次。
tonemap 在合成 FS，显示编码不在 shader 内写死公式。该 LUT **作用于整个
线性帧（Path A + Path B）**，不是只作用于路径 B。

**tint / albedo 的实际乘法空间**：tint 域由入口选择。DISPLAY tint 先解码到
线性，LINEAR tint 直通；纹理按其自身 `color_space` 解码；二者在线性域逐通道
相乘，再应用可选 3x3 矩阵。每个颜色通道只允许一次解码。

**HDR >1 的适用范围**：G0 是 16F，能保存 >1 的线性 albedo；但 DISPLAY 输入
解码后 clamp 到 [0,1]。3x3 矩阵输出可超过 1。G3/光缓冲同为 RGBA16F。


## 4. 光照模型

### 4.1 点光源几何 【CURRENT】

光位 L_p=(lx,ly,lz)（世界，lz=height）；受光面 P 来自 G1（世界 XYZ）。
`D = L_p − P`；`dist = |D|`（**3D 含高度**）；`L̂ = D/max(dist,1e-6)`
（shader 内 dist<1e-6 时取 (0,0,1) 保护）。

### 4.2 漫反射 【CURRENT】

`d = max(0, N·L̂)`，N 按本文 §2.3 解码（纯项，无底薪）。朝上面受光完全来自光高的仰角贡献：
`N=(0,0,1)` 时 `d = lz/dist`。

### 4.3 衰减 【CURRENT】

按 env kind 分支：
- ENV_2D：`d2 = |to_light.xy|`，`r2 = d2/R`，
  `a = pow(clamp(1−r2,0,1), decay) / (d2+1)`。
- ENV_2_5D：`dist = |to_light|`（3D 含高度），`r = dist/R`，
  `a = pow(clamp(1−r,0,1), decay) / (dist+1)`。

`R = light.radius`（世界单位）；半径门卫 `r = dist / max(u_radius, 1e-4)`。
r≥1 时第一项为 0（半径外无光）。未知 env kind 不产生衰减（atten = 0），
fail-closed；不使用 `u_dist_scale` uniform。
PROPOSED 候选（未来统一用，当前不用）：`a = max(0,1−r²)²`——平滑边界
变体；更换=视觉变更，需真实需求。

### 4.4 累积与合成 【CURRENT】

每光一次 ADD quad（平行光=全屏）：贡献 = `color.rgb × a × d × V × gain`
（gain=全局 options.gain；逐光强度=a 已乘进 color——`light2d.c` draw_high）。
合成（deferred/bloom FS 直查）：
```
C_lin = decode_srgb(G0) ⊙ (E_lin + Σ light_lin + ambient_lin · ambient_scale)  （ambient 来自 zcsr_light2d_scene_lighting）
C_out = DisplayEncode(C_lin/(C_lin+1))                         （color_pipeline LUT）
```
**Emissive 语义**：E_lin 在合成中**先与光照/
环境光相加，再被 albedo_lin 逐通道调制**——即发光面的颜色也受其
albedo 染色。这**不是**教科书式的独立加性自发光
`C_lin = albedo_lin ⊙ (Σ light_lin + amb) + E_lin`；后者在当前
管线中不成立（Bloom 路径同样把 bloom9(E) 放入 albedo_lin 的括号内）。
该行为为 v1 现行实现；独立加性自发光属 PROPOSED 候选，触发条件为真实需求。
半透明混合 = UNSUPPORTED（无逐层混合项）。

### 4.5 平行光 【CONTRACT】

方向 = 归一化 (dir_x,dir_y,dir_z)（默认语义对齐参考引擎 (0,−1,1).unit）；
无距离衰减（全屏）；`d = max(0,N·(−dir̂))`；阴影沿 dir 的平面投影挤出
（2D 掩码，含全部遮挡属性）。LOW 档跳过平行光。

## 5. 射线阴影

### 5.1 线段测试 【CURRENT】

`V(P,L_p)=0 ⟺ ∃遮挡体: 线段 L_p→P 与棱柱 footprint×[0,H] 相交`。
实现=light FS `zcsr_ray_blocked`（AABB 三轴 slab，t∈(1e-4,1−1e-4)；
某轴 |D_j|<1e-6 时退化为原点在 slab 内判定）。数值边界：端点 ε 使
光点/接收面不自遮挡；退化线段（P=L_p）判定不受遮挡。
CPU 镜像入口 `seg_blocked` 的判据边界：密封多边形、平行射线、影子尖端公式
（§5.2，含 Lz=3/5 双光高与 near-H 长影边界）、退化段（P=L_p 不判遮挡）。

### 5.2 遮挡体参数语义

- ray 路径消费：footprint AABB + height（棱柱高度真实参与：光越低影越长。
  地面接收点（z=0）的阴影尖端由相似三角形给出。
  **坐标假设**：特例场景光源水平位置在 x_L=0，遮挡体远边在 x_max、
  高度 H。此特例下：
  `x_tip = x_max · L_z / (L_z − H)`，适用条件 `L_z > H`。
  **通用式**（光源不在 x=0 时）：
  `x_tip = x_L + (x_max − x_L) · L_z / (L_z − H)`。
  数值：H=2、x_max=3、x_L=0 时，L_z=3 → x_tip=9、L_z=5 → x_tip=5、
  L_z=2.1 → x_tip=63。边界：x=62.9 在内、x=63.1 在外。
  **勿把 x_L=0 特例误当通用式使用。**
- `factor/distance/reverse/self_shadow`：2D 挤出掩码路径消费
  （浓度/有限带/反向/自阴影填充）；ray 路径不消费（硬 1.0/无限楔）。
  平行光无论 ray 开关都走掩码路径。
- alpha 与遮挡分离：cutout 只决定 G-buffer 片元生死（§3.1），
  永不生成/裁剪遮挡几何。UNSUPPORTED：纹理 alpha 自动遮挡。

### 5.3 排序 【CURRENT 限制】

无深度附件 → painter's order（宿主远到近）。参考键
`q = k·(y−c_y) + z`（升序）仅适用于当前支持的简单非穿插几何；
`world_z` 单独不是通用深度；任意 2.5D 排序 = UNSUPPORTED。
（投影公式定屏幕位置，不定遮挡次序——两者不可混用。）

## 6. 阶段契约（Input→Transform→Output）

| 阶段 | 输入 | 输出 | 责任模块/符号 | 失败行为 |
|---|---|---|---|---|
| 投影 | 世界点+typed 相机 | gl_Position / 屏幕像素 | `camera_2d` / `camera_2_5d`、geo VS | 参数非法=false |
| G-buffer 写入 | 面+材质 | 四附件 | `glrender_l2d_geo` | 校验失败=false，无写入 |
| 阴影 | G1+光+遮挡体 | V 因子 | light FS `zcsr_ray_blocked` / `light2d` | 盒数由 max_occluders 与 GL 纹理上限约束，无固定截断 |
| 光累积 | G-buffer+光 | 光缓冲 RGBA16F | light program | emit 失败=false |
| 合成 | 光缓冲+G0+G3 | RGBA16F 线性 frame（present 再 LUT encode） | deferred/bloom FS | 目标绑定失败=false |

Light2D 路径的参数权威：相机参数（center/PPU，2.5D 另含 height_shear）→
本文 §1 + 对应相机头；alpha→§3.1 + geo 头注释；遮挡语义→§5.2 + `light2d.h`。
投影/逆变换公式实现归相机模块，geo VS 只消费相机 View；CPU forward 与 GLSL 片段
取入树生成产物、不另写第二份；CPU/GL 投影一致性与生成产物同步属本契约约束
（对应校验入口：`zcsr_gl_l2d_geo_readback`、`generated_projection_sync`；生成源 /
产物归属见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
其余 projection space（含 3D ortho / perspective）不在这条 Light2D 公式链内，
见 `SPACE_CONTRACT.md`。

## 7. 不变量与判据

| 条目 | 不变量 | 判据 / 约束位置 | 状态 |
|---|---|---|---|
| 投影往返 | 已知世界点恢复原坐标 | z=0 与已知 z 往返；校验入口 `light2d_math` | CURRENT |
| k-shift | Δk 只动屏幕（ay−by=Δk·z·p），世界不动 | k 增大→屏幕上移；校验入口 `light2d_math` | CURRENT |
| G1 Position | 世界 XYZ 非 gl_FragCoord | Position 由 geo FS 世界 varying 直传，禁止 `gl_FragCoord` 反推（§2.2） | CURRENT |
| Normal | 编码解码一致；支持域=朝上+轴对齐 | 支持域边界见 §2.3（D2：z 写而不读） | CURRENT |
| Alpha-cutout | <0.5 丢；=0.5 过（严格小于） | 阈值 0.5，严格小于；分支见 §3.1 | CURRENT |
| UV | 全区域/子矩形采样正确 | UV 约定见 §3.1 | CONTRACT |
| 光照方向 | max(0,N·L̂) 逐样例 | 公式见 §4.2，纯项无底薪 | CURRENT |
| 衰减 | r≥1 无第一项 | 边界见 §4.3；未知 env kind atten=0 fail-closed | CURRENT |
| 射线相交 | 密封多边形 + 边界 + 尖端双光高 + near-H 两侧 | 边界见 §5.1–§5.2（Lz=3/5、near-H 长影）；校验入口 `light2d_math` | CURRENT |
| 颜色空间 | Path A/B 都写 RGBA16F 线性帧；纹理采样器解码；tint 在 CPU 提交边界按域解码（线性入口直通）；present 仅一次 LUT encode | 约束见 §3.2；契约入口 `light2d_scene_lighting` / `scene_submit` | CURRENT |
| 合成目标 | 结果落统一线性 frame，不直写默认目标 | 约束见 §6 合成阶段 | CURRENT |
| 平行光 | sun 一等场景光照参数，`dir_z` 推影长 | 约束见 §4.5 | CONTRACT |

### 7.1 判据边界

CPU 镜像 `seg_blocked` 与 GLSL `zcsr_ray_blocked` 是两份实现，适用边界各自独立：

- CPU 镜像保证公式与边界关系成立；不构成与 GLSL `zcsr_ray_blocked` 逐行一致的证明。
- GLSL slab 公式、t 区间 `(1e-4, 1−1e-4)`、平行退化处理与 CPU 镜像按同一契约约束；
  GPU 落影区的直接像素判据不在当前契约范围内。

## 8. 契约要点

1. 世界→屏幕：§1.2（typed 相机模块持有实现，CPU forward / GLSL 片段取入树
   生成产物；见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
2. 几何→四附件：§2.2 生产者/消费者表。
3. Normal 支持域：§2.3（朝上+轴对齐；斜面=PROPOSED 触发条件）。
4. 线性化点：§3.2（几何提交边界唯一解码，G0 RGBA16F 线性）；输出编码：合成 FS 的
   `zcsr_color_pipeline` LUT，不是写死 `^(1/2.2)`。
5. 光方向/衰减/可见性/emissive：§4.2-4.4（合成表达式逐因子）。
6. 射线=线段（非无限射线）；遮挡体=footprint×[0,H] 棱柱（§5.1-5.2）。
7. 排序=painter's order（无深度测试），q 仅参考键（§5.3）。
8. 宿主接入约定：世界系、2.5D height_shear 参数归 `zcsr_camera_2_5d`、
   G-buffer 四通道、alpha-cutout 阈值、painter 排序责任、地面鼠标反投影。
