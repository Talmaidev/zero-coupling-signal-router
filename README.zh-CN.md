# ZCSR

[English](README.md)

ZCSR 是跨平台的 C17 渲染与场景内核，以静态库和公共契约头交付，不创建窗口。
引擎只接收调用方传入的 record 数组与 count，不读取游戏对象结构，也不推断 batch
size；window surface（`zcsr_surface`）、输入泵与主循环属于 runtime host。游戏逻辑、可见性策略、批
分组不在内核内。

## Features and non-goals

- 提供：2D orthographic, 2.5D height-shear, 3D orthographic, perspective: four strongly typed cameras' projection math；2D/2.5D
  有已接通的 GPU pipeline；另有一条独立 GL/GLES Tier 0 depth-correct 3D linear pipeline。
- 系统能力边界、契约外范围与组件关系见 `docs/ARCHITECTURE.md`；projection-space classification、bundle
  字段与 fail-closed 规则以 `docs/SPACE_CONTRACT.md` 为准，函数入口与接口约定见
  `docs/API_REFERENCE.md`。

## Quick Start

包含 `zcsr/gl_render.h`，链接 `zcsr_glrender`；`zcsr_surface` 由 runtime host 提供，
renderer state 位于调用方 buffer。

```c
#include <zcsr/gl_render.h>

static unsigned char arena[ZCSR_GL_RENDERER_BYTES];

zcsr_gl_renderer* r = zcsr_gl_create(surface, arena, sizeof arena);
if (!r) return 1;

zcsr_gl_texture tex = zcsr_gl_texture_create(r, rgba, w, h);
zcsr_gl_texture_filter(r, tex, false); /* nearest */

zcsr_gl_clear(r, 0.02f, 0.025f, 0.035f, 1.0f);
zcsr_gl_draw_instances_plain(r, tex, records, count);
zcsr_gl_present(r);

zcsr_gl_texture_destroy(r, tex);
zcsr_gl_destroy(r);
```

- Renderer buffer 的实际需求由 `zcsr_gl_renderer_bytes_required()` 返回；
  `ZCSR_GL_RENDERER_BYTES`（16 MiB）是静态/arena 预留上限，不是最小预留，也不是
  必须盲传的值。buffer 对齐与内存归属见 `docs/GL_BACKEND_CONTRACT.md` 与
  `docs/MEMORY_OWNERSHIP.md`。
- 帧流程：构造 record array；多 texture 场景先按 texture 分区，需要 painter order 时
  先排序；每个 texture run 调用一次对应 draw entry；`linear` tier 在 present 完成
  唯一一次 encode。draw entry 的返回惯例、拒绝条件与诊断符号在 `zcsr/gl_render.h`
  注释与 `docs/API_REFERENCE.md` 索引中。

## Platforms

维护基线只对未来主流系统负责维护：**Windows 10+、macOS 15+、Android 13+
（API 33+）、Linux 2026 / SteamOS 当前 PC 基线**。旧版本可能偶然运行，但不承诺兼容
垫片，也不为卡低版本添加人为版本门。真实 ABI / 上下文需求保留：GL 3.3 Core /
GLES 3.x 上下文校验、Android `minSdkVersion=33`、macOS deployment target 15.0；
口径见 `docs/GL_BACKEND_CONTRACT.md` §10.1。

- 平台验证状态（Windows、Linux、macOS、Android 的构建/CI 覆盖、媒体依赖边界与未验收项）
  见 `docs/PLATFORM_VERIFICATION.md`；macOS 真实 GUI 验收以 `tools/verify_macos_linear.sh` 为准。

- 内部版本：1.0.0（`zcsr/version.h` 的 `ZCSR_VERSION_STRING`）；测试树版本 pin 契约
  见 `docs/RELEASE_POLICY.md`。
- Render backend: GL 3.3 Core / GLES 3.x 是唯一已实现基线；D3D12 / Vulkan / Metal 是 contract
  slots; no adapter code. The CPU backend is reserved and unavailable。GPU 不可用时 create 失败，
  不退回 software。

## Layering model

- Engine 只接收 record array 与 count；runtime host 拥有单一 OS window、native window
  surface（`zcsr_surface`）、input pump 与 main loop；editor workspace 由 host 承载，不打开第二个 window。
- 归属与链接图、thread model、backend matrix 见 `docs/ARCHITECTURE.md`。`modules/` 下
  target 独立编译，module 之间不 include 对方 source；module 集合以顶层
  `CMakeLists.txt` 的 `zcsr_module()` 为准，组合发生在 product 层。

## Compile-time axes

四个独立编译期选择，不组成 profile bundle，不在 draw pipeline 上引入 runtime bool、
threshold 或 enum dispatch。`ZCSR_INSTANCE_LAYOUT` / `ZCSR_SORT_TIER` /
`ZCSR_INST_PERSISTENT_RING` 的合法值表、未知值拒绝规则与守卫见
`docs/TIER_OPTION_CONTRACT.md`；`ZCSR_COLOR_TIER` values and domain boundaries 见
`docs/RENDER2D_CONTRACT.md`；record stride 与 entry set 见 `zcsr/render_tier.h`。

Compile-time axes:

| option | values | default | effect |
|---|---|---|---|
| `ZCSR_INSTANCE_LAYOUT` | `full` / `pos_uv` / `compact` | `full` | record 类型、stride、可用 draw entry |
| `ZCSR_COLOR_TIER` | `linear` / `direct` | `linear` | present 是否执行一次 LUT encode |
| `ZCSR_SORT_TIER` | `key` / `none` / `full` | `key` | CPU index sort stage 是否编入 |
| `ZCSR_INST_PERSISTENT_RING` | `ON` / `OFF` | `OFF` | 准入条件满足时使用 persistent-mapped 3-slot ring；否则降级为 degraded 8-slot ring |

构建选项（下表是常用子集；完整 option 与默认值以根 `CMakeLists.txt` 为准）：

| option | default | effect |
|---|---|---|
| `ZCSR_BUILD_TESTS` | 跟随 `BUILD_TESTING`（默认 ON） | repository contract tests |
| `ZCSR_ENABLE_FORMAT_GATE` | `ON` | printf format-gate CTest |
| `ZCSR_ENABLE_BOX2D` | `OFF` | ON 时 FetchContent 获取 Box2D v3.1.1；默认构建不引入物理依赖 |
| `ZCSR_BUILD_BENCHMARKS` | `OFF` | 产出 `zcsr_benchmark` 目标（仅 CPU 阶段基准，不在 CTest 内） |
| `ZCSR_BUILD_FUZZERS` | `OFF` | libFuzzer 目标，要求 Clang |
| `ZCSR_ENABLE_SANITIZERS` | `OFF` | ASan+UBSan，仅 GCC/Clang；与 `ZCSR_ENABLE_TSAN` 互斥 |
| `ZCSR_ENABLE_TSAN` | `OFF` | ThreadSanitizer，仅 GCC/Clang；与 `ZCSR_ENABLE_SANITIZERS` 互斥 |

`ZCSR_ENABLE_WERROR` 在 GCC/Clang Linux 构建默认 ON，`ZCSR_ENABLE_WCONVERSION` 在
GCC/Clang 默认 ON；sanitizer 与 TSAN 属于 opt-in 调试构建选项，默认构建不开启。

Entry 是否存在由 layout 编译决定；调用 active tier 未编入的 symbol 产生 link error，
不产生 runtime return-0 stub。

## Records and renderer memory

- Record 类型、字段顺序、stride 与 compact pack encoding：`zcsr/gl_render.h`、
  `zcsr/render_tier.h`；record 语义与 cull/select 规则：`docs/RENDER2D_CONTRACT.md`、
  `docs/GL_BACKEND_CONTRACT.md`。
- Instance capacity 常量：`zcsr/culling.h`、`modules/glrender/glrender_internal.h`。
  Ring 分配为 `slots × slot_cap`，`slot_cap = ZCSR_GL_MAX_INSTANCES × stride`；
  persistent-mapped ring: 3 slots; degraded ring: 8 slots; 见 `docs/GL_BACKEND_CONTRACT.md` §0.4。
- Renderer 结构大小不写死：以 `zcsr_gl_renderer_bytes_required()` 返回值为准；
  `ZCSR_GL_RENDERER_BYTES` 是预留上限，不是固定推荐预留。

## Build

构建树必须位于源码树之外，固定布局 `<build-root>/<repo>/<preset>`，默认 preset 为
`main`；`repo_hygiene` 与根 CMake guard 阻止 in-tree build。guard 的便携默认
`<build-root>` 是相对于 checkout 的 `../../build/zcsr`，所以默认根下的同一布局表现为
`build/zcsr/<repo>/<preset>`；也可用 `-B` 显式指定任意 out-of-tree 根，或经
`ZCSR_BUILD_ROOT` 由自己的 wrapper 覆盖。复现命令、测试分层与守卫判据见
`docs/TESTING.md`。

Windows（`-G` 为示例 generator；CI 使用 runner 默认 generator，不要照搬）：

```
cmake -S <repo> -B <build-root>/<repo>/main -G "Visual Studio 18 2026" -A x64
cmake --build <build-root>/<repo>/main --config Release
ctest --test-dir <build-root>/<repo>/main -C Release --output-on-failure
```

Linux：

```
cmake -S <repo> -B <build-root>/<repo>/main -DCMAKE_BUILD_TYPE=Release
cmake --build <build-root>/<repo>/main -j
ctest --test-dir <build-root>/<repo>/main --output-on-failure
```

Linux backend dependencies：X11/GLX 需要 `libx11-dev`、`libgl1-mesa-dev`，
`libxrandr-dev` 可选；`inputext_x11` 需要 `libxtst-dev`；Wayland/EGL 需要
`wayland-client`、`wayland-scanner`、`wayland-protocols`、`libxkbcommon-dev`、
`libegl1-mesa-dev`；audio 可选 `libpipewire-0.3-dev` + `libspa-0.2-dev` 或
`libasound2-dev`。

macOS 15+：

```
cmake -S <repo> -B <build-root>/<repo>/macos -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0
cmake --build <build-root>/<repo>/macos -j
./tools/verify_macos_linear.sh
```

GL backend entries 需要真实 GUI session。macOS CI 作业运行配置内 CTest；缺少 FFmpeg/libwebp
时，对应 media backend 注册为显式 skip。真实 Mac 上的 NSOpenGL/linear frame GUI 验收由独立脚本
`tools/verify_macos_linear.sh` 完成，见 `docs/PLATFORM_VERIFICATION.md`。

Android（NDK r27c，ABI `arm64-v8a`，Android 13+ / API 33+）：

```
cmake -S android -B "<build-root>/<repo>/android-arm64" -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "<build-root>/<repo>/android-arm64" --parallel
```

GLES 3.0 特性声明由 ES 3.x 运行上下文满足下限；lifecycle、input、AAudio 与 native
marker 见 `android/README.md`；打包与设备测试脚本见 `docs/TESTING.md`。Android 可选
FFmpeg/libwebp 走 ABI-specific prebuilt root 或 `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 覆盖，当前
Android CI 壳不链接这些可选 media backend。

## Optional media dependencies

FFmpeg 与 libwebp 不随仓库分发；`third_party/prebuilt/` 被 `.gitignore` 排除。缺失时
build 仍成功，对应 backend fail-closed：WebP 与 FFmpeg 格式报告 `caps=false`，decode
返回 `UNSUPPORTED`。License 基线：本项目 AGPL-3.0；FFmpeg 必须为 LGPL variant 且
dynamic link，GPL variant 不可用。安装命令、root override 与版本矩阵见
`third_party/DEPENDENCIES.md`；格式能力、探测规则与 legacy 边界见 `docs/MEDIA_T0_SPEC.md`。
Each host uses its own platform/ABI prebuilt root: Apple 探测可选 `third_party/prebuilt/macos`、Homebrew
前缀、pkg-config 与系统路径，Android 走 ABI-specific prebuilt root `third_party/prebuilt/android-<abi>`
（ABI 缺失时为 `android`）；`ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 可显式覆盖。license gate
只接受 LGPL shared FFmpeg；检出 `--enable-gpl` 或 `--enable-nonfree` 的变体即使被探测到也
will not enable the backend。

## Constraints

- C17 only；不使用 C++、exception、RTTI。logging API and tier semantics 见
  `docs/LOGGING_CONTRACT.md`。
- 模块包含规则、opaque handles、内存归属/zero-heap policy 与 CMake target 命名的单源见
  `docs/API_REFERENCE.md` Rules；公共 API 的库内分配与调用方释放规则见
  `docs/MEMORY_OWNERSHIP.md`，逐条违约见 `docs/DEVIATIONS.md`（known violations，不是
  exceptions）。
- 一个 process 一个 window；window、native window surface（`zcsr_surface`）、input pump 属于 runtime host。
- Single render backend: OpenGL 3.3 Core / GLES 3.x。GPU 不可用时 create 失败，不退回 software。
- `linear` 为独立 present 轴；`RGBA16F` color attachment 不可用时 renderer 创建失败，
  不静默降级。

## Determinism and pixel comparison

Engine 只承诺**input determinism**：固定输入序列、固定资产、host-provided `dt` 与固定步长下，
同一 engine 版本的状态推进与渲染提交可复现。Recording、replay、frame hash、corpus storage and comparison tools
不属于 engine 契约，当前未实现，见 `docs/DETERMINISM.md` §7。comparison tiers：bit-exact
只在层 A（同机、同驱动、同构建，优先域 L linear 帧）；层 B 走 tolerance comparison，层 C 走 structural comparison；跨平台精确像素哈希不是无条件门，见 `docs/DETERMINISM.md` §6。
`zcsr_gl_read_rgba` 只是域 E encoded RGBA8 像素 readback，不是 replay mechanism，不产出帧哈希，
不构成确定性保证，也不携带 corpus entry。

## Performance notes

- The comparison workload is fixed to: 65,535 instances、1920×1080、nearest filter、alpha 0.75、`direct`
  color tier、单 texture、无 cull、无 sort。
- Metric is the per-frame GPU cost, measured with finish-equivalent frame time; present is excluded from frame time. Upload
  记账有两种互斥口径（上传计入 GPU 计时 / GPU-only），两种结果不可互换，引用任一
  数字必须标明口径。
- `Draw count` is bounded by `ZCSR_GL_MAX_INSTANCES`; overflow is split into chunks
  by capacity. The chunk count is an API-limit result, not a performance algorithm,
  and not a comparison metric.
- cross-engine comparison 仅在 simple instanced pipeline 且双方口径一致时成立；linear HDR、complex
  color stage、zcsr_light2d shadow pipeline 没有对应 comparison implementation，其数据不能写成跨引擎胜负结论。

## Documentation

完整文档目录（按分组、含契约归属与归档说明）：[`docs/README.md`](docs/README.md)。
API 函数级入口索引：[`docs/API_REFERENCE.md`](docs/API_REFERENCE.md)。

## License

GNU Affero General Public License v3.0（AGPL-3.0）。完整文本见 `LICENSE`。
Copyright (C) 2026 Talmaidev。

`third_party/` 与 `modules/*/third_party/` 下的第三方组件保留各自 license；汇总见
`THIRD_PARTY_NOTICES.md`。
