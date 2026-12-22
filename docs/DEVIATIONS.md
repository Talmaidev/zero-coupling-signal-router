# ZCSR syntax and ABI deviation record

本文记录明确不采纳或接受为已知偏差的条目：每条给出定义、约束、影响与所需接口变更方向。

## DEV-001 — `##__VA_ARGS__` zero-argument logging macro

- 位置：`include/zcsr/diagnostics.h`
- 状态：**不采纳“ISO C17 严格零实参变参宏”要求；接受 GNU/MSVC/Clang 扩展**
- 原因：ISO C17（以及 C11）没有 `__VA_OPT__`。同一宏既要支持 `ZCSR_LOG_INFO("tag", "message")`，又要支持 `ZCSR_LOG_INFO("tag", "%d", value)`，在标准 C17 内无法同时消除尾逗号。
- 约束：扩展只允许存在于 `diagnostics.h`；其它编译器在预处理阶段直接 `#error`，不静默退化。
- 编译器接受范围：GNU、MSVC、Clang 的预处理扩展；不在此范围的编译器按约束拒绝。
- 结论：不按 ISO C17 严格零实参口径；保留可编译、可诊断的扩展实现。

## DEV-002 — FFmpeg backend in-library allocations held through its public API

- 位置：`modules/music/music_ffmpeg.c`、`modules/video/video_ff.c`
- 状态：**第三方库内部边界**（按库名登记；不是 zcsr 自有堆）
- 库：FFmpeg 套件 —— `libavformat`、`libavcodec`、`libavutil`、`libswresample`、`libswscale`（LGPL shared prebuilt，见 `third_party/DEPENDENCIES.md`）
- 调用点：
  - 上下文 / 帧 / 包 / 重采样器 / 缩放器由库 API 创建并由库 API 释放：`avformat_alloc_context`、`avformat_open_input`、`avformat_find_stream_info`、`av_find_best_stream`、`avcodec_alloc_context3`、`avcodec_open2`、`av_packet_alloc`、`av_frame_alloc`、`swr_alloc_set_opts2`、`avio_alloc_context`、`sws_getContext`；释放侧 `av_packet_free`、`av_frame_free`、`swr_free`、`avcodec_free_context`、`avformat_close_input`、`avio_context_free`、`sws_freeContext`。
  - AVIO 自定义 I/O 缓冲：backend 经 `av_malloc(FF_AVIO_BUF_SIZE)` 分配缓冲，`avio_alloc_context` 失败回滚时经 `av_free(abuf)` 释放，关闭路径经 `av_free(b->avio->buffer)` 释放。该缓冲交 `avio_alloc_context` 持有，库可在内部替换；关闭路径经库接口释放。
- 边界：这些内存由 FFmpeg 在其 API 实现内部管理；zcsr 侧每帧输出写入调用方提供的缓冲区（music decode buffer、video 帧拷贝目标），不在 backend 句柄之外留存逐帧堆增长。
- **不属于第三方边界**：backend state struct `zcsr_ffmpeg_backend` 经 `av_mallocz` 分配、`av_free` 释放，只是借用了 FFmpeg 分配器。按 zero-heap policy（见 `docs/ARCHITECTURE.md` “Third-Party Allocation Boundary”），经第三方分配器不改变所有权，仍属自有责任，登记在下方“已知违约 · 所需 API 决策”。
- 约束：不允许在每帧输出路径新增 FFmpeg 分配；不允许把库上下文长期挂在帧对象上；backend handle 之外不得有随帧增长的留存堆。

## DEV-003 — default internal allocator of vendored single-file decoders

- 位置：`third_party/minimp3.h`、`third_party/stb_vorbis.c`、`modules/music/third_party/dr_flac.h`（vendored，禁止修改）
- 状态：**third-party decoder internal boundary**（vendored，禁止修改；不是 zcsr 自有堆）
- 说明：
  - **minimp3**：`mp3dec_t` state is embedded in the `zcsr_music` instance; it decodes PCM into the caller-provided/stack buffer；decoder implementation internals 使用其自带分配策略。
  - **stb_vorbis**：经 `stb_vorbis_alloc` 提供固定调用方 scratch（`MUSIC_VORBIS_ALLOC_BYTES = 256 KiB`）；实现内部的余量分配属第三方库行为。
  - **dr_flac**：经 `ma_allocation_callbacks` 挂接调用方 arena（`onMalloc = flac_arena_malloc`、`onFree = flac_arena_free`（no-op）、`onRealloc = NULL`）；arena 不足时由 dr_flac 默认分配器（`DR_FLAC_MALLOC/REALLOC/FREE`）兜底，the decoder releases it on close。
- 约束：zcsr 侧不得直接调用 these decoders 的默认 `malloc`/`free`；vendored 头文件不修改；调用方提供的 arena/scratch 容量不足时应报错，而不是退回默认分配器扩容。

## DEV-004 — single renderer / single GL context / single thread

- 位置：`modules/glrender/glrender_instanced.c`（四个 GL dispatch 指针、`pos_stage`）、`include/zcsr/gl_render.h`（renderer 契约）、`third_party/glad/`（全局加载表）
- 状态：**接受为当前架构限制；不承诺多 renderer / 多 context**
- 事实：`z_persist_map_range`、`z_persist_buffer_storage`、`z_persist_unmap`、`z_attrib_i_pointer` 是文件级 `static`；`pos_stage[ZCSR_GL_MAX_INSTANCES]` 是函数内 `static`，约 2 MB BSS；glad 的函数表也是进程级。第二个 renderer 初始化会覆盖这些全局状态，并行线程也没有同步。
- 约束：一个进程只允许一个 `zcsr_gl_renderer`、一个当前 GL context、一个渲染线程；host 不得创建第二个 renderer、离屏第二 context 或并行渲染测试。`zcsr_gl_renderer` 的 caller buffer 归调用方，但上面列出的文件级状态不属于实例。
- 所需多 context 方向（当前架构未支持）：glad 表按 renderer 实例化；四个 dispatch 指针与 `pos_stage` 搬入 `struct zcsr_gl_renderer`；`ZCSR_GL_RENDERER_BYTES` 按新 `sizeof` 上调；create/destroy 与线程边界按实例重做。

## Known violations · Required API decisions (not accepted as exceptions)

下列调用点是 zcsr 自有代码经 libc 或第三方分配器分配/释放自有状态，**不属于** DEV-001/002/003 任一例外，按违约登记。逐条归属、原因与所需 API 决策见下表；可重复清单由 `tools/heap_audit.sh` / `tools/heap_audit.ps1` 生成（`--strict` 模式在存在自有堆调用时退出 1）。

| 位置 | 调用 | 归属 | 处置与所需 API 决策 |
| --- | --- | --- | --- |
| `modules/scene_io/scene_io.c`（`zcsr_scene_io_serialize` 文本增长缓冲） | `realloc` | 自有 | 所需 API 决策：公共 `zcsr_scene_io_serialize` 出参为 `char**`，调用方经 `zcsr_scene_io_free_text()` 显式释放（同一 CRT/分配器边界）。去堆仍需 caller-buffer 签名或模块级固定 arena + 所有权翻转，二者都要动公共头语义。 |
| `modules/scene_io/scene_io.c`（serialize 失败回滚路径） | `free(b.data)` | 自有 | 与上一行 `realloc` 配对，随 serialize 方案一并处置。 |
| `modules/scene_io/scene_io.c`（`zcsr_scene_io_save` 释放 serialize 结果） | `zcsr_scene_io_free_text(text)`（库内 `free`） | 自有 | 与 serialize 分配配对；`save` 是公共便利接口，签名无 caller 缓冲参数。 |
| `modules/scene_io/scene_io.c`（deserialize 临时场景） | `malloc`（`sizeof(zcsr_scene)`） | 自有 | 所需 API 决策：临时场景约 622,656 B；栈上局部变量在默认 1 MiB 栈、调用方嵌套时存在溢出风险，需 caller scratch 或模块级固定 arena。 |
| `modules/scene_io/scene_io.c`（deserialize 临时场景释放） | `free(tmp)` | 自有 | 与上一行 `malloc` 配对。 |
| `modules/scene_io/scene_io.c`（`zcsr_scene_io_load` 整文件增长缓冲，上限 `ZCSR_SCENE_IO_TEXT_LIMIT`） | `realloc` | 自有 | 所需 API 决策：`zcsr_scene_io_load` 签名缺调用方文本 scratch；需 caller-buffer 接口或内部流式解析重构。 |
| `modules/scene_io/scene_io.c`（`load` 失败回滚与收尾） | `free(data)` / `free(text)` | 自有 | 与上一行 `realloc` 配对，随 load 方案一并处置。 |
| `modules/video/video.c`（facade `struct zcsr_video`） | `calloc` / `free` | 自有 | 所需 API 决策：`zcsr_video_open` 返回不透明句柄；去堆需 caller-provided 句柄缓冲（类比 `zcsr_music_load` 的 caller-buffer 模型）或固定句柄池，属公共 API 变更。 |
| `modules/video/video_ff.c` (`ff_state` backend state) | `calloc` / `free` | 自有 | 随 video 句柄方案嵌入 caller 缓冲或固定池；库内上下文分配见 DEV-002。 |
| `modules/video/video_mf.c` (`mf_state` backend state) | `calloc` / `free` | 自有 | 同上；MF COM 对象经库 API 创建/释放，不计入本违约。 |
| `modules/music/music_ffmpeg.c`（`struct zcsr_ffmpeg_backend`） | `av_mallocz` (backend state) + `av_malloc`（FF_AVIO_BUF_SIZE AVIO scratch 缓冲）/ `av_free` | 自有状态经第三方分配器 | 所需 API 决策：可将 backend 结构与 AVIO 缓冲嵌入 `zcsr_music` 实例调用方缓冲的 slack，去掉该分配器配对；不属 DEV-002 库内部内存。 |
