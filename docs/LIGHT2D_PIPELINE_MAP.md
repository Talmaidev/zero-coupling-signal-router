# LIGHT2D_PIPELINE_MAP.md — pipeline structure, file ownership, and boundaries

接入者读 `LIGHT2D_INTEGRATION.md`，数学约定读
`LIGHT2D_MATH_MODEL.md`。引用以符号/阶段/module为准。

---

## 1. Pipeline A: build, initialization, and graphics context

- 构建目标：camera、zcsr_light2d、zcsr_glrender、sprite 等各自作为独立 `zcsr_module()`
  目标（根 CMakeLists 的 `zcsr_module()` GLOB CONFIGURE_DEPENDS 收集
  `modules/<name>/*.c`）；2D/2.5D camera分别归 `camera_2d` / `camera_2_5d`
  module，测试经 target_link_libraries 链接，不直编单个 camera.c。
- 初始化顺序：`zcsr_gl_create` → platform → core →
  instanced → `zcsr_gl_l2d_init`（编译 radial/deferred/bloom/shadow/light
  五个 program、缓存 uniform、建 fsq VAO/VBO），任一失败按逆序回滚。
- geo 资源**不在** create 时初始化：`geo_begin_2d` / `geo_begin_2_5d` 首次调用时 `geo_ensure`
  惰性创建 6 套 program+VAO/VBO（2D / 2.5D × flat color / texture / normal map；各套 VS 嵌入
  对应camera的生成 GLSL 宏与生成头），任一失败整组回滚重试。
- failure path：shader 编译/链接失败 → 日志 + 返回 false →
  create 返回 NULL；调用方若忽略返回值继续画，GL 不会崩溃而是静默无渲染。
- 环境依赖：GL 3.3 Core（WGL/EGL/Cocoa backend各一个文件）；MRT/浮点附件
  由 target_create 检查 completeness，失败干净报错。

## 2. Pipeline B: camera and coordinate projection

### 2.1 Camera module (single formula ownership)

| Pipeline | module | 关键 API |
|---|---|---|
| 2D | `camera_2d` | `zcsr_camera_2d_init` / `view_make` / `world_to_px` / `px_to_world` / `world_to_px_size` |
| 2.5D | `camera_2_5d` | `zcsr_camera_2_5d_init` / `view_make` / `world_to_px` / `px_to_world_at_z` / `px_to_world_ground` / `world_to_px_size` |

- projection前向：
  ```
  sx = (x − cx)·ppu + W/2
  sy = H/2 + (y − cy)·ppu          (2D，k = 0)
  sy = H/2 + (y − cy − k·z)·ppu    (2.5D，k = height_shear)
  ```
- inverse transform：2D `px_to_world` 恒为地面 z=0 unprojection；2.5D 区分已知高度
  `px_to_world_at_z` 与地面 `px_to_world_ground`（鼠标语义，Math Model §1.3）。
- 两个camera module互不 include 对方头、不复用共享公式；各自是独立类型boundary。

### 2.2 Light2D binding and render environment contract

- render environment contract由 Coordinator 从四个 `zcsr_linear_env` 选择；Light2D 只接收
  最小 `zcsr_light2d_env_input`，kind 仅 `ZCSR_LIGHT2D_ENV_2D=0` /
  `ZCSR_LIGHT2D_ENV_2_5D=1`，无 LEGACY、无旧公式回退。
- `zcsr_light2d_set_camera_2d(ctx, const zcsr_camera_2d*)` /
  `set_camera_2_5d(ctx, const zcsr_camera_2_5d*)` 存活指针；camera type必须
  与 env kind 匹配，错配在 setter 与 `begin_lighting` 阶段 fail-closed。
- Coordinator id → Light2D env kind 的映射助手
  `zcsr_light2d_env_kind_from_linear_env` 声明在
  `include/zcsr/linear_space/light2d_bridge.h`；`light2d.h` 不 include
  任何 `linear_space` 头。

### 2.3 GL geometry carrier

- 入口：`zcsr_gl_l2d_geo_begin_2d(renderer, const zcsr_camera_2d*)` /
  `zcsr_gl_l2d_geo_begin_2_5d(renderer, const zcsr_camera_2_5d*)`。
- geo 各 program：begin 阶段从camera View 喂 u_cam/u_ppu/u_k/u_view
  （视口取实时 GL_VIEWPORT；2D k=0，2.5D k=height_shear）——**begin 时
  camera快照生效一帧**，begin 之后改camera下一帧才进 shader。
- carrier不选环境、不调工厂、不定义第二份projection formula；CPU forward 与 GLSL 片段均来自
  `include/zcsr/generated/` in-tree artifact（见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
- sprite：`zcsr_sprite_draw` 用 `const zcsr_camera_2d*` 走 2D typed
  `world_to_px` / `world_to_px_size`；`zcsr_sprite_draw_at_height` 用
  `const zcsr_camera_2_5d*` 提交带高度精灵。
- projection generation mechanism：生成脚本 + `projection/*.proj.json` + 入树
  `include/zcsr/generated/*`，无 C/GLSL 手写副本 fallback，ownership见
  `docs/PROJECTION_SOURCE_CONTRACT.md` §6。
- Light2D CPU shadow/occluder pipeline（`light2d.c` 自shadow与occluder多边形 footprint、
  light source位置屏幕落位、occluder edge屏幕侧别测试）经内部 `zcsr_l2d_ground_project` 消费bound strongly typed
  camera的 `world_to_px` 正演：2D 调 `zcsr_camera_2d_world_to_px`，2.5D 调
  `zcsr_camera_2_5d_world_to_px(..., wz=0)`；无匹配camera或非有限时 fail-closed、不写 out。
  无并列第二份平面仿射；仅 `zcsr_l2d_camera_ppu` 保留用于世界单位 → px 的shadow长度换算
  （屏幕空间 helper）。
  视口始终取 ctx 自身 `width/height`：helper 调正演前复制camera为局部并覆盖 `view_w/view_h`
  （2D/2.5D 同）；camera type与 env kind 错配在 setter 与 `begin_lighting` 阶段 fail-closed。
  projection formula正演仍归camera module与generated artifact。

## 3. Pipeline C: flat-color geometry input

- contract：`zcsr_gl_l2d_geo_begin_2d` / `geo_begin_2_5d` / `face` / `end`
  （`gl_render_l2d_geo.h`）。
- 实现：`glrender_l2d_geo.c`——2D / 2.5D 各一套flat color program（VS 嵌入对应camera的
  生成projection macro + 世界 varying，FS 四路输出），VAO/VBO 6 vertex（pos3+normal3），每 face
  上传+一次 glDrawArrays(GL_TRIANGLES,0,6)。
- 角点：boundary顺序 4 点，拆 (0,1,2)+(0,2,3)。normal=整面一个世界轴normal。
- 错误行为：active 门卫 + 浮点 isfinite 校验 + 嵌套 begin 拒绝；
  失败返回 false，GL 状态由 begin/end 配对保证。
- 与texture pipeline共享：begin/end 状态机、camera uniform、G-buffer binding responsibility
  （都不碰 FBO）；独立：program、VAO/VBO、FS（flat color uniform vs texture sampling
  +cutout）。

## 4. Pipeline D: texture geometry input

- contract：`zcsr_gl_l2d_geo_tex_face`（同头文件；UV v0=图像顶、cutout<0.5、
  DISPLAY texture由 sRGB8 采样器decode，display tint 在 CPU 提交boundarydecode一次后
  FS 只做线性 `texel*tint`，emissive 不走texture——细节见 INTEGRATION §5 与
  MATH_MODEL §3.2）。
- 实现：2D / 2.5D 各一套texture program（VS 嵌入对应camera的生成projection macro + uv
  attribute；FS 不做texture/线性域分支，`if (rgba.a < 0.5) discard;`），独立
  VAO/VBO（8-float vertex），texture binds unit 0（begin 存 GL_ACTIVE_TEXTURE+unit0 bind，
  end 成对恢复）。
- handle解析：`zcsr_gl_find_tex` → entry->id；无效handle在任何 GL 调用前返回 false。
- 6 套 program（2D / 2.5D × flat color / texture / normal map）camera/视口 uniform 由
  `geo_begin_2d` / `geo_begin_2_5d` 同步设置；`geo_ensure` 要求当前camera所属的三套
  program 齐备，否则整组回滚，下次 begin 重试。
- discard 与四附件一致性：被丢fragment对所有 attachment 都不写，下层表面
  （painter 先序）数据完整。

## 5. Pipeline E: G-buffer and material data

创建/bind/销毁：`ext.c` `target_create/resize/destroy`（事务式 resize）；
`gbuffer_begin` 清屏——Albedo/Emissive 零、Position (0,0,65504) 远哨兵
（空气不受光）、Normal (0.5,0.5,0,1)=中性朝上。

| 附件 | 格式 | producer | consumer | 备注 |
|---|---|---|---|---|
| 0 Albedo | RGBA16F | geo 两 FS（写入前完成唯一次decode） | composite FS（采样即线性，无隐式decode） | 线性 albedo，可保留 >1 |
| 1 Position | RGBA16F | geo FS（世界 varying） | light FS（距离/ray） | 清屏远哨兵=空气 |
| 2 Normal | RGBA8 | geo FS（n*0.5+0.5） | light FS（**只读 xy**） | **D2：z 写而不读** |
| 3 Emissive | RGBA16F | geo FS（uniform） | composite FS（直加入受光项） | v1 非texture |

**D2 精确结论**：写入 `vec4(n*0.5+0.5,1)`（z 有值）；lightingdecode
`xy*2−1`，xy=(0,0)→朝上 (0,0,1)，否则 normalize(nx,ny,0)。
当前正确支持：朝上面、平面内立面（轴对齐类）。slope：z 分量在lighting时
被丢弃 → diffuse按其在in-plane projection计算（错误方向贡献）。
调试窗格若显示**完整 3D**（含 z），仅供诊断。
触发改造条件：出现slope/曲面需要正确 N·L 时——升级=lightingdecode改 3D +
geo contract放开 normal 校验，G-buffer 格式不变。
discard 的附件一致性：cutout 在 FS 最前，四附件同生同灭，无部分写。

## 6. Pipeline F: light input and lighting calculation

- contract：`zcsr_light`（`light2d.h`）——x/y/height（世界）、radius/decay、
  dir_xyz+type（POINT/PARALLEL）、rgba（a=逐光强度）。
- 实现状态：
  - point light（含高度/强度/decay）：CURRENT。
  - ray_shadows point light：CURRENT。
  - parallel light：CONTRACT（sun 一等ambient、`dir_z` 推导影长、LOW 档跳过）。
  - 2D extruded shadow-mask pipeline（shadows=on, ray=off）：CURRENT。
- 消费链：light FS 采样 G-buffer Position/Normal/Shadow；
  多光 BLEND ADD 累积进光缓冲（RGBA16F，25/50/100% 缩放）；无固定数组上限
  （逐光 draw-call 累积）；无sorting问题（加法交换）。
- ambient/曝光/AO 与 x/(x+1) tonemap 在composite FS；显示 LUT encode 只在
  `present/read_rgba` 一次执行——Math Model §3.2 记录实际顺序；albedo 的
  线性化在texture sampling器/提交boundary完成，G0 采样不再decode。

### 6.5 Scene lighting parameters and sun

- 数据：`zcsr_light2d_scene_lighting`（`light2d.h`）：ambient RGB、exposure、
  global AO、sun。纯逻辑在 `modules/light2d_scene_lighting`，无 GL。它是
  host输入参数，不是render environment contract所有者；render environment contract唯一归四个 `zcsr_linear_env`。
- sun 转 `ZCSR_LIGHT_PARALLEL` 后与局部光同循环提交，但不占light slot；
  `cast_shadow=false` 时跳过其shadow mask。
- parallel light影长：`height * |dir_xy| / |dir_z| * shadow_length_scale`；
  `dir_z -> 0` 退化为显式上限。逐occluder `distance > 0` 优先。
- LOW/MEDIUM forward pipeline明确忽略太阳。

## 7. Pipeline G: ray shadow and occluders

- data-flow pipeline：occluder（世界单位凸多边形+属性）存 ctx 调用方缓冲 →
  draw_high 把所有已注册occluderpacking为 footprint AABB+height，上传到
  renderer 的 RGBA32F texture（每盒 2 texel，容量 = `max_occluders`）→
  light FS 用 `u_BoxCount` 逐fragment slab 测试（t∈(1e-4,1−1e-4)）。
- CPU mask pipeline并存：`zcsr_l2d_emit_occluders`（`light2d.c`）按属性选择
  边/面，挤出进 R8 mask（MAX 混合），lighting FS 5-tap 采样。ray 与 mask
  的选择：point light + ray_shadows → FS ray；parallel light（无论 ray 开关）→ mask。
- ray traversal pipeline使用occluder footprint AABB + height，不使用 `factor/distance/reverse/
  self_shadow`；这些逐occluder属性只作用于 2D extruded shadow mask。two pipelines' semantic difference
  在 `LIGHT2D_INTEGRATION.md` 的限制清单中声明。
- alpha 与occlusion分离：texture alpha 永不生成occluder。

## 8. Pipeline H: composite, post-processing, and window presentation

pass 顺序（HIGH）：shadow mask（每光）→ 光累积缓冲（ADD，逐光）→
**bind 统一线性 frame（RGBA16F）**→ deferred 或 bloom FS 全屏composite →
host HUD/Path A → `present` 的 LUT encode → 窗口。状态：composite用 OPAQUE blend；
gbuffer/lightbuf/shadow 各自 FBO 切换都经 begin/end 配对或explicit rebind。
调试窗格：在composite之后画，会临时改 viewport+disable blend，自己恢复；
rebind before sampling G-buffer（end_lighting 的 state_pop 会清 4-8 单元）。
LOW 档：无 G-buffer，加法光斑直接叠在host画面上（调试级）。
bloom：composite变体（9-tap 亮度门控），options.bloom 切换。
gamma/tonemap：composite FS 线性采样 → exposure → x/(x+1) → 线性
`vec4(mapped,1.0)`；显示 LUT 只在 `present/read_rgba` 执行一次，无独立后处理 pass。

## 9. Pipeline I: resource lifetime and GL state

| 资源 | 创建 | 所有者 | 销毁 | 失效行为 |
|---|---|---|---|---|
| renderer 本体 | host buffer | host | zcsr_gl_destroy | — |
| G-buffer MRT | zcsr_light2d create | ctx | ctx destroy / resize(事务) | resize 失败保留旧目标 |
| 光/影累积缓冲 | ext ensure_* | renderer | renderer destroy | 自动重建 |
| geo program/VAO/VBO×6（2D / 2.5D × flat color / texture / normal map） | geo_ensure 惰性 | renderer | core_destroy→cleanup | 部分失败整组回滚重试 |
| hosttexture | host create | **host** | host destroy | tex_face 拒绝并 false |
| occluder数据 | host调 add_occluder | ctx 调用方缓冲 | clear/ctx destroy | — |
| camera | host栈/成员 | **host**（活指针） | host | lifetime须覆盖 ctx 使用期 |

GL 状态contract表：见 LIGHT2D_INTEGRATION.md §6，本表不重复。
跨pipeline污染风险：geo begin/end 配对之外无状态泄漏点；dbg 窗格自恢复；
composite前后 blend 模式均显式设置。

## 10. Pipeline J: debugging, integration, and host hookup

- 校验入口：`tests/audit/` 下 `test_light2d_a.c`、`test_light2d_b.c`、
  `test_linear_space_production.c`；`tests/` 根下 `test_light2d_math.c`、
  `test_light2d_scene_lighting.c` 等；CTest 名与链接关系见 `tests/CMakeLists.txt`。
- ray intersection的 CPU 镜像criterion见 Math Model §5.1 / §7.1；GPU 落影像素不在当前contract范围内（§14）。
- host集成限制：几何阶段专属调用、painter sorting责任、q 键限制——
  INTEGRATION §4/§7。

---

## 11. File groups (group → files)

1. **公共contract**：`include/zcsr/light2d.h`、`gl_render_light2d_ext.h`、
   `gl_render_l2d_geo.h`、`camera_2d.h`、`camera_2_5d.h`、`camera_3d_ortho.h`、
   `camera_3d_persp.h`、`sprite.h`、`linear_space/coordinator.h`、
   `linear_space/light2d_bridge.h`、`linear_space/runtime_binding.h`
2. **camera与projection**：`modules/camera_2d/camera_2d.c`、
   `modules/camera_2_5d/camera_2_5d.c`（各自独立类型boundary；被 geo、sprite、
   zcsr_light2d、测试消费）
3. **几何输入**：`modules/glrender/glrender_l2d_geo.c`；`modules/sprite/sprite.c`
   （typed cameraprojection，共享组 2）
4. **G-buffer 与material**：`glrender_l2d_geo.c`（FS 写入方，共享组 3）+
   `glrender_light2d_ext.c` 的 target_*/gbuffer_begin（创建清屏方，共享组 6）
5. **light source与lighting**：`modules/light2d/light2d.c` + `glrender_light2d_ext.c` 的
   light program
6. **shadow与occlusion**：`light2d.c`（emit_occluders/packing）+ ext.c（shadow
   program/mask RT + light FS 的 `zcsr_ray_blocked`）
7. **composite与显示**：ext.c（deferred/bloom program、lightbuf、
   bind_default_target）+ `glrender.c`（create/destroy 编排）
8. **renderer内部资源与lifetime**：`glrender_internal.h`、`glrender_core.c`
   （texture表/white tex/geo cleanup 挂点）、`glrender.c`
9. **测试与host**：`tests/test_light2d_math.c`、`tests/audit/` 下其它校验夹具
10. **构建与配置**：`CMakeLists.txt`、`windows/zcsr.rc`
11. **文档**：LIGHT2D_INTEGRATION.md、LIGHT2D_PIPELINE_MAP.md、
    LIGHT2D_MATH_MODEL.md

## 12. Render data-flow diagram

```mermaid
flowchart LR
  subgraph HOST[host帧]
    CAM[typed camera活指针 camera_2d / camera_2_5d] --> GEO
    GEO[geo_begin_2d / begin_2_5d / face / tex_face / end] -->|世界角点+normal+material| GB
    L2D[zcsr_light2d begin_geometry] --> GB
  end
  GB[G-buffer MRT: Albedo RGBA16F linear / Position RGBA16F 世界 / Normal RGBA8 / Emissive RGBA16F]
  OCC[occluder footprint+H] --> SH[shadow: point light=FS slabray / parallel light+属性=2Dmask挤出]
  LIGHTS[zcsr_light 3Dpoint light/parallel light] --> LB[光累积 RGBA16F ADD]
  GB --> LB
  SH --> LB
  LB --> COMP[composite: bind 线性 frame → linear G0×(emissive+ΣL_iV_i+L_amb) → x/(x+1) → 线性 vec4]
  COMP --> FRAME[RGBA16F 线性帧]
  FRAME --> ENC[present: zcsr_color_pipeline LUT 一次 encode]
  ENC --> WIN[默认窗口目标]
  FRAME --> HUD[Path A HUD 同一线性帧]
```

## 13. File dependency diagram

```mermaid
flowchart TD
  INTEG[LIGHT2D_INTEGRATION.md / MATH_MODEL / PIPELINE_MAP] -.文档.-> SRC
  subgraph SRC[源码]
    GH[gl_render_l2d_geo.h] --> GEOC[glrender_l2d_geo.c]
    CH2D[camera_2d.h] --> C2DC[camera_2d/camera_2d.c]
    CH25[camera_2_5d.h] --> C25C[camera_2_5d/camera_2_5d.c]
    CH2D --> GEOC
    CH25 --> GEOC
    CH2D --> SPRC[sprite/sprite.c]
    CH25 --> SPRC
    LH[light2d.h] --> LC[light2d/light2d.c]
    EH[gl_render_light2d_ext.h] --> LC
    EXTC[glrender_light2d_ext.c] --> LC
    IH[glrender_internal.h] --> GEOC
    IH --> EXTC
    COREC[glrender_core.c] -->|destroy→geo_cleanup| GEOC
    GRC[glrender.c] --> COREC
    GRC --> EXTC
    GRH[gl_render.h] --> SPRC
  end
  C2DC -.2D camera权威.-> GEOC
  C25C -.2.5D camera权威.-> GEOC
  C2DC -.-> LC
  C25C -.-> LC
  C2DC -.-> SPRC
  C25C -.-> SPRC
```

- 参数唯一权威数据源：camera=typed camera实例；k=height_shear 字段（仅 2.5D）；
  alpha 阈值=geo_tex_fs 一处；occluder=ctx 注册表。projection formula实现归camera module，
  CPU forward 与 GLSL 片段取入树generated artifact、不另写第二份；现行机制见
  `docs/PROJECTION_SOURCE_CONTRACT.md`。
- 直接改 GL 状态的module：`glrender_l2d_geo.c`（表见 INTEGRATION §6）、
  `glrender_light2d_ext.c`（pipeline内部配对）；调试窗格自恢复。
- 测试经 `target_link_libraries` 链接独立module目标，不直编单个 camera.c；
  测试程序不反向成为module依赖。

## 14. Boundaries

- ray traversal pipeline使用occluder footprint AABB + height，不消费 `factor/distance/reverse/
  self_shadow`；这些属性只作用于 2D extruded shadow mask。
- G2 normal当前只支持朝上、轴对齐表面；slope/曲面的 N·L 不在保证范围。
- `LOW` 是加法色斑/调试色块，不是完整lighting；需要materiallighting用 `HIGH/ULTRA`。
- 场景无depth attachment，occlusion次序由host的 painter order 决定，`q` 只是参考键。
- 2D shadow-mask pipeline无独立视觉criterion；projection round-trip与 k-shift 定律属 §2.1 camera module不变量。
- camera module对外contract限于公共 API（往返、错配、有限性）；projection formula不保存第二份副本。
