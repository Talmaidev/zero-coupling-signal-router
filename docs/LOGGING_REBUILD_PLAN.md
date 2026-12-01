# 日志契约重建计划（研发期，版本待定）

状态：代码、构建、契约和两个提交已完成；TSan 已在 Kali 上对 tier2/tier3 全量跑通（各 76/76，0 race），原生 POSIX 测试线程已改为 pthread 包装以绕开 TSan 与 glibc C11 threads 的 TLS 崩溃。
产品版本：**待你批准**（2.0.0 只是候选，不是已批准事实）；当前 `CMakeLists.txt` 仍为 1.0.0，不创建新 tag。日志契约修订号：**revision 1**。

## 1. 哪里出了问题

按权重排序，问题的根因不是某一条技术细节，而是目标定义。

1. **主因：把“不可信的 API”当成了不可动的契约。**
   v2 计划把“18 个公共符号一个不少”写成 DoD 第一条。如果 `log.h` 本身是低认知时期的产物，这条 DoD 就会把缺陷原样保住。正确的 DoD 应该是：零跨模块耦合、单一公共头、四档真实可构建、旧错误命名不复活、行为有测试证明；符号数量只能是结果，不能是目标。
2. **次因：把 joyengine 的成熟契约直觉搬到了重建期。**
   “37 行接口不要动”适用于已经稳定的产品契约；zcsr 的日志契约还在重建。把前者套到后者，就会得到“守住 API”这个反向结论。由此产生的 `_Atomic` 挡 C++、`-D` 定义宏、L0 删符号、`OutputDebugStringA` 无 NUL 四个事实错误，都是没读源码的模式匹配，不是运气问题。
3. **执行侧也错在“不可信 = 可以静默删除”。**
   不可信意味着可以重新设计，不意味着可以不做版本边界。仓库已有 `v1.0.0` 标签和 `zcsr-release` 的 SHA 清单。删除 7 个公共符号必须配版本跃迁；2.0.0 是候选，但我没有擅自把它定成事实。版本边界由你拍，未批准前树保持 1.0.0 且不发布。

## 2. 结构

目标不是“所有文件互不调用”，而是**对外零耦合，对内按功能连续实现**。

- 公共面只有 `include/zcsr/log.h`。调用方只看到 level/status/record/config/sink/field 和函数。
- 实现面在 `modules/core/log/`：api、sink、format、file、crash、platform、三个 backend、inert。它们通过 `log_internal.h` 连续调用是正常的；core 内部完成一个功能本来就需要连续调用，不需要为了“看起来解耦”再拆一层。
- 唯一允许 OS 头的 TU 是 `log_platform.c`，它是 core 的叶子；不把线程检测头放进 `modules/platform`，避免 core 反向依赖 platform。
- 档位源显式选择，目录在 `modules/core/` 的非递归 GLOB 之外，旧 `log.c` 不会被误编。
- tier0 只剥离 `ZCSR_LOG_*` 宏，不删除公共符号；直接 `zcsr_log_write` 仍是一次 inert 外部调用，不是零成本。这条已经写进契约和头文件。
- 不再保留旧命名：`set_handler/set_file/clear_file/set_crash_file/clear_crash_file/now_ms` 全部删除，不做 alias。
- 默认档位：`auto` 在 C17 atomics 可用时解析为 1（sync），否则为 0（inert）；tier2/3 必须显式 opt-in。默认不悄悄改变顺序、丢弃和阻塞语义。

## 3. 本次收尾的五个动作

1. **保命备份（已完成）**：`C:\Users\chen\Documents\build\zcsr\_evidence\backup.patch`，未跟踪文件复制到同目录 `untracked/`。
2. **拆提交（已完成）**：两个提交，工作区干净。
   - commit A：`include/zcsr/scene.h`、`modules/glrender/glrender_core.c`、`modules/glrender/glrender_internal.h`、`modules/scene_render/scene_render.c`。这是原有的 scene/glrender 改动加两个 tier0 `(void)`；`glrender_instanced.c` 的三处枚举改名属于日志契约，放 commit B。
   - commit B：日志重构、契约、文档、测试、版本跃迁。
3. **版本决策（未完成，待你拍板）**：2.0.0 只是候选；当前树恢复为 1.0.0，未创建 tag。`zcsr-release` 的 1.0.0 清单没有改写。这个本地提交在版本定下前不具备发布条件。
4. **验证空洞（部分完成）**：TSan 在 Kali 上用 clang 21.1.8 跑通 tier2/tier3 全量：76 个注册用例 0 失败（7 个环境/硬件用例跳过），另有 8×5000 的 pthread 压测 0 race。POSIX 测试线程改用 `pthread` 包装，绕开 TSan 与 glibc C11 `thrd_create` 的 TLS 崩溃（崩溃发生在测试入口，不是日志实现）。`format_gate` 在 MSVC 跳过、libFuzzer 未构建，仍不写成通过。
5. **结构守卫（已完成）**：
   - `log_source_manifest`：目录 `*.c` 与显式清单逐名比对，新增/删除文件立即失败。
   - `log_tier0_symbols`：dumpbin 断言 tier0 中 `zcsr_log_write` 存在、`zcsr_log_backend_start` 不存在。
   - `log_platform_isolation`：除 `log_platform.c` 外禁止 OS 头。
   - `c17_contract`、`header_cxx_smoke` 继续保留。

## 4. 验收口径

- `auto`、tier3、tier2、tier1（threads=0）、tier0（FORCE_MINIMAL）全量 Release 构建。
- 每个档位全量 CTest 0 失败；`audio_switch` 硬件跳过单独记录。
- 日志/契约测试覆盖：过滤、截断、NULL、非法 level、文件轮转、崩溃环、事件 JSON 截断、sink 重入、shutdown 竞争、`written/dropped` 计数、tier0 inert、符号边界、目录清单。
- tier2/3 的 8 线程压测和 shutdown 竞争重复 20 次，0 失败。
- 旧 API 名全仓搜索为空（归档和变更记录除外）。

实测结果：auto/tier3/tier2/tier1 各 78 注册、77 通过、0 失败；tier0 79 注册、78 通过、0 失败；各档 `audio_switch` 硬件跳过。Kali TSan tier2/tier3 各 76 个注册用例、0 失败（7 个环境/硬件跳过），并有 8×5000 pthread 压测 0 race。详见 `docs/LOGGING_VERIFICATION.md`。
