# 媒体依赖台账（third_party/prebuilt）

本目录是可选媒体后端（FFmpeg / libwebp）的**本地预编译落位**。二进制不入库（`third_party/prebuilt/` 由 `.gitignore` 排除），所以新 clone 默认没有它们，对应后端 fail-closed。

平台维护基线（只对未来主流系统负责维护）：Windows 10+、macOS 15+、Android 13+（API 33+）、Linux 2026 / SteamOS 当前 PC 基线；口径以 `docs/GL_BACKEND_CONTRACT.md` §10.1 为准。下表是第三方依赖在这些基线之上的覆盖登记，不是对旧系统的支持承诺。

**路径与安装命令**：§4 给出各平台安装命令，§2 记录 root override 前缀探测；本文件记录许可要求与目录布局。

## 1. 许可要求（硬约束）

| 项 | 要求 |
|---|---|
| 项目许可 | AGPL-3.0（仓库根 `LICENSE`） |
| FFmpeg | **LGPL 变体 + 动态链接**：`--enable-version3 --enable-shared --disable-static`；不得 `--enable-gpl`、不得 `--enable-nonfree`；关掉 `libx264 libx265 libxvid libfdk-aac` |
| 不可用变体 | `Gyan.FFmpeg*`、`BtbN.FFmpeg.GPL.Shared`、Homebrew 的 `ffmpeg` 公式、MacPorts 默认 `+gpl2` —— 均为 GPL |
| libwebp | BSD-3-Clause，静态或动态链接均可 |

## 2. 落位与探测

| 来源 | 前缀（`ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT`） | 链接 |
|---|---|---|
| 仓库 prebuilt（Windows） | `third_party/prebuilt/win64/{ffmpeg,libwebp}` | `lib/{avcodec,avformat,avutil,swscale,swresample}.lib`；`lib/{libwebp,libwebpdemux,libsharpyuv}.lib` |
| 仓库 prebuilt（Linux） | `third_party/prebuilt/linux64/{ffmpeg,libwebp}` | 裸名 `avcodec avformat avutil swscale swresample`、`webp webpdemux sharpyuv` |
| 仓库 prebuilt（macOS，可选） | `third_party/prebuilt/macos/{ffmpeg,libwebp}` | dylib 或静态库；CMake 另探测 Homebrew、pkg-config 与系统前缀 |
| 仓库 prebuilt（Android，可选） | `third_party/prebuilt/android-<abi>/{ffmpeg,libwebp}` | NDK 兼容静态库或共享库；`ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 可覆盖 |
| vcpkg（Windows） | `C:\vcpkg\installed\x64-windows` | 同上 `.lib` |
| Debian / Ubuntu / Kali | `/usr`（header 实际在 `include/<triplet>/`） | 裸名 |
| Fedora / RHEL（RPM Fusion） | `/usr`（header 实际在 `include/ffmpeg/`） | 裸名 |
| Arch | `/usr` | 裸名 |
| macOS（MacPorts） | `/opt/local` | 裸名 / dylib |

CMake 探测必须**头文件与库同时命中**才算启用，不能只用 `find_path` 判定：

- FFmpeg：头文件 `libavcodec/avcodec.h` 之外，还必须 `find_library` 到 `libavcodec`、`libavformat`、`libavutil`、`libswscale`、`libswresample` 五个库。
- libwebp：头文件 `webp/decode.h` 之外，还必须 `find_library` 到 `libwebp`、`libwebpdemux`、`libsharpyuv` 三个库。
- 头文件在、库不在 ⇒ `ZCSR_FFMPEG_FOUND=FALSE` / `ZCSR_LIBWEBP_FOUND=FALSE`，configure 输出逐项列出缺失的头/库，不会留到链接期才爆 undefined symbol。
- 许可证探测：若 `ffmpeg -buildconf`（回退 `-version`）出现 `--enable-gpl` 或 `--enable-nonfree`，FFmpeg 后端**禁用**并在 configure 阶段明确报这是 GPL/nonfree、非 LGPL 不合规；prebuilt 必须是 LGPL 构建。

只检测、不安装的脚本：`tools/check_media_deps.ps1`（Windows）、`tools/check_media_deps.sh`（POSIX 以及 MSYS/MINGW/Cygwin 下的 Windows 探测），输出缺头/缺库、版本、许可证与 root 变量，不执行 sudo、不改系统状态。

## 3. 依赖版本与平台覆盖

| 依赖 | 登记版本 | 许可证 | 链接方式 |
|---|---|---|---|
| FFmpeg | **BtbN `n8.1` LGPL shared**（prebuilt `n8.1.3-...`；libavcodec 62 / libavformat 62 / libavutil 60 / swscale 9 / swresample 6） | LGPL v3（`--enable-version3 --enable-shared --disable-static`；无 `--enable-gpl`、无 `--enable-nonfree`；未链 x264/x265/xvid/fdk-aac） | 动态链接 shared import lib + 运行时 DLL |
| libwebp | **1.4.0** | BSD-3-Clause（含 sharpyuv） | 静态或动态链接均可 |

平台覆盖矩阵：

| 平台 | FFmpeg | libwebp | 覆盖状态 |
|---|---|---|---|
| Windows 10+（VS 18 2026, MSVC 19.51, x64） | BtbN n8.1 LGPL shared（`third_party/prebuilt/win64/ffmpeg`，n8.1.3） | 1.4.0（`third_party/prebuilt/win64/libwebp`） | 仓库 prebuilt |
| Kali 2026（GCC / Clang / ASan） | 系统 apt LGPL 共享库（`libavcodec-dev` 等），以 `/usr` 前缀探测 | 系统 `libwebp-dev libsharpyuv-dev` | 系统 apt 包；按 `tools/check_media_deps.sh` 复核（NOT_VERIFIED） |
| macOS 15+（Clang / Cocoa） | 可选 LGPL shared macOS prebuilt；或经 Homebrew/pkg-config/系统前缀探测，但 GPL/non-free FFmpeg 会被许可证门禁用 | 可选 macOS prebuilt 或系统/Homebrew/MacPorts libwebp | 源码、CMake 探测与 CI 路径已在仓内；真实 Mac 编译与运行见 `docs/PLATFORM_VERIFICATION.md`；缺依赖时后端 fail-closed 并注册 skip |
| Android 13+ / API 33+（NDK r27c, arm64-v8a） | 可选 ABI 专属 LGPL shared FFmpeg prebuilt 或 `ZCSR_FFMPEG_ROOT` 覆盖；CI 壳不安装 FFmpeg | 可选 ABI 专属 libwebp prebuilt 或 `ZCSR_LIBWEBP_ROOT` 覆盖；CI 壳不安装 libwebp | 当前 CI 只构建 NDK 壳目标；可选媒体后端未链接，真机媒体验收尚未记录为已验证；状态见 `docs/PLATFORM_VERIFICATION.md` |

> 版本：随仓库落位的 prebuilt 按上表 pin；使用发行版包管理器时版本随发行版走，许可证基线（LGPL shared、禁 GPL/nonfree）不变。

## 4. 重新获取

| 平台 | 命令 |
|---|---|
| Windows | `vcpkg install ffmpeg libwebp --triplet x64-windows` |
| Debian / Ubuntu / Kali | `sudo apt-get install -y libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev libwebp-dev libsharpyuv-dev` |
| Fedora / RHEL | `sudo dnf install -y ffmpeg-devel libwebp-devel`（需先启用 RPM Fusion free） |
| Arch | `sudo pacman -S --needed ffmpeg libwebp` |
| macOS | FFmpeg 必须是 LGPL shared 合规构建；MacPorts 可使用 `sudo port install ffmpeg -gpl2 webp`。Homebrew FFmpeg 公式按本台账属 GPL，许可证探测会禁用后端；也可用 `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 指向合规 prebuilt |
| Android | 提供 NDK r27c / arm64-v8a 兼容的 LGPL shared FFmpeg 与 libwebp，放入 ABI 专属预置根，或通过 `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` 指向；CI 不假设包管理器安装这些依赖 |

`-DZCSR_FFMPEG_ROOT` / `-DZCSR_LIBWEBP_ROOT` 前缀取值见 §2；安装命令见 §4。

## 5. fixture 生成器

`prebuilt/win64/ffmpeg/bin/ffmpeg.exe`（Windows）、`prebuilt/linux64/ffmpeg/bin/ffmpeg`（Linux，需 `LD_LIBRARY_PATH=prebuilt/linux64/ffmpeg/lib`）。fixture 生成命令统一记录在 `tests/data/FIXTURES.md`；用系统包管理器装的话，直接用 PATH 上的 `ffmpeg`。
