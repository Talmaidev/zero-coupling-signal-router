# LIGHT2D_PIPELINE_MAP.md — 管线结构、文件职责与当前边界

面向维护者（接入者读 `LIGHT2D_INTEGRATION.md`，数学约定读
`LIGHT2D_MATH_MODEL.md`）。所有行号对应当前工作树，
源码改动会使行号漂移，函数名/符号优先于行号。

基线：tag `light2d-baseline-v1`，commit `9ba19f4`（历史结构参考）；当前行号与符号以工作树为准。

---

## 1. 管线 A：构建、初始化与图形上下文

- 构建目标：`zcsr_module(glrender/light2d/camera 等)`（CMakeLists.txt:39-50
  的 `zcsr_module()` GLOB CONFIGURE_DEPENDS 收集 `modules/<name>/*.c`）；
  `camera.c/sprite.c` 无独立 lib，按 Q3 决定直编进消费方可执行文件
  （CMakeLists zcsr_test/zcsr_light2d_demo 的 target_sources；新的
  `test_light2d_math` 同样直编 camera.c）。
- 初始化顺序：`zcsr_gl_create`（glrender.c:24）→ platform → core →
  instanced → `zcsr_gl_l2d_init`（编译 radial/deferred/bloom/shadow/light
  五个 program、缓存 uniform、建 fsq VAO/VBO），任一失败按逆序回滚。
- geo 资源**不在** create 时初始化：`geo_begin` 首次调用时 `geo_ensure`
  惰性创建两个 program+VAO/VBO（glrender_l2d_geo.c:125-241），任一失败
  整组回滚重试。
- 失败路径真实性：shader 编译/链接失败 → stderr 日志 + 返回 false →
  create 返回 NULL（有报告路径）；**但调用方若忽略返回值继续画，
  GL 不会崩溃而是静默无渲染**——`u_ppu=0` 事故（Q4）即此类。
  构建成功 ≠ 渲染成功，验收必须读像素（tools/verify_light2d_shot.ps1）。
- 环境依赖：GL 3.3 Core（WGL/EGL/Cocoa 后端各一个文件）；MRT/浮点附件
  由 target_create 检查 completeness，失败干净报错。

## 2. 管线 B：相机与坐标投影

- 参数唯一权威：`zcsr_camera`（include/zcsr/camera.h，modules/camera/camera.c）。
  字段 center_x/center_y/px_per_unit/view_w/view_h/height_shear。投影公式由
  `projection/height_shear.proj` 单源生成，见 `PROJECTION_SOURCE_CONTRACT.md`。
- 投影（camera.c / geo VS / testmain 共用生成物）：
  ```
  sx = (x − cx)·ppu + W/2
  sy = H/2 + (y − cy)·ppu          (k = 0, 2D)
  sy = H/2 + (y − cy − k·z)·ppu    (2.5D height shear)
  ```
  C 与 GLSL 均来自 `.proj`，没有第二份手写实现。
- 消费方与 uniform 更新责任：
  - geo 两个 program：`geo_begin` 每帧重设 u_cam/u_ppu/u_k/u_view
    （视口取实时 GL_VIEWPORT）——**begin 时相机快照生效一帧**，
    begin 之后改相机下一帧才进 shader。
  - light2d 内部投影（光斑 quad、遮挡边、阴影挤出）在 draw_high 每帧
    从 `zcsr_l2d_effective_camera(ctx)` 现读——同为活指针，无第二套
    相机状态。
  - sprite.c 用 world_to_px（wz=0）——普通精灵在地面，与 geo 共享同一
    公式与同一相机实例；**精灵不带高度**（带高度精灵是未来需求）。
- 逆变换：`px_to_world` 恒为地面 z=0 反投影（鼠标语义，Math Model §3.3），
  由同一 `.proj` 的 `inverse_ground` 生成。

## 3. 管线 C：平色几何输入

- 契约：`zcsr_gl_l2d_geo_begin/face/end`（gl_render_l2d_geo.h）。
- 实现：glrender_l2d_geo.c——平色 program（VS 剪切投影+世界 varying，
  FS 四路输出），VAO/VBO 6 顶点（pos3+normal3），每 face 上传+一次
  glDrawArrays(GL_TRIANGLES,0,6)。
- 角点：边界顺序 4 点，拆 (0,1,2)+(0,2,3)。法线=整面一个世界轴法线。
- 错误行为：active 门卫 + 23 浮点 isfinite 校验 + 嵌套 begin 拒绝；
  失败返回 false，GL 状态由 begin/end 配对保证。
- 与纹理路径共享：begin/end 状态机、相机 uniform、G-buffer 绑定责任
  （都不碰 FBO）；独立：program、VAO/VBO、FS（平色 uniform vs 纹理采样
  +cutout）。

## 4. 管线 D：纹理几何输入

- 契约：`zcsr_gl_l2d_geo_tex_face`（同头文件；UV v0=图像顶、cutout<0.5、
  DISPLAY 纹理由 sRGB8 采样器解码，display tint 在 CPU 提交边界解码一次后
  FS 只做线性 `texel*tint`，emissive 不走纹理——细节见 INTEGRATION §5 与
  MATH_MODEL §3.2）。
- 实现：第二个 program（共享剪切 VS+uv attribute；FS 不做纹理/线性域分支，
  `if (rgba.a < 0.5) discard;`），独立 VAO/VBO（8-float 顶点），
  纹理绑 unit 0（begin 存 GL_ACTIVE_TEXTURE+unit0 绑定，end 成对恢复）。
- 句柄解析：`zcsr_gl_find_tex` → entry->id；无效句柄在任何 GL 调用前返回 false。
- 两个 program 相机/视口 uniform 由 geo_begin 同步设置；`geo_ensure` 要求
  平色与纹理两 program 齐备，否则整组回滚，下次 begin 重试。
- discard 与四附件一致性：被丢片元对所有 attachment 都不写，下层表面
  （painter 先序）数据完整——双 rug 探针证明。

## 5. 管线 E：G-buffer 与材质数据

创建/绑定/销毁：ext.c `target_create/resize/destroy`（事务式 resize）；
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
调试窗格（testmain dbg FS）显示的是**完整 3D**（含 z），仅供诊断。
触发改造条件：出现斜面/曲面需要正确 N·L 时——升级=光照解码改 3D +
geo 契约放开 normal 校验，G-buffer 格式不变。
discard 的附件一致性：cutout 在 FS 最前，四附件同生同灭，无部分写。

## 6. 管线 F：光源输入与光照计算

- 契约：`zcsr_light`（light2d.h）——x/y/height（世界）、radius/decay、
  dir_xyz+type（POINT/PARALLEL）、rgba（a=逐光强度）。
- 证据分级：
  - 点光（含高度/强度/衰减）：**运行验证**（探针、gain A/B）。
  - ray_shadows 点光：**运行验证**（autoquit proof + 影子像素对算）。
  - 平行光：**运行验证**（sun 一等环境光、`dir_z` 推导影长、LOW 档跳过）。
  - 2D 挤出掩码路径（shadows=on, ray=off）：执行不报错 [需运行时验证]。
- 消费链：light FS 采样 G-buffer Position(5)/Normal(6)/Shadow(8)；
  多光 BLEND ADD 累积进光缓冲（RGBA16F，25/50/100% 缩放）；无数量上限
  （数组上限已移除，draw-call 计数）；无排序问题（加法交换）。
- 环境光/曝光/AO 与 x/(x+1) tonemap 在合成 FS；显示 LUT encode 只在
  `present/read_rgba` 一次执行——Math Model §6.5 记录实际顺序；albedo 的
  线性化在纹理采样器/提交边界完成，G0 采样不再解码。

## 6.5 环境与太阳

- 数据：`zcsr_light2d_environment`（`light2d.h`）：ambient RGB、exposure、
  global AO、sun。纯逻辑在 `modules/light2d_environment`，无 GL。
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
- CPU 掩码路径并存：`zcsr_l2d_emit_occluders`（light2d.c）按属性选择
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
bloom：合成变体（9-tap 亮度门控），options.bloom 切换，运行验证过
（B 键）。gamma/tonemap：合成 FS 线性采样 → exposure → x/(x+1) → 线性
`vec4(mapped,1.0)`；显示 LUT 只在 `present/read_rgba` 执行一次，无独立后处理 pass。

## 9. 管线 I：资源生命周期与 GL 状态

| 资源 | 创建 | 所有者 | 销毁 | 失效行为 |
|---|---|---|---|---|
| renderer 本体 | 宿主 buffer | 宿主 | zcsr_gl_destroy | — |
| G-buffer MRT | light2d create | ctx | ctx destroy / resize(事务) | resize 失败保留旧目标 |
| 光/影累积缓冲 | ext ensure_* | renderer | renderer destroy | 自动重建 |
| geo program/VAO/VBO×2 | geo_ensure 惰性 | renderer | core_destroy→cleanup | 部分失败整组回滚重试 |
| 宿主纹理 | 宿主 create | **宿主** | 宿主 destroy | tex_face 拒绝并 false |
| 遮挡体数据 | 宿主调 add_occluder | ctx 调用方缓冲 | clear/ctx destroy | — |
| 相机 | 宿主栈/成员 | **宿主**（活指针） | 宿主 | 生命周期须覆盖 ctx 使用期 |

GL 状态契约表：见 LIGHT2D_INTEGRATION.md §6（逐行号），本表不重复。
跨管线污染风险：geo begin/end 配对之外无状态泄漏点；dbg 窗格自恢复；
合成前后 blend 模式均显式设置。

## 10. 管线 J：调试、集成与宿主接入

- `integration/testmain.c` = 验收夹具（程序化 rug 纹理、proof、dbg 窗格），
  **不是正式游戏架构**；window.c 壳与模块注册是集成脚手架。
- `tools/verify_light2d_shot.ps1` = 截图探针验收（预期 RGB 表在
  INTEGRATION §8）；`tests/test_light2d_math.c` = 纯 CPU 数学 ctest
  （D3 交付，数学断言）；shadow proof 在 autoquit stdout（自动化断言）。
- 无真实 2D 宿主（2048/FPS 明确不改造）；接入步骤 = INTEGRATION §9。
- 宿主集成限制：几何阶段专属调用、painter 排序责任、q 键限制——
  INTEGRATION §4/§7。

---

## 11. 文件分组（组→文件）

1. **公共契约**：include/zcsr/light2d.h、gl_render_light2d_ext.h、
   gl_render_l2d_geo.h、camera.h、transform.h、sprite.h（后三者同时服务
   组 2/3）
2. **相机与投影**：modules/camera/camera.c（共享文件：被 geo、sprite、
   light2d、testmain 四方消费）
3. **几何输入**：modules/glrender/glrender_l2d_geo.c；modules/sprite/sprite.c
   （地面精灵，共享组 2）
4. **G-buffer 与材质**：glrender_l2d_geo.c（FS 写入方，共享组 3）+
   glrender_light2d_ext.c 的 target_*/gbuffer_begin（创建清屏方，共享组 6）
5. **光源与光照**：modules/light2d/light2d.c + glrender_light2d_ext.c 的
   light program
6. **阴影与遮挡**：light2d.c（emit_occluders/打包）+ ext.c（shadow
   program/mask RT + light FS 的 zcsr_ray_blocked）
7. **合成与显示**：ext.c（deferred/bloom program、lightbuf、
   bind_default_target）+ glrender.c（create/destroy 编排）
8. **渲染器内部资源与生命周期**：glrender_internal.h、glrender_core.c
   （纹理表/white tex/geo cleanup 挂点）、glrender.c
9. **调试/验收/宿主**：integration/testmain.c、integration/window.c（壳）、
   tools/verify_light2d_shot.ps1、tests/test_light2d_math.c、
   build-msvc/shot.ps1（工具的构建目录副本）
10. **构建与配置**：CMakeLists.txt、windows/zcsr.rc
11. **文档与基线**：LIGHT2D_INTEGRATION.md、LIGHT2D_PIPELINE_MAP.md、
    LIGHT2D_MATH_MODEL.md、tag light2d-baseline-v1

## 12. 渲染数据流图

```mermaid
flowchart LR
  subgraph HOST[宿主帧]
    CAM[zcsr_camera 活指针] --> GEO
    GEO[geo_begin/face/tex_face/end] -->|世界角点+法线+材质| GB
    L2D[light2d begin_geometry] --> GB
  end
  GB[G-buffer MRT: Albedo RGBA16F linear / Position RGBA16F 世界 / Normal RGBA8 / Emissive RGBA16F]
  OCC[遮挡体 footprint+H] --> SH[阴影: 点光=FS slab射线 / 平行光+属性=2D掩码挤出]
  LIGHTS[zcsr_light 3D点光/平行光] --> LB[光累积 RGBA16F ADD]
  GB --> LB
  SH --> LB
  LB --> COMP[合成: bind 线性 frame → linear G0×(emissive+light+0.03) → x/(x+1) → 线性 vec4]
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
    CH[camera.h] --> CAMC[camera/camera.c]
    CH --> GEOC
    CH --> SPRC[sprite/sprite.c]
    LH[light2d.h] --> LC[light2d/light2d.c]
    EH[gl_render_light2d_ext.h] --> LC
    EXTC[glrender_light2d_ext.c] --> LC
    IH[glrender_internal.h] --> GEOC
    IH --> EXTC
    COREC[glrender_core.c] -->|destroy→geo_cleanup| GEOC
    GRC[glrender.c] --> COREC
    GRC --> EXTC
    GRH[gl_render.h] --> SPRC
    TM[testmain.c] --> GEOC
    TM --> LC
    TM --> CAMC
  end
  CAMC -.唯一相机权威.-> GEOC
  CAMC -.-> LC
  CAMC -.-> SPRC
```

- 参数唯一权威数据源：相机=cam 实例；k=height_shear 字段；alpha 阈值=
  geo_tex_fs:92 一处；遮挡体=ctx 注册表。投影公式实现的单源目标见
  `PROJECTION_SOURCE_CONTRACT.md`。
- 直接改 GL 状态的模块：glrender_l2d_geo.c（表见 INTEGRATION §6）、
  glrender_light2d_ext.c（管线内部配对）、testmain dbg 窗格（自恢复）。
- 测试程序不得成为模块依赖：camera/sprite 直编进 exe 的现状是历史
  决定（Q3 令），若未来建 lib 需单独立项。

## 14. 当前边界

- ray 路径使用遮挡体 footprint AABB + height，不消费 `factor/distance/reverse/
  self_shadow`；这些属性只作用于 2D 挤出掩码。
- G2 法线当前只支持朝上、轴对齐表面；斜面/曲面的 N·L 不在保证范围。
- `LOW` 是加法色斑/调试色块，不是完整光照；需要材质光照用 `HIGH/ULTRA`。
- 场景无深度附件，遮挡次序由宿主的 painter order 决定，`q` 只是参考键。
- 2D 掩码路径没有独立视觉断言；数学与生成公式有 ctest，GPU ray 纹理路径
  需要真实场景像素探针才能证明落影结果。
- `testmain` 的投影走公共 `zcsr_camera_world_to_px`，不保存第二份公式。
