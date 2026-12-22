# ZCSR media T0 contract

Status: **frozen**. 本文规定 T0 支持层级、格式接口语义、枚举冻结值与断言判据；模块头、模块实现、公共 CMake 与测试的责任边界见 §8。

## 1. T0 criteria

- **T0 = 真支持**。判定三件套缺一不可：真实 fixture + 注册进 CTest 的正向测试 + 像素/帧/PCM 断言。
- **`caps=false` 即失败**。T0 格式在所有 supported host 上必须是 `caps=true` 且对应断言通过。
- 不接受 `caps-only`、`not tested`、`stub`、`扩展名驱动`。没有 decode pipeline 的格式不出现在 public enum 里。
- 不做自研 codec。codec 交给 FFmpeg / 平台 codec / 已有 vendored decoder；只有简单容器、PCM、胶水层手写。

## 2. T0 matrix (single authority)

| Domain | T0 format | Decode backend | Fixture | Registered test target | Assertion notes |
|---|---|---|---|---|---|
| image | PNG | stb_image | `tests/data/t0.png` | `image_png` | 尺寸 + RGBA 像素（已知色块） |
| image | JPEG | stb_image | `tests/data/t0.jpg` | `image_jpeg` | 尺寸 + 像素容差（有损，±8） |
| image | GIF static | stb_image | `tests/data/t0.gif` | `image_gif` | 首帧尺寸 + 像素 |
| image | GIF animated | stb_image GIF frame loader | `tests/data/t0_anim.gif` | `image_gif_anim` | 帧数 ≥2、每帧 delay、canvas compositing、loop |
| image | WebP static | libwebp `WebPDecodeRGBAInto` | `tests/data/t0.webp` | `image_webp` | 尺寸 + 像素（T0 fixture 为 lossless 100% 质量；±8 为保守容差，decoder 同时接受 lossy WebP） |
| image | WebP animated | libwebp `WebPAnimDecoder` (webpdemux) | `tests/data/t0_anim.webp` | `image_webp_anim` | frame count, delay, compositing |
| image | BMP | stb_image | `tests/data/t0.bmp` | `image_bmp` | 尺寸 + 精确像素 |
| music | MP3 | minimp3（既有） | `tests/data/t0.mp3` | `music_mp3` | 帧数/采样数 > 0、PCM 非全零 |
| music | AAC (ADTS) | FFmpeg | `tests/data/t0.aac` | `music_aac` | 采样率/声道/时长、PCM 非全零 |
| music | M4A (AAC in MP4) | FFmpeg | `tests/data/t0.m4a` | `music_m4a` | 容器识别 + decoded PCM is nonzero |
| music | WAV PCM | 手写 RIFF（既有） | `tests/data/t0.wav` | `music_wav` | 精确 PCM 值比对 |
| music | FLAC | dr_flac（既有） | `tests/data/t0.flac` | `music_flac` | 帧数/采样、非全零、metadata |
| music | OGG Vorbis | stb_vorbis（既有） | `tests/data/t0.ogg` | `music_ogg` | 帧数、非全零 |
| music | Opus (Ogg) | FFmpeg | `tests/data/t0.opus` | `music_opus` | 采样率 48k、非全零 |
| video | MP4 / H.264 | Win: MF；Linux/macOS/Android: FFmpeg | `tests/video_data/t0_h264.mp4` | `video_mp4_h264` | 宽高、≥3 帧、像素色块、seek |
| video | WebM / VP9 | Win/Linux/macOS/Android: FFmpeg | `tests/video_data/t0_vp9.webm` | `video_webm_vp9` | 宽高、≥3 帧、像素色块、seek |
| font | TTF | stb_truetype | `tests/data/t0.ttf` | `font_ttf` | load/metrics/rasterize 非空、advance 合理 |
| font | OTF (CFF) | stb_truetype | `tests/data/t0.otf` | `font_otf` | load/metrics/rasterize 非空 |

`tests/data/test_ttf.h` 现有内嵌 TTF 可继续用于旧测试；T0 必须用**文件 fixture**，不用 header 内嵌字节。

Android 13+ / API 33+ 共享上表 T0 格式清单。可移植的 stb_image、minimp3、dr_flac、stb_vorbis、手写 WAV 与字体路径随 Android 壳编译；FFmpeg-backed AAC/M4A/Opus、WebP 与 FFmpeg 视频路径遵循同一 required-backend 探测、fail-closed 与显式 skip 边界。当前 Android CI 壳不链接可选媒体依赖，真机媒体验收尚未记录为已验证。

## 3. public API surface freeze (enums and API)

所有 `include/zcsr/*.h` 的 enum 注释写着 ABI。未外发版本：**直接删值并保持编号连续**；已外发（tag/发布产物）的编号不得删除，枚举划分只能随 major 版本升级调整。

### 3.1 `include/zcsr/image.h`

未列入 public enum：`TGA`、`PSD`、`PIC`、`PNM`、`TIFF`、`HEIF`、`AVIF`、`JPEGXL`、`EXR`。
保留（legacy extension，非 T0，已有测试，不再扩展）：`HDR`、`ICO`、`CUR`。这些路径只由既有回归测试覆盖，不新增 fixture、断言或公开表面；`CUR` 只在枚举中保留，无专用测试或专用表面。
T0：`WEBP`。

冻结顺序（`ZCSR_IMAGE_FMT_UNKNOWN = 0`）：

```
UNKNOWN=0, PNG=1, JPEG=2, BMP=3, GIF=4, WEBP=5, HDR=6, ICO=7, CUR=8, COUNT=9
```

`zcsr_image_caps_info` 保持 `bool decode[ZCSR_IMAGE_FMT_COUNT]`，T0 五项（`PNG`、`JPEG`、`BMP`、`GIF`、`WEBP`）在 supported host 上必须为 true（`WEBP` 依赖 libwebp，缺失时按依赖探测规则为 false），`animated` 必须 true（GIF/WebP 动画）。`HDR`、`ICO`、`CUR` 的 `decode` 位只表示该构建保留了 legacy decode pipeline（由对应 legacy 回归测试覆盖），不构成 T0 承诺；`animated` is derived by the compiled multi-frame backend, not unconditionally hard-coded.

### 3.2 `include/zcsr/image_animation.h` (new, independent contract)

不改 `zcsr_image_decode` 的返回类型；单帧契约原样保留。新增 opaque handle + frame sequence：

```c
typedef struct zcsr_image_anim zcsr_image_anim;

typedef struct {
    int w, h;            /* canvas size (logical screen) */
    int frame_count;     /* >= 1 */
    int loop_count;      /* 0 = infinite, 1 = play once, n = repeat n times */
} zcsr_image_anim_info;

bool   zcsr_image_anim_info_of(const void* encoded, size_t len, zcsr_image_anim_info* out);
size_t zcsr_image_anim_buffer_bytes(const void* encoded, size_t len);
zcsr_image_anim* zcsr_image_anim_open(const void* encoded, size_t len, void* buffer, size_t bytes);
bool   zcsr_image_anim_frame(zcsr_image_anim* anim, int index, zcsr_image* out);
int    zcsr_image_anim_delay_ms(const zcsr_image_anim* anim, int index);
void   zcsr_image_anim_close(zcsr_image_anim* anim);
```

- 支持 GIF89a 动画与 animated WebP（T0）；static PNG/JPEG/BMP/WebP/GIF 也能 open（frame_count=1），便于调用方统一走一条路径。
- `frame(index)`：从第 0 帧重放到 index 再输出，**must perform canvas compositing**（GIF disposal method 0/1/2、透明索引；WebP 由 libwebp 负责）。输出写入 caller 的 `zcsr_image.rgba`，不返回内部分配的像素。
- 帧索引越界 → false；未支持容器 → false（`zcsr_image_anim_info_of` 返回 false）。

### 3.3 `include/zcsr/music.h`

未列入 public enum：`AIFF`、`ALAC`、`WMA`、`AC3`、`DTS`、`AU`。
压缩 WAV（ADPCM/A-law/μ-law）：解析器直接返回 `UNSUPPORTED`，不计入 enum。

冻结顺序（旧值 0/1/2/3 不动）：

```
OGG=0, MP3=1, WAV=2, FLAC=3, AAC=4, M4A=5, OPUS=6
```

`zcsr_music_format_supported()` 对上表列出的音乐格式必须 true，前提是 the host provides the corresponding real decode backend. FFmpeg-backed AAC/M4A/Opus, WebP, and the video FFmpeg backend follow the same dependency boundary: when headers or libraries are missing, the backend fails closed and decode returns `UNSUPPORTED`，对应 CTest 条目注册为显式 skip；这不是 `caps=true`。`detect_format()` 不得再返回"识别成功但 load=NULL"的值——枚举里已不存在这类值。

### 3.4 `include/zcsr/video.h`

容器未列入 public enum：`MKV`、`AVI`、`MPEGTS`、`MPEG`。Codec entries are not listed: `H265`、`AV1`、`VP8`、`PRORES`、`MPEG1`、`MPEG2`、`MJPEG`。

```
container: UNKNOWN=0, MP4=1, WEBM=2
codec:     UNKNOWN=0, H264=1, VP9=2
```

- fixture 由 ffmpeg 生成 MP4/H.264 与 WebM/VP9；public API surface 中不存在 AVI/MJPEG。
- `zcsr_video_platform_caps()` on a supported host where the required real backend exists: MP4/WebM and H264/VP9 must all be true; any false value fails T0. When the required backend is absent, configure disables the corresponding backend and registers the corresponding CTest entry as an explicit skip; skip is not T0 acceptance, and no test is built against a missing backend.
- Backend: Windows prefers Media Foundation; FFmpeg is the fallback. Linux, macOS, and Android use only FFmpeg. `#if` selects only the backend and must not replace the decode implementation.

### 3.5 `include/zcsr/font.h`

只留 TTF/OTF。WOFF/WOFF2 不进 native T0：不新增 enum、不加 decoder。

## 4. memory contract (shared definition)

统一表述为：

> Output pixels/PCM are caller-owned. Backends may hold scratch memory behind the opaque handle; no retained per-frame heap grows with frame count, and no allocation happens per frame on the output path.

- `zcsr_image_decode` / `zcsr_image_anim_frame`：像素写入 caller buffer。
- `zcsr_music` 的 AAC/M4A/Opus FFmpeg backend：decoder context （AVCodecContext/AVFrame）在 opaque handle 后持有；每帧不再 malloc。
- `zcsr_video` 同理。

## 5. Third-party dependency roots and CMake variables

```
third_party/prebuilt/win64/ffmpeg/{bin,lib,include}   # BtbN n8.1 win64 LGPL shared（DLL + .lib + 头）
third_party/prebuilt/win64/libwebp/{include,lib}      # libwebp 1.4.0，CMake 构建，静态
third_party/prebuilt/linux64/ffmpeg/{lib,include}     # BtbN n8.1 linux64 LGPL shared
third_party/prebuilt/linux64/libwebp/                 # 同上，静态
third_party/prebuilt/macos/ffmpeg/{lib,include}      # optional macOS LGPL shared FFmpeg root
third_party/prebuilt/macos/libwebp/{include,lib}     # optional macOS libwebp root
third_party/prebuilt/android-<abi>/ffmpeg/{lib,include} # optional Android NDK-compatible FFmpeg root
third_party/prebuilt/android-<abi>/libwebp/{include,lib} # optional Android libwebp root
```

- Each host first uses its optional prebuilt root; `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 可显式覆盖全部探测路径。When Apple has no prebuilt root, CMake 依次探测 Homebrew 前缀（`/opt/homebrew`、`/usr/local`）、pkg-config 提供的 include/library 目录和系统搜索路径；Linux 走发行版/sysroot 探测；Android uses the ABI-specific prebuilt root, NDK sysroot 与显式 root override。FFmpeg 仍必须通过 LGPL/GPL/non-free 许可证探测；a non-LGPL variant, even if detected, will not enable the backend.
- 强制 LGPL shared（无 `--enable-gpl`、无 `--enable-nonfree`）：BtbN 的 `*-lgpl-shared` 产物即 LGPL 变体；`third_party/DEPENDENCIES.md` 记录版本、来源 URL、许可证、校验和。
- CMake 变量：`ZCSR_DEPS_ROOT`（未显式指定时的共同根）、`ZCSR_FFMPEG_ROOT`、`ZCSR_LIBWEBP_ROOT`，默认指向上面路径。
- 探测规则：The backend is enabled only when **both headers and all required libraries match**——FFmpeg 需要 `libavcodec libavformat libavutil libswscale libswresample`，libwebp 需要 `libwebp libwebpdemux libsharpyuv`；只命中头文件不构成支持，缺项在 configure 输出中逐项列出，失败不会延后为链接期未定义符号。缺失预构建时构建**不失败**，the corresponding backend fails closed: `supported` / `caps` 为 false，decode returns `UNSUPPORTED`。
- 条件注册：When the backend is absent, the corresponding test target 在 CTest 中作为显式 Skipped entry（label `skip`，输出标明缺失依赖）出现，does not build against a missing backend, and does not run to failure。Macros gating the real backend: music FFmpeg 路由 `ZCSR_HAVE_FFMPEG`，视频 FFmpeg 回退另由 `ZCSR_VIDEO_HAVE_FFMPEG` 门控，WebP 为 `ZCSR_HAVE_LIBWEBP`。
- 许可证门：检出的 `ffmpeg -buildconf` / `-version` 报告 `--enable-gpl` 或 `--enable-nonfree` 时，configure 期禁用 FFmpeg backend and emits a noncompliance warning；只读探测器为 `tools/check_media_deps.ps1` / `tools/check_media_deps.sh`（不安装、不改状态）。
- Per-host verification status: see `docs/PLATFORM_VERIFICATION.md`. A build missing FFmpeg/libwebp leaves the corresponding backend closed and registers skip; skip does not mean the format has already been verified on that host.
- 第三方头用 `#pragma warning(push/disable:...)` + `#include` + `pop` 局部抑制；不得全局 `-wd`。FFmpeg 头要求 `#define __STDC_CONSTANT_MACROS` 之外的 C 兼容处理按实际编译需要来。

## 5.1 Decoder and seek boundaries (intentional T0 boundaries, not bugs or TODOs)

- MP3 seek：minimp3 无 seek 索引，seek decodes from the first frame to the target frame; the cost is O(n) decode work, not a seek error; OGG uses the stb_vorbis sample index, and the FFmpeg backend calls `av_seek_frame`.
- 帧计数：music/mixer 的已消费帧计数为 64-bit、单调、在现实会话长度内不回绕；when the backend does not report a frame count, it is treated as 0（minimp3 即如此），不用 -1。
- Audio tracks: T0 decodes only the selected video stream; embedded MP4/WebM audio tracks are not demuxed or replayed; audio replay is future scope.
- 视频 seek：`zcsr_video_seek_frame` 重置到起点后按 O(n) 走到目标帧；`zcsr_video_seek_ms` 按最近关键帧向后定位，不是逐帧/逐采样精确；超出时长钳制，越界拒绝。
- Known decode deviation (part of the assertion contract): AAC encoder priming makes the duration slightly longer than the sample duration; Opus pre-skip 使开头保留跳过样本；WebM 容器不声明 `nb_frames`；H.264 YUV→RGB 存在通道偏差，断言余量大于该偏差；动画 WebP 的 disposal/blend 由 libwebp 处理；压缩 WAV（ADPCM / A-law / μ-law）被解析器拒绝；CFF2 可变字体不受支持。各 fixture 的精确数值以测试断言为准。

## 6. Fixture specification

- 位置：音频/图像/字体 `tests/data/`，视频 `tests/video_data/`。
- 生成：一律用 `ffmpeg` 可执行（`-c:v libx264 -pix_fmt yuv420p`、`-c:v libvpx-vp9`、`-c:a aac`、`-c:a libopus`）或 libwebp 的 `cwebp/img2webp`；**生成命令登记在 `tests/data/FIXTURES.md`**，可复现。
- 体积：单文件 <64 KB；画面用纯色块/棋盘，便于像素断言（例如左上 16×16 红、右上绿、下方蓝）。
- 有损格式（JPEG/WebP/VP9/H.264/AAC/Opus）断言容差：像素 ±8；音频只用"非全零 + 帧数/采样率/声道"级别断言，不做逐样本精确比对。

## 7. Tests and target naming

- 图像/音频/字体用 `zcsr_add_engine_test(<name> <source.c>)`；视频同样走该宏（它已预链接 MF 库）。
- 需要 argv 的（fixture 目录）显式 `add_executable` + `add_test(... "<data_dir>")`，或统一约定设备用环境变量 `ZCSR_TEST_DATA_DIR`。
- 名称严格按第 2 节表格：`image_png`、`image_jpeg`、`image_gif`、`image_gif_anim`、`image_webp`、`image_webp_anim`、`image_bmp`、`music_mp3`、`music_aac`、`music_m4a`、`music_wav`、`music_flac`、`music_ogg`、`music_opus`、`video_mp4_h264`、`video_webm_vp9`、`font_ttf`、`font_otf`。
- 测试目标名不得与第 2 节新目标重名；不得引用未列入 enum 的格式。
- 每个域至少一个负向用例：损坏文件、截断、伪装扩展名 → 返回失败码，不崩溃。

## 8. Responsibility boundaries

| Owner | Scope |
|---|---|
| font 模块 | `include/zcsr/font.h`、`modules/font/**`、`tests/test_font*.c`、`tests/data/t0.ttf`、`tests/data/t0.otf` |
| music 模块 | `include/zcsr/music.h`、`modules/music/**`、`tests/test_music*.c`、`tests/data/t0.*` 音频 |
| image 模块 | `include/zcsr/image.h`、`include/zcsr/image_animation.h`（新建）、`modules/image/**`、`tests/test_image*.c`、`tests/data/t0.*` 图像、图像专用 `third_party/*`（`third_party/stb_image.h` 的 `STBI_NO_*` 开关） |
| video 模块 | `include/zcsr/video.h`、`modules/video/**`、`tests/test_video*.c`、`tests/video_data/**` |
| 公共构建层 | 根 `CMakeLists.txt`、`tests/CMakeLists.txt`、`tests/engine/CMakeLists.txt`、`docs/**`、`CHANGES.txt`、`third_party/prebuilt/**`、`third_party/DEPENDENCIES.md`、`.gitignore` |

模块层不修改公共 CMake 与 docs；新增构建目标由公共构建层统一接入。

## 9. Freeze criteria

1. For each T0 format on a supported host, `caps`/`supported` is true.
2. 未列入 public enum 的格式在 enum 中不存在，模块内部路径也关闭（image 用 `STBI_NO_TGA/PSD/PIC/PNM`；music/video 内部路径不可被调用）。
3. 无 `caps-only`、无"识别但不支持"、无 stub 返回成功。
4. `/W4 /WX /utf-8`（Windows）与 `-Wall -Wextra -Wpedantic`（Linux）零警告；ASan 无泄漏/越界。
5. fixture 与生成命令可复现，登记在 `tests/data/FIXTURES.md` 与 `tests/video_data/FIXTURES.md`。
