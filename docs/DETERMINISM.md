# DETERMINISM.md — 确定性回放契约

基线：当前工作树（engine 仓库，GPU-only 运行时）。本文只界定「确定性回放」在 engine / runtime / tools 之间的边界、帧哈希域归属与比较分层；不锁定历史提交行号，源码位置只用于核对，符号/函数名优先于行号。

**交叉引用**

- 渲染路径、颜色空间、G-buffer 事实以 `docs/RENDER2D_CONTRACT.md` 为准；投影 space 分类以 `docs/SPACE_CONTRACT.md` 为准。本文不重复定义它们。
- 准入等级 L1/L2/L3 的编号、容差数值、判据与验收口径由 `docs/ADMISSION_CONTRACT.md` 负责；其中 **L3 像素闸门的比较域与平台分层委托本文**（§4、§5、§6）。本文只定义比较分层的结构关系，**不复述、不重定义** L1/L2/L3 的编号含义与阈值。

**状态标签**（每条必须挂一个）

- `[CURRENT]`：当前主干已有行为，有实现/测试支撑，但未冻结为跨模块回放承诺。
- `[TARGET(CONTRACT)]`：公开契约承诺——回放成立时 engine 必须满足的边界；不表示已经跑通。
- `[UNIMPLEMENTED]`：目标能力当前不存在；归属 runtime 或 tools/harness 侧，不是 engine 契约。

---

## 1. 本文范围与仓库边界

- `[TARGET(CONTRACT)]` engine 只承诺**输入确定性**：在固定输入（按键/指针/提交序列）、固定资产（纹理/字体/工程数据）、宿主提供的 `dt` 与固定步长下，同一 engine 版本的状态推进与渲染提交可复现。录制、回放、时钟拥有、哈希计算、语料存储、准入判定都不属于 engine 契约。
- `[CURRENT]` 仓库分工：engine（本仓）提供模块与 `include/zcsr/` 共享契约头；runtime 宿主（相邻仓 `zcsr_runtime`）拥有窗口、主循环、时钟与模块调度；tools/编辑器/2.5D 工具与语料 harness 在独立仓库。engine 不包含它们的源码，也不知道产品类型。
- `[UNIMPLEMENTED]` 回放整条链路（录制 → 语料 → 重放 → 哈希对照）在两个仓库中均不存在；本文是目标边界契约，不是已实现功能说明。

## 2. 时间所有权

### 2.1 主循环时钟归 runtime 宿主

- `[TARGET(CONTRACT)]` **主循环时钟由 runtime 宿主拥有**。宿主读取墙钟、计算帧间隔，把 `dt`（秒）作为参数交给帧循环与模块 tick；engine 模块接受 `dt` 推进状态，不自己读墙钟来驱动模拟。
- `[CURRENT]` 已核对的宿主侧链路：runtime shell 在循环内用 `zcsr_clock_now_ns()` 取时刻，算出 `dt = (now - frame_start_ns)/1e9`（`dt <= 0` 时钳到 `1/60`），再调用 `zcsr_frame_loop_tick(loop, host, dt)`。帧循环的 tick 回调签名为 `bool (*zcsr_frame_tick_fn)(void* host, double dt, void* user)`，`dt` 是回调入参，不是模块自取。
- `[TARGET(CONTRACT)]` engine 侧禁止进入模拟状态路径的三类输入：
  1. **隐藏的墙钟读取**：任何读取单调钟/墙钟并用于推进游戏状态、动画计时、物理或 UI 时序的路径；回放时时间轴必须由宿主按录制时间轴重放 `dt`。
  2. **随机源**：状态推进不得依赖未播种/隐藏的随机数；如需随机，种子与序列必须由宿主在录制中固定并随回放重放。
  3. **线程竞争输入**：进入状态路径的输入（事件、提交、回调参数）必须在主线程时序内有序到达；worker 线程产物不得在无同步屏障的情况下被模拟读取。
- `[CURRENT]` 现存时钟读取清单与归类（核对位置见附录 A）：
  - `modules/input` 的 `zcsr_frame_timer`  pacing 工具与 `zcsr_clock_now_ns()`：帧率配速/事件时间戳用途；回放契约下它属于宿主 pacing 层，其读数不得回流模拟状态。
  - `modules/audiomix` 的 `CLOCK_MONOTONIC` 读取：音频输出线程的设备 pacing（按播放周期等待），是输出设备侧行为，不是模拟状态输入；音频回放不在 1.0 契约范围内。
  - `modules/core/log/log_platform.c` 的 `zcsr_log_os_now_ns()`：日志时间戳，纯诊断用途。
- `[TARGET(CONTRACT)]` 诊断/配速/音频路径上现存的时钟读取允许保留，但必须证明其结果不参与可复现状态的计算；回放 harness 接入时若发现状态路径依赖墙钟，按回放缺陷登记，不在 engine 内偷偷改读法。

### 2.2 已核对的 fixed-step 宿主 API

- `[CURRENT]` 已核对签名（`zcsr_runtime/zcsr_frame_loop/include/zcsr_frame_loop.h:48`）：

  ```c
  void zcsr_frame_loop_set_fixed_step(zcsr_frame_loop* loop, double seconds);
  ```

  语义（同头文件 `:46-47` 注释，`src/frame_loop.c:82-90`、`:123-139` 实现）：
  - 参数单位是**秒**（`seconds`），不是毫秒；`0` 关闭固定步长，`dt` 原样透传。
  - 传正值后，帧循环把每次 tick 的 `elapsed_seconds` 累进 accumulator；accumulator 上限为 `fixed_step * 8`，单次 tick 最多 8 个子步，避免 debugger 暂停后的螺旋追赶。
  - 固定步长模式下，下发给模块 tick 的 `dt` 是常量 `fixed_step`；关闭时下发的是原始 `elapsed_seconds`。
- `[TARGET(CONTRACT)]` engine 不调用这个 API，也不感知步长模式；它只对收到的 `dt` 负责。固定步长选择是宿主配置。

## 3. 已有 fixed-step API 与目标 env/CLI 的关系

- `[CURRENT]` 现有 fixed-step 能力只是 runtime 库内的函数调用（`zcsr_frame_loop_set_fixed_step`），没有环境变量包装，没有命令行入口，没有录制/回放接线。
- `[UNIMPLEMENTED]` 以下目标项全部属于 runtime/tools 与 zcsr_tools 侧，**不是 engine 契约**，当前代码中不存在（已在 runtime 仓与 engine 仓检索确认）：
  - `ZCSR_FIXED_STEP_MS` 环境开关：预期由 runtime 边界解析（毫秒→秒后转成上面的 `seconds` 参数）；engine 不读环境变量。
  - `--replay` 命令行：预期由 runtime player/tools 解析，选择录制文件与重放模式。
  - replay 录制/回放循环：输入事件录制、时间轴重放、状态播种与对照调度，归属 runtime/tools 与 zcsr_tools 侧。
- `[TARGET(CONTRACT)]` engine 侧对此能承诺的只有：给定同样的 `dt` 序列、同样的输入序列与同样的资产，状态推进与渲染提交可复现；时钟固定化、步长固定化、录制重放由宿主保证。
- `[CURRENT]` 现有 CLI/env 对照（避免误记为已实现）：runtime 现有命令行只有 `autoquit`（shell 无头自测）与 player 的 `--play <project.uireproj>`；现有环境变量为 `ZCSR_FONT_PX`、`ZCSR_LAYOUT_PATH`。没有 `--replay`，没有 `ZCSR_FIXED_STEP_MS`。

## 4. 帧哈希域：linear 与 encoded

### 4.1 域 L — present 前的 linear 帧

- `[CURRENT]` 两条渲染路径（Path A 立即精灵/实例/UI；Path B Light2D G-buffer + 延迟合成）都写入同一个 **RGBA16F 线性帧目标**（`frame_tex`）。此目标在 `zcsr_gl_frame_encode` 之前，是线性域像素，未经过显示 LUT。
- `[TARGET(CONTRACT)]` 域 L 的边界到函数级：任何 `begin/submit/flush`、Light2D 几何与合成结束、`zcsr_gl_clear*` 之后，`zcsr_gl_present` 与 `zcsr_gl_read_rgba` 触发 encode 之前，帧内容都在域 L。
- `[UNIMPLEMENTED]` 目前没有公开的线性帧 readback API；harness 要在域 L 取帧，需要离屏 FBO 读回 RGBA16F 目标，该 harness 能力未实现。

### 4.2 域 E — present 后的 encoded 帧

- `[CURRENT]` `zcsr_gl_present()` 在目标为默认帧缓冲时，先经 color-pipeline LUT 把线性帧编码一次，再交换缓冲；任何路径都不在此之前写显示域像素。
- `[CURRENT]` `zcsr_gl_read_rgba()` 属于**域 E**：默认帧缓冲目标下，它按需触发同一次 encode，再以 `GL_RGBA / GL_UNSIGNED_BYTE` 读回紧凑打包的 **encoded RGBA8**（自上而下行序）。它是编辑器/工具截图用途的 readback。
- `[CURRENT]` 离屏目标例外：当 `zcsr_gl_set_target()` 绑定了非零纹理时，`zcsr_gl_read_rgba` 直接读回该绑定 FBO 纹理，不做 encode；此时读回内容的域跟随绑定目标自身，不默认归域 E。
- `[TARGET(CONTRACT)]` 域 E 受显示层因素影响：LUT/传输描述符可被宿主替换（`zcsr_gl_set_color_pipeline`），8-bit 量化、sRGB 转换与驱动取整都在这一层发生。域 E 的像素差异可能来自显示层配置，不等于场景状态差异。

### 4.3 语料权威域裁定

- `[TARGET(CONTRACT)]` **语料权威域为域 L（present 前 linear RGBA16F）**；域 E 只作为同机截图/显示层对照，不作为跨机语料基准。
- 裁定理由：
  1. **隔离显示编码污染**：LUT、显示传输曲线、色管描述符是宿主/显示层配置；切换 pipeline 会改变域 E 像素而不改变场景状态。用域 L 比较，避免把显示层差异误判为回放偏差。
  2. **隔离位深与取整差异**：域 E 是 8-bit 编码结果，跨驱动/跨平台的 gamma 取整、量化路径不同；域 L 的半浮点帧直接对照几何、提交顺序、混合与光照合成结果。
  3. **对齐 engine 承诺面**：engine 的可复现产物是线性帧上的状态输出；显示编码是之后的一次确定变换，不该进入语料的主比较面。
- `[UNIMPLEMENTED]` 域 L 的帧摘要（哈希/采样）计算与语料存储均未实现；接入时先定域 L 读回路径，再谈域 E 对照。

### 4.4 scene-only 与含 UI/overlay 子域

- `[TARGET(CONTRACT)]` 在域 L 内再分两个哈希子域：
  - **scene-only**：只含游戏/模块提交的场景内容（精灵、quad、实例、Light2D 几何与合成）。
  - **含 UI/overlay**：在 scene-only 之上叠加 HUD 文字、设置浮层、编辑器/2.5D overlay 等宿主界面内容。
- `[CURRENT]` UI/overlay 归属：`zcsr_gl_draw_text`、`fill_rect`、`draw_line` 等原语由 engine 提供，但**engine 不把提交分类为 scene 或 UI**；分类发生在宿主边界。runtime shell 的模块 chrome 与 settings overlay 在模块帧之后、`present` 之前由 shell 绘制；编辑器/2.5D overlay 属于 tools 仓。
- `[TARGET(CONTRACT)]` **默认语料口径为 scene-only**；UI/overlay 单独记一个子域哈希，除非录制时显式要求，否则不进默认语料。overlay 内容随宿主版本/字体/布局变化，混入场景语料会抬高跨机对照的噪声面。

## 5. Headless 语料范围

### 5.1 可在无可见窗口 / 离屏 FBO 下跑的子集

- `[TARGET(CONTRACT)]` 只要存在一个当前 GL 上下文（可见/不可见/宿主提供均可），以下子集可在离屏方式下驱动并取帧：
  - Path A 立即精灵、quad、实例（含 plain/compact 条目）提交与批处理；
  - Path B Light2D G-buffer、光照合成；
  - 离屏 render-to-texture（`zcsr_gl_set_target` 绑定纹理）及其离屏目标 readback；
  - CPU 侧记录/状态检查（提交序列、实例计数、选择/剔除统计）。
- `[CURRENT]` 现有先例：同机 offscreen dump 的 SHA-256 对照用于性能路径比对（见仓库外 evidence store 的 `PERFORMANCE.md`）；它是同机内部 pixel gate，不是回放语料 harness。

### 5.2 必须真窗口 / 原生 surface 的子集

- `[CURRENT]` 以下路径依赖原生表面，离屏 FBO 替代不了：
  - GL 上下文创建本身：Win32 wgl / X11 GLX / Cocoa NSOpenGL 均在 surface 上建上下文；Android 走 `ANativeWindow` 生命周期绑定。
  - 默认帧缓冲的 `present`/交换、OS 事件泵、vsync 行为；
  - 基于窗口矩形的屏幕截图采集（现有脚本走 Win32 窗口矩形 + 位图抓取）；
  - 音频输出设备链路（音频不在图形回放语料内）。

### 5.3 surface 池与 present 前置条件约束

- `[CURRENT]` surface 是不透明原生顶层表面；创建/销毁只支持主线程，非线程安全。surface 走固定池（`ZCSR_SURFACE_POOL`，容量 4），零堆策略下不可动态扩池。
- `[CURRENT]` 渲染前置条件：渲染器调用前必须 `make_current`；能力探测（vendor/driver/context 能力）必须在活上下文上查询；统一线性帧要求 `(core_33 || gles3) && float_color_buffer`，Light2D 另需 `mrt4`，DISPLAY 离屏目标需要 `srgb8_color_buffer`。不满足时 `zcsr_gl_create` 直接失败，不退回软件路径。
- `[UNIMPLEMENTED]` engine 没有无头上下文 / EGL pbuffer 创建 API；harness 要在 CI 无显示环境跑帧，需要宿主侧提供不可见窗口、Weston headless 之类合成器或 pbuffer 上下文，该宿主能力未实现。
- `[CURRENT]` 软件光栅（llvmpipe/softpipe/swrast）当前可用于逻辑验证；其像素结果不作为跨机/跨驱动验收对象，`zcsr_gl_gpu_info` 中的 software 标记仅用于分类报告。

## 6. 跨平台比较策略

### 6.1 环境分层（与准入等级 L1/L2/L3 正交）

- `[TARGET(CONTRACT)]` 先区分两条轴，避免混用：准入等级 L1/L2/L3 描述「被准入实现与参照实现之间在什么域上一致」，定义在 `docs/ADMISSION_CONTRACT.md`；本节的环境分层描述「两次比较所处的机器 / 驱动 / 平台接近度」，是 L3 像素闸门的运行背景。两者正交：同一环境层内可以申报不同准入等级，同一准入等级也要在其适用环境层内比较。L1/L2/L3 的编号、epsilon 与通过口径归准入契约，本文不重定义。
- `[TARGET(CONTRACT)]` 像素比较按环境接近度分三层：
  - **层 A 同机 · 同驱动 · 同架构 · 同 build**：可做位级精确哈希（优先域 L 线性帧摘要；域 E 仅作同机截图对照）。**只有在这一层，精确像素哈希是无条件门。**
  - **层 B 同厂跨驱动，或同厂跨 OS**：做容差比较（逐通道 epsilon / 差分掩码类指标）；不要求位级一致，精确哈希不是这一层的门。
  - **层 C 跨厂 / 跨平台 / 移动 GLES / 软件光栅**：只做结构性比较（尺寸、提交/绘制调用计数、非零/alpha 掩码、包围区域），或最宽口径容差；**精确像素哈希在这一层从来不是无条件门。**
- `[TARGET(CONTRACT)]` 闸门关系写死：精确像素哈希的无条件地位仅属于层 A；层 B / 层 C 一律走容差或结构判据。L3 像素闸门**不是**跨平台、跨后端的无条件逐像素精确哈希；不存在「层 C 阈值通过即可无条件验收」的条款，也不存在把精确哈希压到层 B / 层 C 当门的做法。
- `[TARGET(CONTRACT)]` L3 闸门的比较域、缺后端跳过规则与域内容差由本文划定（§4、§5）；准入侧的等级编号、容差数值与通过/失败口径归 `docs/ADMISSION_CONTRACT.md`。两份文档冲突时，等级与验收以准入契约为准，比较域与环境分层以本文为准。

### 6.2 语料与对照的前置条件

- `[TARGET(CONTRACT)]` 进入任何一层对照前，录制侧必须固定：build 配置、资产版本、字体与纹理质量预设、color-pipeline 描述符、窗口/视口尺寸、提交顺序与 `dt` 序列；这些不固定的差异在分层对照中先排除，不计入渲染偏差。

## 7. 未实现清单

归属划分：录制/回放接线归 runtime/tools 侧；语料、runner、对照与报告工具归 zcsr_tools 工具层（与 `docs/ADMISSION_CONTRACT.md` §6.2 一致），不进 engine shipping 产物。engine 自身不提供下列任何一项。

| 项 | 归属侧 | 状态 | 说明 |
| --- | --- | --- | --- |
| `ZCSR_FIXED_STEP_MS` 环境开关 | runtime/tools | `[UNIMPLEMENTED]` | 预期 runtime 边界解析毫秒→秒；engine 不读环境变量 |
| `--replay` 命令行 | runtime/tools | `[UNIMPLEMENTED]` | 录制文件选择与重放模式入口，player/shell 均未接线 |
| replay 录制/回放循环 | runtime/tools | `[UNIMPLEMENTED]` | 事件录制、时间轴重放、播种与对照调度 |
| 帧哈希计算（域 L / 域 E 摘要） | zcsr_tools | `[UNIMPLEMENTED]` | engine 不提供哈希入口；`zcsr_gl_read_rgba` 不产出哈希 |
| 语料库（corpus 存储与对照集） | zcsr_tools | `[UNIMPLEMENTED]` | 无存储格式、无基准集、无对照管线；shipping 产物不得携带语料 |
| headless harness（离屏上下文驱动、批量跑帧） | zcsr_tools / runtime | `[UNIMPLEMENTED]` | engine 无头/pbuffer 上下文 API 不存在 |
| `zcsr_gl_read_rgba` | engine 公开 API | `[CURRENT]` | 只是 readback：供编辑器/工具截图；不是回放机制，不产出帧哈希，不构成确定性保证，不携带语料条目 |

## 附录 A. 已核对代码位置

### A.1 runtime（相邻仓，只读参考；HEAD 4628420）

- `zcsr_runtime/zcsr_frame_loop/include/zcsr_frame_loop.h:20` — tick 回调签名 `double dt` 入参。
- `zcsr_runtime/zcsr_frame_loop/include/zcsr_frame_loop.h:46-49` — `zcsr_frame_loop_set_fixed_step(loop, seconds)` 声明与语义注释；`0` 关闭固定步长。
- `zcsr_runtime/zcsr_frame_loop/src/frame_loop.c:82-90` — setter/getter 实现；`seconds > 0.0 ? seconds : 0.0`，重置 accumulator。
- `zcsr_runtime/zcsr_frame_loop/src/frame_loop.c:123-139` — accumulator 累加、`8×` 上限、单 tick 最多 8 子步；固定步长模式下发常量 `fixed_step` 作为 `dt`。
- `zcsr_runtime/zcsr_runtime_shell/src/runtime_shell.c:1106-1109` — 宿主取墙钟算 `dt` 并调用 `zcsr_frame_loop_tick`。
- `zcsr_runtime/zcsr_runtime_shell/src/runtime_shell.c:1120-1124` — settings overlay 由 shell 在模块帧后绘制。
- `zcsr_runtime/zcsr_runtime_shell/src/runtime_shell.c:775` — 现有 CLI 仅 `autoquit`。
- `zcsr_runtime/player/player_module.c:460` — 现有 CLI 仅 `--play <project.uireproj>`。
- `zcsr_runtime/zcsr_runtime_shell/src/runtime_shell.c:852`、`:892` — 现有环境变量 `ZCSR_FONT_PX`、`ZCSR_LAYOUT_PATH`；无 `ZCSR_FIXED_STEP_MS`。

### A.2 engine（本仓；HEAD 010c136）

- `include/zcsr/gl_render.h:13-19` — 两条路径共享一个 RGBA16F 线性帧目标；`present`/`read_rgba` 经 LUT 恰好一次写成显示编码 RGBA8。
- `include/zcsr/gl_render.h:154-156` — `zcsr_gl_present` 声明：编码统一线性帧后交换。
- `include/zcsr/gl_render.h:157-164` — `zcsr_gl_read_rgba` 声明与注释：encoded RGBA8 readback。
- `modules/glrender/glrender.c:131-142` — `zcsr_gl_present` 实现：默认目标下 `zcsr_gl_frame_encode` 后 `zcsr_gl_swap`。
- `modules/glrender/glrender.c:144-175` — `zcsr_gl_read_rgba` 实现：默认目标按需 encode；离屏目标绑定 FBO 直读；`glReadPixels` 为 `GL_RGBA / GL_UNSIGNED_BYTE`。
- `modules/glrender/glrender_core.c:509` — `zcsr_gl_frame_encode` 编码入口。
- `include/zcsr/clock.h:10,15-19` — engine 单调钟与固定步长 pacer 工具（宿主 pacing 层用途）。
- `modules/input/input.c:446-470` — `zcsr_frame_timer` 实现，读 `zcsr_clock_now_ns()`。
- `modules/audiomix/audiomix.c:2835-2869` — 音频输出线程设备 pacing 的单调钟读取。
- `modules/core/log/log_platform.c` — `zcsr_log_os_now_ns()` 日志时间戳时钟读取。
- `include/zcsr/platform.h:49-67` — surface 不透明原生顶层表面；主线程创建/销毁。
- `modules/platform/platform_internal.h:111` — `enum { ZCSR_SURFACE_POOL = 4 }`；`docs/ARCHITECTURE.md` 零堆固定池说明。
- `include/zcsr/gl_render.h:106-113` — 能力门：`float_color_buffer` / `mrt4` / `srgb8_color_buffer` 用途。
- 仓库外 evidence store 的 `PERFORMANCE.md:84-90` — 同机 offscreen dump SHA-256 性能对照先例。
