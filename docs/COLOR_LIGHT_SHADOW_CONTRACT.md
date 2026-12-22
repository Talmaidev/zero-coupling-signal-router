# COLOR_LIGHT_SHADOW_CONTRACT.md — frozen color / lighting / shadow contract (R0)

状态：已冻结（FROZEN）。
linear space 的完整定义（四个 closed render environment，每个环境自带 projection 与 shadow/palette/lighting）见
`docs/LINEAR_SPACE_ARCHITECTURE.md`。

## 1. Three-sentence definition

1. **Path A 与 Path B 都统一在线性域**；显示域只是输入/输出 encode，不是渲染运算域。both pipelines write 同一个 RGBA16F 线性帧，最终只 encode 一次。
2. **Alpha 是 coverage，不是颜色**；不得把 shadow、occlusion、AO 塞进 alpha/ARGB。
3. **shadow 是逐光可控的标量 visibility**；没有直接光就没有 direct shadow，但 AO、烘焙 shadow、贴花可以独立存在。

## 2. Color domain

| 数据 | 输入域 | decode 点 | 存储/运算 | 输出 |
|---|---|---|---|---|
| Path A sprite/UI | display domain | DISPLAY texture sampling 器 decode；tint/常量在 CPU submit boundary decode | RGBA16F linear frame | 全帧 LUT 一次 encode |
| Path B constant albedo | display domain | CPU submit boundary（renderer zcsr_color_pipeline） | G0 RGBA16F linear | linear compositing → frame → LUT |
| Path B DISPLAY texture | display domain | 采样器硬件 decode（sRGB8） | G0 linear | 同上 |
| Path B SRGB texture | sRGB | 采样器硬件 decode | G0 linear | 同上 |
| Path B LINEAR texture | linear | 不 decode | G0 linear | 同上 |
| Path B tint DISPLAY | display domain | CPU submit boundary（renderer zcsr_color_pipeline） | linear 相乘 | 同上 |
| Path B tint LINEAR | linear | 不 decode | linear 相乘 | 同上 |
| Emissive（仅 Path B zcsr_light2d） | linear HDR | 无 | G3 RGBA16F | 同上 |
| 光颜色 | linear | 无 | 光累积 RGBA16F | 同上 |

规则：

- 每个颜色通道只允许一次 decode。DISPLAY texture 由采样器 decode，DISPLAY tint/常量在 CPU
  submit boundary decode；其他组合分别 decode 后在线性域相乘。可选 recolor/glow/emissive/rim
  仍按各自固定域在 shader decode，但没有按对象选择 γ/线性的分支。
- G0 是 `GL_RGBA16F` 线性 albedo，采样时没有隐式 sRGB decode。
- composite `lit = albedo * (emissive + light + ambient * ambient_scale)`，再 `exposed = lit * exposure`，再 `mapped = exposed/(exposed+1)`；zcsr_light2d composite 只输出线性 `mapped`。
- Path A 与 Path B 共享线性帧和最终 LUT encode；区别只在提交模型、lighting 和 sorting。
- normal 图、mask、粗糙度是数据，不是颜色；必须声明 LINEAR 且不得做 sRGB decode。

### 2.1 Capability gate (R5)

- `zcsr_gl_create` 在上下文 current 时探测一次并缓存：
  - `GL_MAJOR_VERSION/GL_MINOR_VERSION`（桌面 `core_33`、GLES `gles3`）；
  - `GL_MAX_COLOR_ATTACHMENTS` / `GL_MAX_DRAW_BUFFERS`（`mrt4`）；
  - 真实 1×1 `RGBA16F` FBO 完整性（`float_color_buffer`）。**统一线性帧要求它为真**：
  `zcsr_gl_create` 在 frame target 初始化时失败即返回 NULL，不允许 Path A 退回显示域直写。
  - 真实 1×1 `SRGB8_ALPHA8` FBO 完整性（`srgb8_color_buffer`）。Path A 的窗口帧不依赖它；
  DISPLAY 离屏目标依赖它才能启用 `GL_FRAMEBUFFER_SRGB`。
- `zcsr_light2d_create` 在 `max_quality >= HIGH` 时必须同时满足
  `(core_33 || gles3) && float_color_buffer && mrt4`；否则返回 NULL 并输出
  `[zcsr_light2d] deferred path requires ...`，不得留下半初始化的 G-buffer。
- 不提供“RGBA8 冒充线性 G-buffer”的自动降级：G1 position、G3 emissive 和光累积都依赖
  float，RGBA8 会静默改变几何/亮度语义。没有 float 颜色附件时，renderer 创建失败，
  不得把 LDR profile 写成“统一线性已完成”。
- `srgb8_color_buffer` 不是“可选诊断”了：它是 DISPLAY 离屏 render target 的能力门；
  窗口 Path A 仍只要求 `float_color_buffer`。
- 公开 target API 也执行同一格式门：`zcsr_gl_l2d_target_create` 只接受恰好 4 个附件，
  且格式精确为 `RGBA16F, RGBA16F, RGBA8, RGBA16F`；任何 RGBA8/SRGB8 albedo 或少于
  4 个附件在 GL 分配前直接返回 false。composite side 不再替调用方“猜”格式。
  interface 符号：`zcsr_gl_l2d_target_create`；负向 target 用例见 `test_glrender.c`。
- LIT 几何入口只接受当前 FBO 是本 renderer 的合法 G-buffer：
  `zcsr_gl_l2d_geo_begin_2d` / `zcsr_gl_l2d_geo_begin_2_5d` 查询
  `GL_FRAMEBUFFER_BINDING`，不合法直接 false；默认
  framebuffer 下不会静默把 face 画进错误目标。criterion 符号：`zcsr_gl_l2d_gbuffer_is_bound`；
  unbound/bound 用例见 `test_glrender.c`。
- color pipeline boundary：zcsr_light2d 的输入 decode 固定为内置 sRGB，只有输出 `to_display`
  可替换；`zcsr_gl_l2d_set_color_pipeline` 校验 `to_linear` 与默认 sRGB 一致，否则
  拒绝。criterion 符号：`zcsr_l2d_pipeline_input_is_srgb`；接受/拒绝用例见 `test_glrender.c`。

### 2.2 Selective recolor and additional layers (Path A instance)

- `zcsr_color_transform` 是实例级可选 transform；零初始化等价于不改变旧 tint 行为。
- 顺序固定：旧 tint/mode → selective HSV hue remap → material-masked OKLab chroma ramp → chroma/value conditioning → additive glow → HDR emissive core → alpha-rim shell。
- selective hue 只改色相，不洗整张图：HSV 饱和度 ≤0.02 的近白/近黑像素不参与；`hue_width` 是中心半宽，
  边缘按 1.5× 羽化。源色相范围内的相对色相按 0.15 系数压缩到目标色相范围（上限 10°），避免绿→红时黄绿像素
  被固定角度 shift 推成洋红。这样高光和描边保持原画，主色仍落到目标色系。
- ramp 是共享 1D atlas 的一行，按线性亮度采样；一个 atlas 可同时承载火焰（黑→红→橙→黄）、冰（深蓝→青→白）、
  紫火、黑火等多条色阶。`ramp_mode=0` 是旧的全 RGB 行替换；`ramp_mode=1` 在 OKLab 中只替换 a/b，
  保留源 L，必要时用 `ramp_luma` 微量混合目标 L。**保留源 L 是图层渐变不被洗平的关键**：
  同一 material 的高光、暗部、轮廓仍按原画分开，只是色度被 material 梯度接管。
  `ramp` 权重还要乘以 hue 源色相范围命中权重：紫色烟雾转冰蓝时，黄绿茎不参与 ice ramp。
  ramp 必须是 Path A DISPLAY texture，binding interface `zcsr_gl_set_color_ramp`。
- chroma/value conditioning 是低饱和源的补偿：`sat_boost` 把 S 推向 1、`sat_floor` 设下限，
  `value_gain` 乘 V（可为负，用于黑火压缩）、`value_contrast` 围绕 0.5 调整 V。四项零初始化即关闭；
  只有 hue 源色相范围命中的像素参与，白色高光不会被染色。
- additive glow 在 hue/ramp/chroma 之后按 sprite alpha 叠加显示 RGB，专用于“命中 +B”和火焰/黑火的低强度光晕；
  它不替换 texture，所以轮廓、透明喷雾和明暗结构不变。
- HDR emissive 是独立于 glow 的 material 层：按**源 texture 的高亮核心**加权，颜色可以 >1，写入 RGBA16F 后
  由最终 `zcsr_gl_frame_encode` 做一次 HDR tonemap 再采样 LUT；不再在各 sprite shader 里 clamp。
  这解决“ADD 只有 0..1、HDR 火光会被压成白块”的问题。
- alpha-rim 是独立的霜边/能量边：从 alpha 轮廓的 1px 内外差提取边缘带，只加边缘，不覆盖内部渐变。
  硬切图只有抗锯齿边会出霜边；需要宽霜边时仍应由美术提供独立霜层/normal 层。
- **资产侧既有变体优先**：数据侧已有完整的冰/火变体时，先在资产表解析既有变体 ID（如
  `variant_ice → source_ice`、`variant_winter → source_winter`、`variant_fire → source_fire`），
  命中后 `recolor` 归零，不做任何推导染色；推导链只用于没有既有变体的资产。
- 需要“蓝果 + 绿叶”这类同色系分离时，必须由资产侧提供 fruit/leaf mask 或分层图；单靠整图 hue
  无法区分同为绿色的果实与叶子。这是能力 boundary。
- 粒子火焰/黑火属于 VFX 层：sprite material 可表达“暗底 + 紫红边缘 + HDR 自发光”；独立粒子发射器、
  扭曲、寿命曲线属单独 VFX pass，不在本 contract 内。

覆盖 boundary：本 contract 覆盖 Path A 实例；`zcsr_gl_sprite`/quad non-instance pipeline、Path B 与离线 `image` 不在覆盖域。
当前 transform 为 HSV + OKLab chroma ramp + S/V conditioning，不是逐 RGB 3D LUT/palette remap。

## 3. Alpha

- Alpha 只表示像素覆盖/不透明度，不参与光颜色加法。
- Path B 的 G-buffer 不做通用 semi-transparent blending；alpha < 0.5 的纹素直接 discard（cutout v1）。
- shadow 不是 alpha：shadow mask 是独立的 R8/单通道标量缓冲。
- ARGB packing 不得承载“颜色 + shadow + 高度”混合语义。

## 4. Lighting

- ambient `ambient_r/g/b` 是线性 radiance；`ambient_occlusion` 只乘 ambient，不乘直接光。
- 曝光 `exposure` 是正的线性缩放，在 tonemap 前应用。
- 太阳是 scene lighting parameters `zcsr_light2d_scene_lighting` 的一等 parallel light，不是普通局部 point light：
  - 无位置、半径、decay；
  - 方向 `dir_x/y/z` 是归一化传播方向，向下时 `dir_z < 0`；
  - 颜色 RGB 线性，`intensity` 为强度；
  - 在局部光之前提交，且不占用 zcsr_light2d 的 light slot。
- `zcsr_light2d_scene_lighting`（旧名 `light2d_environment`）只是 host 场景 lighting
  参数输入（ambient / exposure / AO / sun），**不是**render environment contract 所有者；projection identity 与
  S/P/L 公式选择唯一归四个封闭 linear_env，经 Coordinator 选定。
- LOW/MEDIUM forward pipeline 明确忽略太阳；HIGH/ULTRA deferred pipeline 消费太阳。不是静默丢弃。

## 5. Shadow

- 直接光 shadow 是逐光标量 visibility：`light_visibility = 1 - mask`，只乘该光的贡献。
- 没有直接光就没有 direct shadow。关闭太阳/point light 后，其直接 shadow 必须一起消失。
- AO 是环境项，独立于直接光；contract 提供全局 `ambient_occlusion`，逐像素 AO coverage mask 不在本 contract 内。
- 烘焙 shadow/贴花属于 material 或独立 texture 层，不占用直接光 shadow mask。
- parallel light shadow 长度由 `dir_z` 推导：`L = occluder_height * |dir_xy| / |dir_z|`，`shadow_length_scale` 只做产品缩放。
- `dir_z -> 0`（水平光）时长度退化为无限，使用显式上限；不得把 `dir_z` 只用于 NdotL 而让影长固定常数。
- 逐 occluder 显式 `distance > 0` 时优先于几何推导，用于墙体带状 shadow。

## 6. Camera adaptation

- `zcsr_scene`：x/z 为地面，y 为高度。
- zcsr_light2d：x/y 为地面，z 为高度。适配为 `(x, z, y)`。
- 3D ortho camera（`zcsr_camera_3d_ortho`）支持切片：`yaw = 0`、`roll = 0`、`pitch in (0, 90]`。
- 桥接到 2.5D 剪切 camera（受限近似适配器，不是精确/等价桥接）：`ppu = view_h / (2 * ortho_size)`；`height_shear = cot(pitch)`；`center_x = target_x`；`center_y = target_z - cot(pitch) * target_y`。该组合只令横向（x 方向）与 3D ortho 一致，地面纵深与高度相对 3D ortho 差 `1 / sin(theta)`（45° 约 1.414，20° 约 2.92）。
- 2.5D shear camera 只有一个各向同性 ppu，这是当前单标量 `px_per_unit` camera 的能力 boundary（不是代码 bug）；俯视 orthographic camera 的 depth 透视压缩是近似；非零 yaw/roll 必须拒绝，不得静默错投。`pitch = 90°` 为合法端点，`height_shear = 0`（纯顶视）。
- canonical entity quad 由 `zcsr_scene_entity_world_quad` 唯一生成；Path A、Path B、occluder 不得各写一套 rectangle 展开。

## 7. 3D Tier 0 addendum

The 3D path is separate from the zcsr_light2d G-buffer but shares the same linear
working frame and final `Q`:

- `gl_render3d.h` writes the shared RGBA16F frame; `zcsr_gl_present/read_rgba`
  encodes once. There is no second gamma or per-3D encode.
- DISPLAY/SRGB 3D textures decode in the sampler (`GL_SRGB8_ALPHA8`); LINEAR
  3D textures pass through (`GL_RGBA8`). Base color, tint, lights, ambient,
  clear color, palette grade, and exposure are linear inputs; the API does not
  auto-decode display values on this path.
- The carrier consumes the backend-neutral `zcsr_linear_space_3d_binding`:
  view/projection, camera position, shadow, palette and lights all come from
  the binding. The env identity (`env_id`) is carried in the binding and was
  set by the Coordinator-selected closed environment; the GL path does not
  re-derive a view/projection from eye/target/up and keeps no second S/P/L
  definition. Per `env_id` the strategy is: 3D_ORTHO — parallel light +
  albedo*tint + PCF; 3D_PERSPECTIVE — point/spot 1/r² + spot smoothstep +
  grade + PCF. An unknown/invalid binding fails closed before any GL state is
  modified; there is no 2D/3D cross-assembly.
- The binding light list is bounded and explicit: parallel (directional),
  point, and spot. Point/spot use squared-inverse distance; spot uses the
  travel direction as its cone axis. The one Tier 0 shadow map is directional/
  orthographic; when shadows are enabled, all active light kinds sample it,
  including point and spot. The env light policy (3D_ORTHO: parallel
  only; 3D_PERSPECTIVE: point/spot only) is enforced by the binding validator.
- Exposure is a positive linear multiplier before the single encode. Palette
  grade mixes linear albedo/tint with a linear grade color; it is not a
  per-object gamma branch.
- The optional PBR-lite path is metallic-roughness direct-light only: base
  color is linear, F0 uses a linear dielectric constant, and ambient remains a
  linear diffuse term. There is no IBL, no environment map, and no per-pixel
  texture set for metallic/roughness in Tier 0. Tier 0 also has no emissive
  input uniform or mesh field; the Emissive entry in §1 belongs to Path B
  zcsr_light2d/G3 only. The 3D frame currently multiplies exposure and writes the
  linear frame without a tonemap shoulder; `x/(x+1)` shoulder is a zcsr_light2d
  deferred-composite behavior, not a 3D Tier 0 implementation.
- Transparent instances blend after opaque instances and are sorted
  back-to-front by view-space instance depth. This is per-instance sorting,
  not per-triangle order-independent transparency.

本 addendum 的 criterion 由以下测试条目覆盖：`zcsr_glrender_3d_scale_test`、
`zcsr_glrender_3d_shadow_test`、`zcsr_linear_space_production`：sRGB/linear 3D texture
roundtrip, exposure, per-instance tint, palette grade, point/spot contribution,
directional shadow, depth, scene culling, PBR-lite shading, transparent blend,
distance LOD selection.

## 8. Acceptance criteria

| 编号 | 断言 | 测试 |
|---|---|---|
| C-01 | 默认场景 lighting ambient=0.03、exposure=1、AO=0、sun off | `light2d_scene_lighting` |
| C-02 | 非法 exposure/AO/负颜色/零方向被拒绝 | `light2d_scene_lighting` |
| C-03 | sun 转 parallel，无位置/decay，方向归一化 | `light2d_scene_lighting` |
| C-04 | scene→zcsr_light2d 轴映射与 canonical quad | `scene_submit` |
| C-05 | yaw/roll 拒绝、pitch/cot/ppu 正确 | `scene_submit` |
| C-06 | HIGH/ULTRA deferred 能力门不满足时 `zcsr_light2d_create` 返回 NULL，不留半初始化 G-buffer；非法输入在 rejection path 上不写输出 | §2.1 能力门负向用例（`test_glrender.c`） |
| C-08 | 线性帧灰阶往返 + 50% 黑叠白得到显示域 ~188 | `zcsr_glrender` 的 `unified linear frame round-trip and linear blending` |
| C-09 | 绿→红 selective hue、白→蓝 legacy ramp、黑+蓝 glow、灰紫→高饱和青 chroma conditioning、OKLab chroma ramp 保留明暗、HDR emissive 最终 tonemap 均按预期出像素 | `zcsr_glrender` 的 `selective hue remap, shared ramp atlas, additive glow, chroma conditioning` |
