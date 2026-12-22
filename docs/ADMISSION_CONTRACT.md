# ADMISSION_CONTRACT.md — external implementation admission / func_id / registry contract

本文是 ZCSR 对「引擎之外的实现（host 产品、工具层、domain pack、测试件）如何被引擎识别、编入与准入判定」的唯一契约。它只规定 ABI、id 段、注册表形态、编入边界、zero-heap policy boundary 与准入级别；projection-space bundle 以 `docs/SPACE_CONTRACT.md` 为准，默认 2.5D 渲染空间以 `docs/RENDER2D_CONTRACT.md` 为准，L3 像素闸门的比较域与平台分层以 `docs/DETERMINISM.md` 为准。

## Status labels

每条小节挂一个标签，标签含义沿用 `docs/RENDER2D_CONTRACT.md §"0. Two render paths coexist"` 的约定：

- **CURRENT**：当前主干源码 / 测试可核实的实际行为。
- **TARGET(CONTRACT)**：目标公开契约；必须由后续实现或测试证明，不表示已经跑过。
- **UNIMPLEMENTED**：当前树中不存在；禁止在本文或后续代码里把它写成已实现。

---

## 1. `func_id` ABI

### 1.1 Stable numeric id as dispatch key [TARGET(CONTRACT)]

每个可被准入的外部实现入口由一个 **稳定数值 `func_id`** 标识。运行时分派以该数值为键：注册表条目按数值检索 / 顺序匹配，不解析字符串。

- `func_id` 是固定宽度的无符号整数（目标 ABI：`uint16_t` 位宽段，值域见 1.2），随 `include/zcsr/` 下的 ABI 头暴露；当前树中该头文件 **不存在**（见 §7）。
- 分派签名由固定函数指针类型强制类型安全，形态与现有 `zcsr_slot_fn` 固定签名一致（`include/zcsr/signal.h` 的 `zcsr_slot_fn`）；签名不符是编译期错误，不靠运行期检查兜底。
- 数值 id 是跨构建、跨版本的持久身份：同一份实现的 `func_id` 不随编译选项、目标平台或链接顺序改变。

### 1.2 Namespace segments [TARGET(CONTRACT)]

16 位 `func_id` 划分为下列段。段边界是 ABI 的一部分，新增段只能在 major 版本升级时调整（见 1.3）。

| 段 | 值域（十六进制） | 归属 | 是否进入 shipping 产物 |
|---|---|---|---|
| engine core | `0x0000 – 0x0FFF` | 引擎核心模块（`modules/` 下随仓库发布的实现） | 是 |
| 外部扩展 | `0x1000 – 0x6FFF` | 静态编入的 host 产品、工具层（zcsr_tools）、domain pack 实现 | 按消费方产物决定；引擎自身 shipping 表不含本段条目 |
| 保留扩展子段 | `0x7000 – 0x7FFF` | 预留未来扩展族；当前不得分配 | 否 |
| 测试私有 | `0x8000 – 0x8FFF` | 测试件、fuzz 件、本地探针专用 | **否**，只允许出现在 test target |
| 未分配 / 未划分 | `0x9000 – 0xEFFF` | 空闲保留带：当前 **不得分配、不得预占**；仅在 major 版本升级时按 §1.3 规则重新划分，划分前不属于任何归属 | 否 |
| 保留 / 哨兵 | `0xF000 – 0xFFFF` | 未注册、空条目、epoch 标记等非法 / 哨兵值 | 否 |

- 段归属按 **实现归属** 划分，不按文件路径或模块名标签划分；与 zero-heap policy 的“不按路径扩大豁免”原则对齐（`docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`）。
- `0x9000 – 0xEFFF` 当前为空，是有意未划分而非遗漏：16 位值域在既有段之外预留一段空闲带，避免次版本内临时扩段；该带内任何 id 在划分前都按未注册处理（fail-closed，见 §1.4）。
- 空闲带的划分只能随 major 版本升级进行，且划分动作本身受 §1.3 约束：已发布 id 不复用、不改序；新段从空闲带边界起编，不得回填既有废弃空洞。
- 外部扩展段内部的子族再细分由分配表在构建期登记，不在运行期协商。

### 1.3 Versioning, reservation and reuse rules [TARGET(CONTRACT)]

- id 分配与 ABI 版本挂钩，版本号以 `include/zcsr/version.h `ZCSR_VERSION_MAJOR/MINOR/PATCH`` 的 `ZCSR_VERSION_MAJOR/MINOR/PATCH` 为准。
- **一经分配，不得复用，不得改序**：
  - 一个已发布的 `func_id` 即使对应实现被废弃，其数值也永久保留为空洞，不得重新分配给另一个实现；
  - 既有条目在表中的相对顺序不得在补丁 / 次版本内重排；需要重排只能随 major 版本升级并在版本说明中显式声明。
- 废弃条目标记为 deprecated，保留段位用于兼容性排查；不得通过「删除旧条目、把新实现塞进旧编号」的方式表面保持数量不变。
- 测试私有段条目不参与版本兼容承诺；其 id 不得在 shipping 构建中出现。

### 1.4 Strings are build-time lookup checks only [TARGET(CONTRACT)]

- **禁止用字符串做运行时分派**。准入路径的运行期键是数值 `func_id`，不存在按名称查找实现的运行期接口。
- 字符串（人类可读标签 / 符号名）唯一合法用途是 **构建期查表校验**：在构建期生成或静态断言 `func_id ↔ 名称` 的映射一致性，如同 signal 的编译期 X-macro 表在构建期展开（`include/zcsr/signal.h` 的 `ZCSR_DEFINE_ROUTER` X-macro）。
- 这与 signal 模块既有契约一致：连接表是编译期 `static const` 表，不做运行期注册（`include/zcsr/signal.h "No heap, no dynamic registry"`；`modules/signal/signal.c module-header comment`）。说明：`modules/signal/signal.c` 的 `zcsr_emit` label walk 表遍历仍是 `strcmp` 标签匹配；那是 signal 既有实现，准入契约的 `func_id` 路径按数值优先设计，不得照搬字符串分派。
- 运行期收到未注册 / 越界 `func_id` 必须 fail-closed（未匹配、显式报错），不得退化为字符串猜测或兜底实现。

---

## 2. Registry shape

### 2.1 Target shape: compile-time `static const` table [TARGET(CONTRACT)]

- 准入注册表是一张 **编译期构建的只读常量表**：`static const` 条目数组，条目至少包含 `func_id`、固定签名的函数指针、级别声明（L1/L2/L3，见 §5）与 ABI 版本标记。
- 表由 X-macro 列表或显式静态初始化在编译期展开；运行期只做固定遍历 / 数值检索，不申请、不修改表项。形态参照现有 `zcsr_conn` 表与 `ZCSR_DEFINE_ROUTER` 展开方式（`include/zcsr/signal.h` 的 `zcsr_conn` / `ZCSR_DEFINE_ROUTER`）。
- 当前树中 **不存在** 注册表头文件与表定义（见 §7）；本节是目标契约，不是现有实现描述。

### 2.2 Contract conflict: dynamic loading is rejected [CURRENT + TARGET(CONTRACT)]

动态注册 / 动态加载（`dlopen`、运行期注册 API、可执行文件自登记）在本仓库被拒绝；其与以下既有契约直接冲突。

1. **与「No heap, no dynamic registry」直接冲突。**
   signal 契约明确：连接表在编译期构建，`no malloc, no runtime registration`（`include/zcsr/signal.h "No heap, no dynamic registry"`；`modules/signal/signal.c module-header comment`）。动态注册表必须提供可变表结构与注册入口，其登记记录、扩容与查找结构无法落在编译期常量内存里，与该契约矛盾。

2. **违反 zero-heap policy 的 third-party allocation boundary。**
   `docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"` 规定：zcsr 自有源码不得直接或经包装间接调用 `malloc/calloc/realloc/free`；第三方分配边界仅限系统 / 第三方库在其 API 实现内部的分配，以及 OS API 创建管理的原生资源。注册表登记簿、查找表、句柄表属于 zcsr 自有的数据存储，按该边界必须使用 caller-provided buffer、模块级固定存储或预声明容量的静态池；动态注册所依赖的堆分配不在该边界范围内，且不得凭「适配层」标签扩大豁免（`docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`）。

3. **破坏 ABI 稳定性。**
   `func_id` 与表条目是跨构建、跨版本的持久身份（§1.3）。运行期符号查找把实现身份推迟到加载时解析，不同构建产物的链接顺序、符号可见性、版本混合都会改变「哪个实现响应哪个 id」，与固定数值 id 的 ABI 承诺不兼容。

4. **跨平台符号可见性不可移植。**
   仓库目标平台覆盖 Windows / Linux / Android / macOS（`docs/ARCHITECTURE.md §"Platform Backends"`）。动态符号查找在各平台机制不同（`GetProcAddress` / `dlsym` / `NSBundle` / Android 符号导出规则），可见性与导出表控制零散；编译期静态链接把解析固定在链接期，避免在各 backend 重复实现一套运行期符号协议。

5. **破坏确定性回放的可复现性。**
   动态加载 / 动态注册的结果受加载顺序、环境变量、插件目录、进程内登记时序影响；同一输入在两次运行中可能解析到不同实现或不同表序，确定性回放无法复现。编译期常量表在相同源码与构建配置下产出固定、有序、可复现的条目集合。

### 2.3 Registry is a read-only constant table with no heap [TARGET(CONTRACT)]

- 注册表条目存放在只读常量段（rodata）：`static const` 初始化，运行期不可变，不经过堆分配，不依赖模块级可变数组在启动时填充。
- 表本身不持有任何 zcsr 自有的堆状态；条目指向的实现若需要私有状态，按 §4 使用 caller-provided buffer 或固定存储。
- 注册表不提供运行期 `register / unregister / add / remove` 接口（拒绝清单见 §3.3）。

---

## 3. How external implementations are compiled in

### 3.1 Compilation model: CMake target plus static linking [CURRENT mechanism; TARGET(CONTRACT) admission form]

- 引擎现有模块均以独立 CMake `STATIC` 目标编入，只链接共享契约头：`zcsr_module()` 生成 `zcsr_<name>` 静态库并 `PUBLIC zcsr_contracts`（`CMakeLists.txt` 的 `zcsr_module()`）；契约面由 `zcsr_contracts` INTERFACE 目标暴露（`CMakeLists.txt` 的 `zcsr_contracts` INTERFACE target）。
- 外部实现沿用同一模型：以独立 CMake target（`STATIC` 库或 `INTERFACE` 聚合）进入构建，在链接期静态编入消费方；条目经编译期常量表（§2.1）挂到准入路径。
- 工具层消费引擎的既有模型：`zcsr_tools` 通过引擎 CMake target 消费引擎，不把引擎模块 `.c` 编译进工具可执行文件（`zcsr_tools/CMakeLists.txt` 的 engine-target consumption）。外部实现对引擎的反向依赖也遵守同一方向。

### 3.2 Header boundary: ABI declarations only [TARGET(CONTRACT)]

- 引擎对外头文件（`include/zcsr/`）只暴露 ABI 声明：固定签名的函数指针类型、`func_id` 段常量、级别 / 判据常量、表条目结构声明。
- 实现函数体属于模块翻译单元或静态 target；**不在头文件内写实现逻辑**。头文件中允许编译期宏展开与 `static inline` 的纯转发（沿用 `include/zcsr/signal.h` 的 `ZCSR_DEFINE_ROUTER` 形态），但不允许把可被准入的实现逻辑内联进头文件。
- 零耦合约束继续有效：模块源码只能包含 `include/zcsr/` 下的共享契约头，不得跨模块包含其它模块头（`docs/ARCHITECTURE.md §"Zero-Coupling Policy"`，构建期由 `tools/check_no_cross_includes.sh` 校验）。

### 3.3 Accepted list / rejected list [TARGET(CONTRACT)]

**可接受：**

- 独立 CMake `STATIC` / `INTERFACE` target，在消费方构建中链接编入；
- 函数指针符合固定 ABI 签名，类型安全在编译期强制；
- 表条目经 X-macro 或显式静态初始化进入编译期 `static const` 表；
- 实现私有状态使用 caller-provided buffer、模块级固定存储或预声明容量静态池（`docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`）；
- 测试私有段条目只编进 test target，不进入 shipping 表；
- 外部 target 仅通过 `include/zcsr/` 契约头与引擎交互。

**不可接受：**

- 运行期动态加载：`dlopen` / `dlsym` / `GetProcAddress` / `NSBundle` 等任何运行期符号查找；
- 运行期发现并加载的插件文件（`.so` / `.dll` / `.dylib` / `.bundle`）；
- 可执行文件内私自注册：静态初始化器 / 构造函数段自登记（如构造函数属性、初始化段宏、CRT 初始化段）在程序启动时把条目塞进注册表；
- 头文件内联实现：在公开头文件里写实现函数体逻辑；
- 运行期 `register / unregister / add / remove` 等可变注册表 API；
- 把语料、准入 runner、对照工具编进引擎 shipping target；
- 跨模块包含或绕开契约头直接依赖其它模块内部头；
- 运行期按字符串名称查找 / 兜底匹配实现（§1.4）。

---

## 4. Zero-heap exception boundary (admission side)

### 4.1 Pure function implementations must be heap-free [TARGET(CONTRACT)]

- 申报准入的纯函数实现（L1 级，见 §5.1）属于 zcsr 自有源码 / 其静态编入的实现，不得直接调用 `malloc/free/calloc/realloc`，也不得经自定义包装函数间接执行分配；判定标准沿用 `docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`。
- 其私有状态、暂存区、环形缓冲等 zcsr 自有的数据存储，必须使用 caller-provided buffer、模块级固定存储或预声明容量的静态池；把 zcsr 分配的指针传给系统库不改变分配归属（`docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`）。

### 4.2 Exceptions follow the authoritative definition, not module names or paths [CURRENT reference]

- 第三方分配边界 **完全沿用** `docs/ARCHITECTURE.md` §"Third-Party Allocation Boundary"：仅包括系统 / 第三方库在其 API 实现内部的分配，以及 OS API 创建管理的原生资源。
- 准入侧不得新增豁免类别：不得凭模块名、文件路径、「platform backend」「适配层」「系统库桥接」标签把 zcsr 自有存储判为例外；代码审查与 CI 按直接分配调用与间接分配包装检查（`docs/ARCHITECTURE.md §"Third-Party Allocation Boundary"`）。
- 注册表本身是 §2.3 的只读常量表，不引入堆；表条目指向的系统库交互仍受上述边界约束。

---

## 5. L1/L2/L3 declarations and tolerance definitions

准入级别描述「实现与参照实现之间在什么域上一致」。判据常量由引擎侧提供（§6），runner 按常量执行比较。

### 5.1 L1 — pure CPU math / behavior match [TARGET(CONTRACT); tolerance follows CURRENT tests]

- **判定对象**：同一 CPU 参照实现与被准入实现的标量 CPU 数学结果（投影、变换、颜色换算、排序键等纯计算），以及结构性行为（条目顺序、枚举取值、拓扑 / 计数不变量）。
- **数值判据**：标量浮点比较采用绝对 + 相对混合容差

  ```
  |a − b| ≤ ε_abs + ε_rel · |b|
  ```

  - `ε_abs = 1e-4f`（普通 CPU 投影 / 变换量纲）；
  - `ε_rel = 1e-5f`；
  - 近零保护：`|b| < 1e-6f` 时只按绝对容差比较，避免相对项被零值放大；
  - 往返恒等类不变量收紧到 `ε_abs = 1e-5f`。
- **精确项**：结构性行为（顺序、计数、枚举、命中 / 未命中判定）不使用 epsilon，必须逐位 / 逐值一致。
- 测试侧容差参照：`tests/test_light2d_math.c` 使用 `1e-4f` 绝对容差；
  `tests/audit/test_camera3d.c` 覆盖 `zcsr_camera_3d_persp`（look_at /
  project / inverse pick / billboard / px_per_unit），逐用例容差为基向量 `1e-5f`、
  投影匹配 `1e-3f`、屏幕锚点 `0.01–0.05f`、俯仰/像元 `0.5f`（CTest 名
  `camera3d_test`）；`tests/test_scene_submit.c` quad 往返量用
  `1e-5f`（相机桥接 ppu/shear/center 用 `1e-4f`）。

### 5.2 L2 — CPU and GPU use the same formula [TARGET(CONTRACT)]

- **判定对象**：同一公式在 CPU 路径与 GPU 路径上的结果一致；GPU 侧按 **float32** 计算口径比较。L2 只要求同式一致，不要求位级相同。
- **数值判据**（归一化颜色 / 线性值域，`[0,1]`）：

  ```
  |a − b| ≤ max(ε_abs2, ε_rel2 · |b|)
  ```

  - `ε_abs2 = 2e-3f`；
  - `ε_rel2 = 1e-3f`；
  - 空间坐标等非 `[0,1]` 量纲的域，使用引擎 ABI 头中按域声明的更宽常量；未声明域不得自行放宽。
- float32 舍入、驱动侧运算重排带来的偏差在容差内吸收；超出容差即 L2 不通过，不得以「GPU 精度天生如此」豁免。
- color pipeline test-side tolerance：`tests/test_color_pipeline.c` 在 sRGB/linear 换算上使用 `0.002f` 量级容差，与 `ε_abs2` 同量级。
- 申报 L2 的实现必须在条目上声明其 GPU carrier 与适用域；无 GPU carrier 的实现不得申报 L2。

### 5.3 L3 — pixel gate [TARGET(CONTRACT); comparison domain in DETERMINISM.md]

- **判定对象**：渲染路径最终像素输出的闸门比较。
- **归属声明**：L3 的比较域（通道范围、alpha / 覆盖率、分辨率、帧序号）与平台分层（Path A / Path B, backend, GPU vendor and driver tier）由 `docs/DETERMINISM.md` 负责定义；本文只引用它，**不代为定义域、容差表或分层规则**。
- **L3 不是无条件精确哈希**：像素比较只在 `docs/DETERMINISM.md` 为该域划定的闸门内进行，带其自身的分层、missing-backend skip rule 与域内容差；不得把 L3 表述为跨平台、cross-backend、无条件逐像素精确哈希，也不得在本文冻结一个通用精确像素哈希口径。
- 媒体有损格式既有的像素 ±8 通道容差（`docs/MEDIA_T0_SPEC.md §"6. Fixture specification"`）是既有 media decode contract，不等同于 L3 闸门口径；L3 口径以 `docs/DETERMINISM.md` 为准。

### 5.4 Which tier governs admission acceptance [TARGET(CONTRACT)]

- **L1 是准入地板**：任何 `func_id` 条目必须先通过 L1；L1 不通过即不予准入，L2 / L3 不能替代 L1 的数值与结构检查。
- **L2 按声明适用**：实现申报了 GPU carrier 的，必须在其声明域内通过 L2；纯 CPU 实现不要求 L2。
- **L3 按域适用**：仅当 `docs/DETERMINISM.md` 为该渲染域定义了像素闸门时，该域实现才需要过 L3；无像素闸门的域不把 L3 列为前置条件。
- 准入记录标注实际通过的最高级别（L1 / L2 / L3）；高级别通过不免除低级别的判据，低级别不通过不得用高级别结果覆盖。

---

## 6. Admission tool ownership

### 6.1 What the engine (this repository) provides [TARGET(CONTRACT)]

- ABI 类型签名、`func_id` 段划分与分配规则（§1）；
- 注册表形态与条目结构契约（§2）；
- 准入判据常量：L1 / L2 的 epsilon 与近零保护常量（§5.1-5.2）；
- 静态编入所需的 target / 契约头边界（§3）。

引擎 **不** 提供：语料数据集、准入 runner / 执行 harness、结果比较与对照汇总工具。

### 6.2 Corpus, runner and comparison tools belong to zcsr_tools [TARGET(CONTRACT)]

- 准入语料（输入样本、参照期望、场景定义）、runner harness（加载条目、按级别跑比较、收集结果）、对照 / 汇总工具归属 **zcsr_tools** 仓库。
- 归属依据：
  1. **引擎不链接测试代码**：参照 `docs/SPACE_CONTRACT.md §3（Registry scope and the Tier 0 baseline）`，测试侧以 id 为键查找不变量集，shipping 产品不链接测试代码；runner 与语料进入引擎 target 会破坏这条边界。
  2. **零耦合**：引擎只依赖共享契约头（`docs/ARCHITECTURE.md §"Zero-Coupling Policy"`）；语料与对照工具属于开发期产物，不属于运行时契约面。
  3. **shipping 产物不含 corpus**：发布产物不得携带测试样本与 harness；工具层是独立的开发工具仓库（`zcsr_tools/README.md`（scope/module list）），并通过 CMake target 消费引擎（`zcsr_tools/CMakeLists.txt` 的 engine-target consumption）。

### 6.3 Difference from repository-native tests [CURRENT]

- 本仓库 `tests/` 是仓库原生 CTest 契约测试，链接真实引擎模块目标（`tests/CMakeLists.txt`（CTest registration）；`tests/engine/CMakeLists.txt`（CTest registration））。
- CTest 条目数不是注册表规模；条目数由 `ctest -N` 决定，本契约不写死整数。
- 生产路径审计入口（CTest 条目，非准入 runner）：
  - `zcsr_linear_space_production`（`tests/audit/test_linear_space_production.c`）：
    经 Coordinator select → zcsr_light2d geometry + lighting （2D 与 2.5D）→ 3D binding →
    `zcsr_gl_3d_begin` / `draw_scene` / `end`；无可用 GL 上下文时跳过，
    不伪造上下文。scene_submit 3D 生产入口
    `zcsr_scene_submit_3d_begin_ortho` / `_persp` 先 bind 3D binding 再
    `zcsr_gl_3d_begin`；2.5D 排序键走 `zcsr_camera_2_5d_sort_key`。
  - 审计 CTest：`zcsr_light2d_test_a`、`zcsr_light2d_test_b`、
    `zcsr_glrender_3d_scale_test`、`camera3d_test`（源码 `test_camera3d.c` 覆盖
    `zcsr_camera_3d_persp`）、`zcsr_glrender_3d_shadow_test`、
    `gl_depth_stages`、`light2d_scene_lighting`；名单以 `tests/CMakeLists.txt` /
    `tests/engine/CMakeLists.txt` 注册为准。

---

## 7. Unimplemented list (UNIMPLEMENTED)

以下条目在当前树中 **不存在**；在被实现并由测试证明之前，不得写成已实现。

本表 **不是准入阈值表**：UNIMPLEMENTED 条目不挂 L1/L2/L3 等级、epsilon 或任何通过/拒绝判据；它们只记录目标槽位当前缺失，不构成已存在的验收阈值或阈值行。等级编号、容差数值与判定口径归 §1–§6 与 `docs/DETERMINISM.md` 的比较分层。

| 条目 | 状态 | 说明 |
|---|---|---|
| `include/zcsr/impl_registry.h` | **UNIMPLEMENTED** | 注册表头文件当前不存在；§2.1 的表形态是目标契约。 |
| `func_id` 表头文件（id 段常量 / 分配表 / 枚举头） | **UNIMPLEMENTED** | §1 的段划分与数值规则是目标契约，尚无对应头文件。 |
| 准入 runner / harness | **UNIMPLEMENTED** | 不在本仓库，也不在 zcsr_tools 当前树；归属见 §6.2。 |
| 准入语料 corpus | **UNIMPLEMENTED** | 同上；引擎 shipping 产物不得携带语料。 |
| `zcsr_space_bundle` C 类型 | **IMPLEMENTED（类型 + 谓词）** | `include/zcsr/space.h` 是唯一声明；表与拒绝谓词在 `modules/space/space.c`，`tests/test_space_attach.c` 钉住拒绝顺序与 cpu_map 未接线。渲染路径未调用该谓词；`cpu_map` 三槽位为 NULL。 |
| 旧相机模块 / 旧兼容路径 / 旧 `.proj` 公式工程与旧 codegen | **OUT_OF_CURRENT_CONTRACT** | 通用 `zcsr_camera`、`zcsr_scene_camera`、`zcsr_camera3d`，旧 `projection/height_shear.proj` 受限语法工程与旧 codegen 不属于当前契约；当前相机契约为四个 strong-typed cameras（`zcsr_camera_2d` / `zcsr_camera_2_5d` / `zcsr_camera_3d_ortho` / `zcsr_camera_3d_persp`）。按相机独立的生成源机制（`projection/*.proj.json` + `tools/gen_camera_projection.py` + 入树 `include/zcsr/generated/*`）见 `docs/PROJECTION_SOURCE_CONTRACT.md`。 |
| 旧 `.proj` 工程文件 | **范围外 / UNIMPLEMENTED** | 旧 `.proj` 受限语法工程不属于本契约范围；本文不声明任何旧 `.proj` 文件已存在或已实现。现行 `.proj.json` 生成源归属见 `docs/PROJECTION_SOURCE_CONTRACT.md`。 |

---

## 8. Cross-references

- `include/zcsr/signal.h` — `zcsr_slot_fn` fixed signature, `zcsr_conn` compile-time table, `ZCSR_DEFINE_ROUTER` X-macro forwarding; header states "No heap, no dynamic registry".
- `modules/signal/signal.c` — `zcsr_emit`; the module-header comment states no heap and no dynamic registry.
- `docs/ARCHITECTURE.md` — §"Repository boundaries", §"Zero-Heap Policy", §"Zero-Coupling Policy", and §"Third-Party Allocation Boundary"; the boundary is not expanded by file path or module name.
- `include/zcsr/version.h` — `ZCSR_VERSION_MAJOR`, `ZCSR_VERSION_MINOR`, `ZCSR_VERSION_PATCH`, `ZCSR_VERSION_STRING`.
- `CMakeLists.txt` — `zcsr_contracts` INTERFACE target and `zcsr_module()` static-target model.
- `include/zcsr/space.h` — bundle C shape (single declaration); `docs/SPACE_CONTRACT.md` — semantics; `invariant_set_id` is the test-side registry key, and shipping products do not link test code.
- `docs/RENDER2D_CONTRACT.md` §"0. Two render paths coexist" — status-label definitions.
- `docs/TESTING.md` §"Test inventory" — CTest 条目清单；本契约不写死条目数。
- 媒体像素容差：`docs/MEDIA_T0_SPEC.md` §"6. Fixture specification"（有损 ±8，属 media decode contract，不是 L3 闸门）。
- `zcsr_tools/README.md` scope/module list；`zcsr_tools/CMakeLists.txt` 通过 CMake target 消费引擎，不把引擎 `.c` 文件编译进工具可执行文件。
- L3 比较域与平台分层：`docs/DETERMINISM.md`（并行契约，本文引用不定义）；projection-space bundle：`docs/SPACE_CONTRACT.md`；默认 2.5D 渲染空间：`docs/RENDER2D_CONTRACT.md`。
