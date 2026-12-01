# 日志子系统验证记录（版本待定 / revision 1）

本文件只记录实际跑过的结果；没有跑过的项单独标为未跑。

## Windows（本机，MSVC 19.52）

构建树与档位：

| 树 | 配置 | CTest |
|---|---|---|
| `log-v2` | `ZCSR_LOG_MODE=3` | 78 注册，77 通过，0 失败；`audio_switch` 跳过 |
| `log-v2-mutex` | `ZCSR_LOG_MODE=2` | 78 注册，77 通过，0 失败；`audio_switch` 跳过 |
| `log-v2-sync` | `ZCSR_LOG_MODE=1`、`ZCSR_HAS_THREADS=0` | 78 注册，77 通过，0 失败；`audio_switch` 跳过 |
| `log-v2-auto` | `ZCSR_LOG_MODE=auto`（解析为 1） | 78 注册，77 通过，0 失败；`audio_switch` 跳过 |
| `log-v2-tier0` | `ZCSR_LOG_FORCE_MINIMAL=ON` | 79 注册，78 通过，0 失败；`audio_switch` 跳过 |

新增守卫：

- `log_source_manifest`：`modules/core/log` 目录中的 10 个 `.c` 与显式清单逐名一致。
- `log_tier0_symbols`：dumpbin 证明 tier0 的 `zcsr_log_write` 存在，`zcsr_log_backend_start` 不存在。
- `log_platform_isolation`：除 `log_platform.c` 外没有 OS 头。

## Kali Linux（TSan，2026-12-01）

环境：Kali GNU/Linux，kernel `7.2.15+kali-amd64`，clang 21.1.8，CMake 4.3.4，GCC 16.2.0。
源码来自当前提交的 `git archive`，构建树在源码外。

- tier3：`~/zcsr_tsan_3055231`，`ZCSR_LOG_MODE=3`、`ZCSR_ENABLE_TSAN=ON`，clang 构建成功。
- tier2：同一源码，`ZCSR_LOG_MODE=2`、`ZCSR_ENABLE_TSAN=ON`，clang 构建成功。

### 测试结果

`log_async` 测试在 POSIX 上使用 `pthread` 包装（Windows 保持 C11 `threads.h`）。原因是
TSan 与 glibc 的 C11 `thrd_create` 直接组合会在 `__tsan_func_entry` 读取空 TLS
（`thr=0x0`），尚未进入日志代码；换成 `pthread_create` 后同一测试可以通过，日志实现
没有改动。

- tier3：`ctest -j2` **76/76 通过，0 失败**（7 个硬件/环境用例跳过，其中 `audio_switch` 为硬件跳过）。
- tier2：`ctest -j2` **76/76 通过，0 失败**（同上）。
- 额外 raw `pthread` 压力测试（8 线程 × 5000 条、queue 64、sink 计数、顺序检查）：

```
tier3: accepted=6286 written=6286 dropped=33714 sink=6286 errors=0
tier2: accepted=5991 written=5991 dropped=34009 sink=5991 errors=0
```

两次压力运行都没有 TSan race 报告。

### 仍然未跑/不能写成通过

- `format_gate` 在 MSVC 构建里因没有 clang-cl 跳过。
- libFuzzer target 未用 clang/libFuzzer 实际构建，只做了 `fuzz_log.c` 的编译检查。
- TSan 的 7 个跳过用例是环境/硬件原因，不是日志测试。

