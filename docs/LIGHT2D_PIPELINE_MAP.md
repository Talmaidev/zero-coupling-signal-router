# LIGHT2D_PIPELINE_MAP.md — 管线结构、文件职责与边界

接入者读 `LIGHT2D_INTEGRATION.md`，数学约定读
`LIGHT2D_MATH_MODEL.md`。引用以符号/阶段/模块为准。

---

## 1. 管线 A：构建、初始化与图形上下文

- 构建目标：相机、light2d、glrender、sprite 等各自作为独立 `zcsr_module()`
  目标（根 CMakeLists 的 `zcsr_module()` GLOB CONFIGURE_DEPENDS 收集
  `modules/<name>/*.c`）；2D/2.5D 相机分别归 `camera_2d` / `camera_2_5d`
  模块，测试经 target_link_libraries 链接，不直编单个 camera.c。
- 初始化顺序：`zcsr_gl_create` → platform → core →
  instanced → `zcsr_gl_l2d_init`（编译 radial/deferred/bloom/shadow/light
  五个 program、缓存 uniform、建 fsq VAO/VBO），任一失败按逆序回滚。
- geo 资源**不在** create 时初始化：`geo_begin_2d` / `geo_begin_2_5d` 首次调用时 `geo_ensure`
  惰性创建 6 套 program+VAO/VBO（2D / 2.5D × 平色 / 纹理 / 法线贴图；各套 VS 嵌入
  对应相机的生成 GLSL 宏与生成头），任一失败整组回滚重试。
- 失败路径：shader 编译/链接失败 → 日志 + 返回 false →
  create 返回 NULL；调用方若忽略返回值继续画，GL 不会崩溃而是静默无渲染。
- 环境依赖：GL 3.3 Core（WGL/EGL/Cocoa 后端各一个文件）；MRT/浮点附件
  由 target_create 检查 completeness，失败干净报错。

## 2. 管线 B：相机与坐标投影

### 2.1 相机模块（公式唯一归属）

| 路径 | 模块 | 关键 API |
|---|---|---|
| 2D | `camera_2d` | `zcsr_camera_2d_init` / `view_make` / `world_to_px` / `px_to_world` / `world_to_px_size` |
| 2.5D | `camera_2_5d` | `zcsr_camera_2_5d_init` / `view_make` / `world_to_px` / `px_to_world_at_z` / `px_to_world_ground` / `world_to_px_size` |

- 投影前向：
  ```
  sx = (x − cx)·ppu + W/2
  sy = H/2 + (y − cy)·ppu          (2D，k = 0)
  sy = H/2 + (y − cy − k·z)·ppu    (2.5D，k = height_shear)
  ```
- 逆变换：2D `px_to_world` 恒为地面 z=0 反投影；2.5D 区分已知高度
  `px_to_world_at_z` 与地面 `px_to_world_ground`（鼠标语义，Math Model §1.3）。
- 两个相机模块互不 include 对方头、不复用共享公式；各自是独立类型边界。

### 2.2 Light2D 绑定与环境契约

- 环境契约由 Coordinator 从四个 `zcsr_linear_env` 选择；Light2D 只接收
  最小 `zcsr_light2d_env_input`，kind 仅 `ZCSR_LIGHT2D_ENV_2D=0` /
  `ZCSR_LIGHT2D_ENV_2_5D=1`，无 LEGACY、无旧公式回退。
- `zcsr_light2d_set_camera_2d(ctx, const zcsr_camera_2d*)` /
  `set_camera_2_5d(ctx, const zcsr_camera_2_5d*)` 存活指针；相机类型必须
  与 env kind 匹配，错配在 setter 与 `begin_lighting` 阶段 fail-closed。
- Coordinator id → Light2D env kind 的映射助手
  `zcsr_light2d_env_kind_from_linear_env` 声明在
  `include/zcsr/linear_space/light2d_bridge.h`；`light2d.h` 不 include
  任何 `linear_space` 头。

### 2.3 GL 几何载体

- 入口：`zcsr_gl_l2d_geo_begin_2d(renderer, const zcsr_camera_2d*)` /
  `zcsr_gl_l2d_geo_begin_2_5d(renderer, const zcsr_camera_2_5d*)`。
- geo 各 program：begin 阶段从相机 View 喂 u_cam/u_ppu/u_k/u_view
  （视口取实时 GL_VIEWPORT；2D k=0，2.5D k=height_shear）——**begin 时
  相机快照生效一帧**，begin 之后改相机下一帧才进 shader。
- 载体不选环境、不调工厂、不定义第二份投影公式；CPU forward 与 GLSL 片段均来自
  `include/zcsr/generated/` 入树产物（见 `docs/PROJECTION_SOURCE_CONTRACT.md`）。
- sprite：`zcsr_sprite_draw` 用 `const zcsr_camera_2d*` 走 2D typed
  `world_to_px` / `world_to_px_size`；`zcsr_sprite_draw_at_height` 用
  `const zcsr_camera_2_5d*` 提交带高度精灵。
- 投影生成机制：生成脚本 + `projection/*.proj.json` + 入树
  `include/zcsr/generated/*`，无 C/GLSL 手写副本 fallback，归属见
  `docs/PROJECTION_SOURCE_CONTRACT.md` §6。
- Light2D CPU 阴影/遮挡体路径（`light2d.c` 自阴影与遮挡体多边形 footprint、
  光源位置屏幕落位、遮挡边屏幕侧别测试）经内部 `zcsr_l2d_ground_project` 消费绑定强类型
  相机的 `world_to_px` 正演：2D 调 `zcsr_camera_2d_world_to_px`，2.5D 调
  `zcsr_camera_2_5d_world_to_px(..., wz=0)`；无匹配相机或非有限时 fail-closed、不写 out。
  无并列第二份平面仿射；仅 `zcsr_l2d_camera_ppu` 保留用于世界单位 → px 的阴影长度换算
  （屏幕空间 helper）。
  视口始终取 ctx 自身 `width/height`：helper 调正演前复制相机为局部并覆盖 `view_w/view_h`
  （2D/2.5D 同）；相机类型与 env kind 错配在 setter 与 `begin_lighting` 阶段 fail-closed。
  投影公式正演仍归相机模块与生成产物。

## 3. 管线 C：平色几何输入

- 契约：`zcsr_gl_l2d_geo_begin_2d` / `geo_begin_2_5d` / `face` / `end`
  （`gl_render_l2d_geo.h`）。
- 实现：`glrender_l2d_geo.c`——2D / 2.5D 各一套平色 program（VS 嵌入对应相机的
  生成投影宏 + 世界 varying，FS 四路输出），VAO/VBO 6 顶点（pos3+normal3），每 face
  上传+一次 glDrawArrays(GL_TRIANGLES,0,6)。
- 角点：边界顺序 4 点，拆 (0,1,2)+(0,2,3)。法线=整面一个世界轴法线。
- 错误行为：active 门卫 + 浮点 isfinite 校验 + 嵌套 begin 拒绝；
  失败返回 false，GL 状态由 begin/end 配对保证。
- 与纹理路径共享：begin/end 状态机、相机 uniform、G-buffer 绑定责任
  （都不碰 FBO）；独立：program、VAO/VBO、FS（平色 uniform vs 纹理采样
  +cutout）。

## 4. 管线 D：纹理几何输入

- 契约：`zcsr_gl_l2d_geo_tex_face`（同头文件；UV v0=图像顶、cutout<0.5、
  DISPLAY 纹理由 sRGB8 采样器解码，display tint 在 CPU 提交边界解码一次后
  FS 只做线性 `texel*tint`，emissive 不走纹理——细节见 INTEGRATION §5 与
  MATH_MODEL §3.2）。
- 实现：2D / 2.5D 各一套纹理 program（VS 嵌入对应相机的生成投影宏 + uv
  attribute；FS 不做纹理/线性域分支，`if (rgba.a < 0.5) discard;`），独立
  VAO/VBO（8-float 顶点），纹理绑 unit 0（begin 存 GL_ACTIVE_TEXTURE+unit0 绑定，
  end 成对恢复）。
- 句柄解析：`zcsr_gl_find_tex` → entry->id；无效句柄在任何 GL 调用前返回 false。
- 6 套 program（2D / 2.5D × 平色 / 纹理 / 法线贴图）相机/视口 uniform 由
  `geo_begin_2d` / `geo_begin_2_5d` 同步设置；`geo_ensure` 要求当前相机所属的三套
  program 齐备，否则整组回滚，下次 begin 重试。
- discard 与四附件一致性：被丢片元对所有 attachment 都不写，下层表面
  （painter 先序）数据完整。

## 5. 管线 E：G-buffer 与材质数据

创建/绑定/销毁：`ext.c` `target_create/resize/destroy`（事务式 resize）；
`gbuffer_begin` 清屏——Albedo/Emissive 零、Position (0,0,65504) 远哨兵
（空气不受光）、Normal (0.5,0.5,0,1)=中性朝上。

| 附件 | 格式 | 生产者 | 消费者 | 备注 |
|---|---|---|---|---|
| 0 Albedo | RGBA16F | geo 两 FS（写入前完成唯一次解码） | 合成 FS（采样即线性，无隐式解码） | 线性 albedo，可保留 >1 |
| 1 Position | RGBA16F | geo FS（世界 varying） | light FS（距离/射线） | 清屏远哨兵=空气 |
| 2 Normal | RGBA8 | geo FS（n*0.5+0.5） | light FS（**只读 xy**） | **D2：z 写而不读** |
| 3 Emissive | RGBA16F | geo FS（uniform） | 合成 FS（直加入受光项） | v1 非纹理 |

**D2 精确结论**：写入 `vec4(n*0.5+0.5,1)`（z 有值）；光照解码
`xy*2−1`，xy=(0,0)→朝上 (0,0,1)，否则 normalize(nx,ny,0)。
当前正确支持：朝上面、平面内立面（轴对齐类）。斜面：z 分量在光照时
被丢弃 → 漫反射按其在平面内投影计算（错误方向贡献）。
调试窗格若显示**完整 3D**（含 z），仅供诊断。
触发改造条件：出现斜面/曲面需要正确 N·L 时——升级=光照解码改 3D +
geo 契约放开 normal 校验，G-buffer 格式不变。
discard 的附件一致性：cutout 在 FS 最前，四附件同生同灭，无部分写。

## 6. 管线 F：光源输入与光照计算

- 契约：`zcsr_light`（`light2d.h`）——x/y/height（世界）、radius/decay、
  dir_xyz+type（POINT/PARALLEL）、rgba（a=逐光强度）。
- 实现状态：
  - 点光（含高度/强度/衰减）：CURRENT。
  - ray_shadows 点光：CURRENT。
  - 平行光：CONTRACT（sun 一等环境光、`dir_z` 推导影长、LOW 档跳过）。
  - 2D 挤出掩码路径（shadows=on, ray=off）：CURRENT。
- 消费链：light FS 采样 G-buffer Position/Normal/Shadow；
  多光 BLEND ADD 累积进光缓冲（RGBA16F，25/50/100% 缩放）；无固定数组上限
  （逐光 draw-call 累积）；无排序问题（加法交换）。
- 环境光/曝光/AO 与 x/(x+1) tonemap 在合成 FS；显示 LUT encode 只在
  `present/read_rgba` 一次执行——Math Model §3.2 记录实际顺序；albedo 的
  线性化在纹理采样器/提交边界完成，G0 采样不再解码。

### 6.5 场景光照参数与太阳

- 数据：`zcsr_light2d_scene_lighting`（`light2d.h`）：ambient RGB、exposure、
  global AO、sun。纯逻辑在 `modules/light2d_scene_lighting`，无 GL。它是
  宿主输入参数，不是环境契约所有者；环境契约唯一归四个 `zcsr_linear_env`。
- sun 转 `ZCSR_LIGHT_PARALLEL` 后与局部光同循环提交，但不占光槽；
  `cast_shadow=false` 时跳过其阴影掩码。
- 平行光影长：`height * |dir_xy| / |dir_z| * shadow_length_scale`；
  `dir_z -> 0` 退化为显式上限。逐遮挡体 `distance > 0` 优先。
- LOW/MEDIUM forward 路径明确忽略太阳。

## 7. 管线 G：射线阴影与遮挡体

- 数据路径：遮挡体（世界单位凸多边形+属性）存 ctx 调用方缓冲 →
  draw_high 把所有已注册遮挡体打包为 footprint AABB+height，上传到
  renderer 的 RGBA32F 纹理（每盒 2 texel，容量 = `max_occluders`）→
  light FS 用 `u_BoxCount` 逐片元 slab 测试（t∈(1e-4,1−1e-4)）。
- CPU 掩码路径并存：`zcsr_l2d_emit_occluders`（`light2d.c`）按属性选择
  边/面，挤出进 R8 掩码（MAX 混合），光照 FS 5-tap 采样。ray 与 mask
  的选择：点光 + ray_shadows → FS 射线；平行光（无论 ray 开关）→ 掩码。
- ray 路径使用遮挡体 footprint AABB + height，不使用 `factor/distance/reverse/
  self_shadow`；这些逐遮挡体属性只作用于 2D 挤出掩码。两条路径的语义差异
  在 `LIGHT2D_INTEGRATION.md` 的限制清单中声明。
- alpha 与遮挡分离：纹理 alpha 永不生成遮挡体。

## 8. 管线 H：合成、后处理与窗口显示

pass 顺序（HIGH）：阴影掩码（每光）→ 光累积缓冲（ADD，逐光）→
**bind 统一线性 frame（RGBA16F）**→ deferred 或 bloom FS 全屏合成 →
宿主 HUD/Path A → `present` 的 LUT encode → 窗口。状态：合成用 OPAQUE blend；
gbuffer/lightbuf/shadow 各自 FBO 切换都经 begin/end 配对或显式重绑。
调试窗格：在合成之后画，会临时改 viewport+disable blend，自己恢复；
采样前重绑 G-buffer（end_lighting 的 state_pop 会清 4-8 单元）。
LOW 档：无 G-buffer，加法光斑直接叠在宿主画面上（调试级）。
bloom：合成变体（9-tap 亮度门控），options.bloom 切换。
gamma/tonemap：合成 FS 线性采样 → exposure → x/(x+1) → 线性
`vec4(mapped,1.0)`；显示 LUT 只在 `present/read_rgba` 执行一次，无独立后处理 pass。

## 9. 管线 I：资源生命周期与 GL 状态

| 资源 | 创建 | 所有者 | 销毁 | 失效行为 |
|---|---|---|---|---|
| renderer 本体 | 宿主 buffer | 宿主 | zcsr_gl_destroy | — |
| G-buffer MRT | light2d create | ctx | ctx destroy / resize(事务) | resize 失败保留旧目标 |
| 光/影累积缓冲 | ext ensure_* | renderer | renderer destroy | 自动重建 |
| geo program/VAO/VBO×6（2D / 2.5D × 平色 / 纹理 / 法线贴图） | geo_ensure 惰性 | renderer | core_destroy→cleanup | 部分失败整组回滚重试 |
| 宿主纹理 | 宿主 create | **宿主** | 宿主 destroy | tex_face 拒绝并 false |
| 遮挡体数据 | 宿主调 add_occluder | ctx 调用方缓冲 | clear/ctx destroy | — |
| 相机 | 宿主栈/成员 | **宿主**（活指针） | 宿主 | 生命周期须覆盖 ctx 使用期 |

GL 状态契约表：见 LIGHT2D_INTEGRATION.md §6，本表不重复。
跨管线污染风险：geo begin/end 配对之外无状态泄漏点；dbg 窗格自恢复；
合成前后 blend 模式均显式设置。

## 10. 管线 J：调试、集成与宿主接入

- 校验入口：`tests/audit/` 下 `test_light2d_a.c`、`test_light2d_b.c`、
  `test_linear_space_production.c`；`tests/` 根下 `test_light2d_math.c`、
  `test_light2d_scene_lighting.c` 等；CTest 名与链接关系见 `tests/CMakeLists.txt`。
- 射线相交的 CPU 镜像判据见 Math Model §5.1 / §7.1；GPU 落影像素不在当前契约范围内（§14）。
- 宿主集成限制：几何阶段专属调用、painter 排序责任、q 键限制——
  INTEGRATION §4/§7。

---

## 11. 文件分组（组→文件）

1. **公共契约**：`include/zcsr/light2d.h`、`gl_render_light2d_ext.h`、
   `gl_render_l2d_geo.h`、`camera_2d.h`、`camera_2_5d.h`、`camera_3d_ortho.h`、
   `camera_3d_persp.h`、`sprite.h`、`linear_space/coordinator.h`、
   `linear_space/light2d_bridge.h`、`linear_space/runtime_binding.h`
2. **相机与投影**：`modules/camera_2d/camera_2d.c`、
   `modules/camera_2_5d/camera_2_5d.c`（各自独立类型边界；被 geo、sprite、
   light2d、测试消费）
3. **几何输入**：`modules/glrender/glrender_l2d_geo.c`；`modules/sprite/sprite.c`
   （typed 相机投影，共享组 2）
4. **G-buffer 与材质**：`glrender_l2d_geo.c`（FS 写入方，共享组 3）+
   `glrender_light2d_ext.c` 的 target_*/gbuffer_begin（创建清屏方，共享组 6）
5. **光源与光照**：`modules/light2d/light2d.c` + `glrender_light2d_ext.c` 的
   light program
6. **阴影与遮挡**：`light2d.c`（emit_occluders/打包）+ ext.c（shadow
   program/mask RT + light FS 的 `zcsr_ray_blocked`）
7. **合成与显示**：ext.c（deferred/bloom program、lightbuf、
   bind_default_target）+ `glrender.c`（create/destroy 编排）
8. **渲染器内部资源与生命周期**：`glrender_internal.h`、`glrender_core.c`
   （纹理表/white tex/geo cleanup 挂点）、`glrender.c`
9. **测试与宿主**：`tests/test_light2d_math.c`、`tests/audit/` 下其它校验夹具
10. **构建与配置**：`CMakeLists.txt`、`windows/zcsr.rc`
11. **文档**：LIGHT2D_INTEGRATION.md、LIGHT2D_PIPELINE_MAP.md、
    LIGHT2D_MATH_MODEL.md

## 12. 渲染数据流图

```mermaid
flowchart LR
  subgraph HOST[宿主帧]
    CAM[typed 相机活指针 camera_2d / camera_2_5d] --> GEO
    GEO[geo_begin_2d / begin_2_5d / face / tex_face / end] -->|世界角点+法线+材质| GB
    L2D[light2d begin_geometry] --> GB
  end
  GB[G-buffer MRT: Albedo RGBA16F linear / Position RGBA16F 世界 / Normal RGBA8 / Emissive RGBA16F]
  OCC[遮挡体 footprint+H] --> SH[阴影: 点光=FS slab射线 / 平行光+属性=2D掩码挤出]
  LIGHTS[zcsr_light 3D点光/平行光] --> LB[光累积 RGBA16F ADD]
  GB --> LB
  SH --> LB
  LB --> COMP[合成: bind 线性 frame → linear G0×(emissive+ΣL_iV_i+L_amb) → x/(x+1) → 线性 vec4]
  COMP --> FRAME[RGBA16F 线性帧]
  FRAME --> ENC[present: color_pipeline LUT 一次 encode]
  ENC --> WIN[默认窗口目标]
  FRAME --> HUD[Path A HUD 同一线性帧]
```

## 13. 文件依赖图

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
  C2DC -.2D 相机权威.-> GEOC
  C25C -.2.5D 相机权威.-> GEOC
  C2DC -.-> LC
  C25C -.-> LC
  C2DC -.-> SPRC
  C25C -.-> SPRC
```

- 参数唯一权威数据源：相机=typed 相机实例；k=height_shear 字段（仅 2.5D）；
  alpha 阈值=geo_tex_fs 一处；遮挡体=ctx 注册表。投影公式实现归相机模块，
  CPU forward 与 GLSL 片段取入树生成产物、不另写第二份；现行机制见
  `docs/PROJECTION_SOURCE_CONTRACT.md`。
- 直接改 GL 状态的模块：`glrender_l2d_geo.c`（表见 INTEGRATION §6）、
  `glrender_light2d_ext.c`（管线内部配对）；调试窗格自恢复。
- 测试经 `target_link_libraries` 链接独立模块目标，不直编单个 camera.c；
  测试程序不反向成为模块依赖。

## 14. 边界

- ray 路径使用遮挡体 footprint AABB + height，不消费 `factor/distance/reverse/
  self_shadow`；这些属性只作用于 2D 挤出掩码。
- G2 法线当前只支持朝上、轴对齐表面；斜面/曲面的 N·L 不在保证范围。
- `LOW` 是加法色斑/调试色块，不是完整光照；需要材质光照用 `HIGH/ULTRA`。
- 场景无深度附件，遮挡次序由宿主的 painter order 决定，`q` 只是参考键。
- 2D 掩码路径无独立视觉判据；投影往返与 k-shift 定律属 §2.1 相机模块不变量。
- 相机模块对外契约限于公共 API（往返、错配、有限性）；投影公式不保存第二份副本。
