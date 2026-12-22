# DETERMINISM.md — deterministic replay contract

本文界定「确定性回放」在 engine / runtime / tools 之间的边界、帧哈希域归属与比较分层；符号与接口行为优先于源码位置。

**Cross-references**

- 渲染路径、颜色空间、G-buffer 事实以 `docs/RENDER2D_CONTRACT.md` 为准；projection-space classification 以 `docs/SPACE_CONTRACT.md` 为准。本文不重复定义它们。
- 准入等级 L1/L2/L3 的编号、容差数值、判据与判定口径由 `docs/ADMISSION_CONTRACT.md` 负责；其中 **L3 pixel gate 的比较域与平台分层委托本文**（§4、§5、§6）。本文只定义比较分层的结构关系，**不复述、不重定义** L1/L2/L3 的编号含义与阈值。

**Status labels**（每条必须挂一个）

- `[CURRENT]`：当前主干已有行为，有实现/测试支撑，但未冻结为跨模块回放承诺。
- `[TARGET(CONTRACT)]`：公开契约承诺——回放成立时 engine 必须满足的边界；不表示已经跑通。
- `[UNIMPLEMENTED]`：目标能力当前不存在；归属 runtime 或 tools/harness 侧，不是 engine 契约。

---

## 1. Scope and repository boundary

- `[TARGET(CONTRACT)]` engine 只承诺**input determinism**：在固定输入（按键/指针/提交序列）、固定资产（texture/字体/工程数据）、host-provided `dt` 与固定步长下，同一 engine 版本的状态推进与渲染提交可复现。recording, replay, clock ownership, hash computation, corpus storage and admission decisions 都不属于 engine 契约。
- `[CURRENT]` 仓库边界：engine（本仓）提供模块与 `include/zcsr/` 共享契约头；runtime host（相邻仓 `zcsr_runtime`）拥有窗口、主循环、时钟与模块调度；tools/编辑器/2.5D 工具与 corpus harness 在独立仓库。engine 不包含它们的源码，也不知道产品类型。
- `[UNIMPLEMENTED]` replay chain (recording → corpus → replay → hash comparison) 当前不存在；本文是目标边界契约，不是已实现功能说明。

## 2. Time ownership

### 2.1 Main-loop clock is owned by the runtime host

- `[TARGET(CONTRACT)]` **主循环时钟由 runtime host 拥有**。host 读取墙钟、计算帧间隔，把 `dt`（秒）作为参数交给帧循环与模块 tick；engine 模块接受 `dt` 推进状态，不自己读墙钟来驱动模拟。
- `[CURRENT]` host-side interface 行为：runtime shell 在循环内用 `zcsr_clock_now_ns()` 取时刻，算出 `dt = (now - frame_start_ns)/1e9`（`dt <= 0` 时钳到 `1/60`），再调用 `zcsr_frame_loop_tick(loop, host, dt)`。帧循环的 tick 回调签名为 `bool (*zcsr_frame_tick_fn)(void* host, double dt, void* user)`，`dt` 是回调入参，不是模块自取。
- `[TARGET(CONTRACT)]` engine 侧禁止进入模拟状态路径的三类输入：
  1. **隐藏的墙钟读取**：任何读取单调钟/墙钟并用于推进游戏状态、动画计时、物理或 UI 时序的路径；回放时时间轴必须由 host 按录制时间轴重放 `dt`。
  2. **随机源**：状态推进不得依赖未播种/隐藏的随机数；如需随机，种子与序列必须由 host 在录制中固定并随回放重放。
  3. **线程竞争输入**：进入状态路径的输入（事件、提交、回调参数）必须在主线程时序内有序到达；worker 线程产物不得在无同步屏障的情况下被模拟读取。
- `[CURRENT]` 非模拟状态的时钟读取：
  - `modules/input`：`zcsr_frame_timer` pacing 工具与 `zcsr_clock_now_ns()` 属 host 帧率配速/事件时间戳层；其读数不得回流模拟状态。
  - `modules/audiomix`：`CLOCK_MONOTONIC` 读取是音频输出线程的设备 pacing（按播放周期等待），不是模拟状态输入；音频回放不在 1.0 契约范围内。
  - `modules/core/log/log_platform.c`：`zcsr_log_os_now_ns()` 是日志时间戳，纯诊断用途。
- `[TARGET(CONTRACT)]` 诊断/配速/音频路径上的时钟读取不参与可复现状态的计算；状态路径若依赖墙钟，按回放缺陷处理。

### 2.2 Fixed-step host API

- `[CURRENT]` 固定步长接口（`zcsr_frame_loop_set_fixed_step(loop, seconds)`）语义：

  ```c
  void zcsr_frame_loop_set_fixed_step(zcsr_frame_loop* loop, double seconds);
  ```

  - 参数单位是**秒**（`seconds`），不是毫秒；`0` 关闭固定步长，`dt` 原样透传。
  - 传正值后，帧循环把每次 tick 的 `elapsed_seconds` 累进 accumulator；accumulator 上限为 `fixed_step * 8`，单次 tick 最多 8 个子步，避免 debugger 暂停后的螺旋追赶。
  - 固定步长模式下，下发给模块 tick 的 `dt` 是常量 `fixed_step`；关闭时下发的是原始 `elapsed_seconds`。
- `[TARGET(CONTRACT)]` engine 不调用这个 API，也不感知步长模式；它只对收到的 `dt` 负责。固定步长选择是 host 配置。

## 3. Existing fixed-step API and target env/CLI relationship

- `[CURRENT]` 现有 fixed-step 能力只是 runtime 库内的函数调用（`zcsr_frame_loop_set_fixed_step`），没有环境变量包装，没有命令行入口，没有录制/回放接线。
- `[UNIMPLEMENTED]` 以下目标项全部属于 runtime/tools 与 zcsr_tools 侧，**不是 engine 契约**，当前代码中不存在：
  - `ZCSR_FIXED_STEP_MS` 环境开关：预期由 runtime 边界解析（毫秒→秒后转成上面的 `seconds` 参数）；engine 不读环境变量。
  - `--replay` 命令行：预期由 runtime player/tools 解析，选择录制文件与重放模式。
  - replay 录制/回放循环：输入事件录制、时间轴重放、状态播种与对照调度，归属 runtime/tools 与 zcsr_tools 侧。
- `[TARGET(CONTRACT)]` engine 侧对此能承诺的只有：给定同样的 `dt` 序列、同样的输入序列与同样的资产，状态推进与渲染提交可复现；时钟固定化、步长固定化、录制重放由 host 保证。

## 4. Frame-hash domains: linear and encoded

### 4.1 Domain L — linear frame before present

- `[CURRENT]` Two render paths (Path A immediate sprite/instance/UI; Path B zcsr_light2d G-buffer + deferred compositing) both write to the same **RGBA16F linear frame target** (`frame_tex`). 此目标在 `zcsr_gl_frame_encode` 之前，是线性域像素，未经过显示 LUT。
- `[TARGET(CONTRACT)]` 域 L 的边界到函数级：任何 `begin/submit/flush`、zcsr_light2d geometry and compositing finish、`zcsr_gl_clear*` 之后，`zcsr_gl_present` 与 `zcsr_gl_read_rgba` 触发 encode 之前，帧内容都在域 L。
- `[UNIMPLEMENTED]` 目前没有公开的 linear frame readback API；harness 要在域 L 取帧，需要离屏 FBO 读回 RGBA16F 目标，该 harness 能力未实现。

### 4.2 Domain E — encoded frame after present

- `[CURRENT]` `zcsr_gl_present()` 在目标为默认帧缓冲时，先经 color-pipeline LUT encode 一次 linear frame，再交换缓冲；任何路径都不在此之前写显示域像素。
- `[CURRENT]` `zcsr_gl_read_rgba()` 属于**域 E**：默认帧缓冲目标下，它按需触发同一次 encode，再以 `GL_RGBA / GL_UNSIGNED_BYTE` 读回紧凑打包的 **encoded RGBA8**（自下而上行序，即 `glReadPixels` 的 GL 窗口行序）。它是编辑器/工具侧的像素 readback。
- `[CURRENT]` 离屏目标例外：when `zcsr_gl_set_target()` binds a nonzero texture, `zcsr_gl_read_rgba` directly reads back that bound FBO texture and skips encode; the readback domain follows that binding target and does not default to domain E.
- `[TARGET(CONTRACT)]` 域 E 受显示层因素影响：LUT/传输描述符可被 host 替换（`zcsr_gl_l2d_set_color_pipeline`），8-bit 量化、sRGB 转换与驱动取整都在这一层发生。域 E 的像素差异可能来自显示层配置，不等于场景状态差异。

### 4.3 Authoritative corpus-domain decision

- `[TARGET(CONTRACT)]` **语料权威域为域 L（present 前 linear RGBA16F）**；域 E 只作为同机显示层对照，不作为跨机语料基准。
- 裁定理由：
  1. **隔离 display encode 污染**：LUT、显示传输曲线、色管描述符是 host/显示层配置；切换 pipeline 会改变域 E 像素而不改变场景状态。用域 L 比较，避免把显示层差异误判为回放偏差。
  2. **隔离位深与取整差异**：域 E 是 8-bit encoded result，跨驱动/跨平台的 gamma 取整、量化路径不同；域 L 的半浮点帧直接对照几何、提交顺序、混合与 lighting compositing 结果。
  3. **对齐 engine 承诺面**：engine 的可复现产物是 linear frame 上的状态输出；display encode 是之后的一次确定变换，不该进入语料的主比较面。
- `[UNIMPLEMENTED]` 域 L 的帧摘要（哈希/采样）计算与语料存储均未实现；接入时先定域 L 读回路径，再谈域 E 对照。

### 4.4 scene-only and UI/overlay subdomains

- `[TARGET(CONTRACT)]` 在域 L 内再分两个哈希子域：
  - **scene-only**：只含游戏/模块提交的场景内容（精灵、quad、实例、zcsr_light2d geometry and compositing）。
  - **含 UI/overlay**：在 scene-only 之上叠加 HUD 文字、设置浮层、编辑器/2.5D overlay 等 host 界面内容。
- `[CURRENT]` UI/overlay 归属：`zcsr_gl_draw_text`、`fill_rect`、`draw_line` 等原语由 engine 提供，但**engine 不把提交分类为 scene 或 UI**；分类发生在 host 边界。runtime shell 的模块 chrome 与 settings overlay 在模块帧之后、`present` 之前由 shell 绘制；编辑器/2.5D overlay 属于 tools 仓。
- `[TARGET(CONTRACT)]` **默认语料口径为 scene-only**；UI/overlay 单独记一个子域哈希，除非录制时显式要求，否则不进默认语料。overlay 内容随 host 版本/字体/layout 变化，混入场景语料会抬高跨机对照的噪声面。

## 5. Headless corpus scope

### 5.1 Subset runnable without a visible window or offscreen FBO

- `[TARGET(CONTRACT)]` 只要存在一个当前 GL 上下文（可见/不可见/host-provided 均可），以下子集可在离屏方式下驱动并取帧：
  - Path A 立即精灵、quad、实例（含 plain/compact 条目）提交与批处理；
  - Path B zcsr_light2d G-buffer、lighting compositing；
  - 离屏 render-to-texture (`zcsr_gl_set_target` binds a texture) 及其离屏目标 readback；
  - CPU 侧记录/状态检查（提交序列、实例计数、选择/剔除统计）。

### 5.2 Subset requiring a real window or native surface

- `[CURRENT]` 以下路径依赖原生表面，离屏 FBO 替代不了：
  - GL 上下文创建本身：Win32 wgl / X11 GLX / Cocoa NSOpenGL 均在 native window surface（`zcsr_surface`）上建上下文；Android 走 `ANativeWindow` 生命周期绑定。
  - 默认帧缓冲的 `present`/交换、OS 事件泵、vsync 行为；
  - 基于原生窗口 rectangle 的像素采集；
  - 音频输出设备链路（音频不在图形回放语料内）。

### 5.3 Surface pool and pre-present constraints

- `[CURRENT]` `zcsr_surface` 是不透明原生顶层表面；创建/销毁只支持主线程，非线程安全。`zcsr_surface` 走固定池（`ZCSR_SURFACE_POOL`，容量 4），零堆策略下不可动态扩池。
- `[CURRENT]` 渲染前置条件：渲染器调用前必须 `make_current`；能力探测（vendor/driver/context 能力）必须在活上下文上查询；统一 linear frame 要求 `(core_33 || gles3) && float_color_buffer`，zcsr_light2d 另需 `mrt4`，DISPLAY 离屏目标需要 `srgb8_color_buffer`。不满足时 `zcsr_gl_create` 直接失败，不退回软件路径。
- `[UNIMPLEMENTED]` engine 没有无头上下文 / EGL pbuffer 创建 API；harness 在无显示环境跑帧 needs the host to provide an invisible window, headless compositor, or pbuffer context; this host capability is not implemented。
- `[CURRENT]` 软件光栅（llvmpipe/softpipe/swrast）的像素结果不作为跨机/跨驱动验收对象；`zcsr_gl_gpu_info` 中的 software 标记仅用于分类报告。

## 6. Cross-platform comparison strategy

### 6.1 Environment layering (orthogonal to admission tiers L1/L2/L3)

- `[TARGET(CONTRACT)]` 先区分两条轴，避免混用：准入等级 L1/L2/L3 描述「被准入实现与参照实现之间在什么域上一致」，定义在 `docs/ADMISSION_CONTRACT.md`；本节的环境分层描述「两次比较所处的机器 / 驱动 / 平台接近度」，是 L3 pixel gate 的运行背景。两者正交：同一环境层内可以申报不同准入等级，同一准入等级也要在其适用环境层内比较。L1/L2/L3 的编号、epsilon 与通过口径归准入契约，本文不重定义。
- `[TARGET(CONTRACT)]` 像素比较按环境接近度分三层：
  - **层 A 同机 · 同驱动 · 同架构 · 同 build**：可做位级精确哈希（优先域 L linear frame 摘要；域 E 仅作同机显示层对照）。**只有在这一层，精确像素哈希是无条件门。**
  - **层 B 同厂跨驱动，或同厂跨 OS**：做容差比较（逐通道 epsilon / difference mask metric）；不要求位级一致，精确哈希不是这一层的门。
  - **层 C 跨厂 / 跨平台 / 移动 GLES / 软件光栅**：只做结构性比较（尺寸、提交/绘制调用计数、non-zero / alpha coverage mask、包围区域），或最宽口径容差；**精确像素哈希在这一层从来不是无条件门。**
- `[TARGET(CONTRACT)]` 闸门关系写死：精确像素哈希的无条件地位仅属于层 A；层 B / 层 C 一律走容差或结构判据。L3 pixel gate**不是**跨平台、cross-backend 的无条件逐像素精确哈希；不存在「层 C 阈值通过即可无条件验收」的条款，也不存在把精确哈希压到层 B / 层 C 当门的做法。
- `[TARGET(CONTRACT)]` L3 闸门的比较域、missing backend 跳过规则与域内容差由本文划定（§4、§5）；准入侧的等级编号、容差数值与通过/失败口径归 `docs/ADMISSION_CONTRACT.md`。两份文档冲突时，等级与验收以准入契约为准，比较域与环境分层以本文为准。

### 6.2 Preconditions for corpus and comparison

- `[TARGET(CONTRACT)]` 进入任何一层对照前，录制侧必须固定：build 配置、资产版本、字体与 texture quality preset、color-pipeline 描述符、窗口/viewport size、提交顺序与 `dt` 序列；这些不固定的差异在分层对照中先排除，不计入渲染偏差。

## 7. Unimplemented list

归属划分：录制/回放接线归 runtime/tools 侧；语料、runner 与对照工具归 zcsr_tools 工具层（与 `docs/ADMISSION_CONTRACT.md` §6.2 一致），不进 engine shipping 产物。engine 自身不提供下列任何一项。

| Item | Owner | Status | Notes |
| --- | --- | --- | --- |
| `ZCSR_FIXED_STEP_MS` 环境开关 | runtime/tools | `[UNIMPLEMENTED]` | 预期 runtime 边界解析毫秒→秒；engine 不读环境变量 |
| `--replay` 命令行 | runtime/tools | `[UNIMPLEMENTED]` | 录制文件选择与重放模式入口，player/shell 均未接线 |
| replay 录制/回放循环 | runtime/tools | `[UNIMPLEMENTED]` | 事件录制、时间轴重放、播种与对照调度 |
| 帧哈希计算（域 L / 域 E 摘要） | zcsr_tools | `[UNIMPLEMENTED]` | engine 不提供哈希入口；`zcsr_gl_read_rgba` 不产出哈希 |
| 语料库（corpus 存储与对照集） | zcsr_tools | `[UNIMPLEMENTED]` | 无存储格式、无基准集、无对照管线；shipping 产物不得携带语料 |
| headless harness（离屏上下文驱动、批量跑帧） | zcsr_tools / runtime | `[UNIMPLEMENTED]` | engine 无头/pbuffer 上下文 API 不存在 |
| `zcsr_gl_read_rgba` | engine 公开 API | `[CURRENT]` | 只是像素 readback；不是回放机制，不产出帧哈希，不构成确定性保证，不携带语料条目 |
