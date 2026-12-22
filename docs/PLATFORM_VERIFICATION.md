# Platform verification status

This document records verification evidence and remaining unverified items for
each maintenance-baseline host. A CTest skip is not a pass; verification on one
host does not transfer to another host.

## Matrix

| Host | Build and CI evidence | Media dependencies | Runtime and GUI acceptance | Unverified by Windows-local verification |
|---|---|---|---|---|
| Windows 10+ | CI `windows` job configures, builds Release and runs CTest. Windows-local verification also runs an out-of-tree Release configure/build/CTest; the local FFmpeg and libwebp prebuilt roots are probed and enabled. | Required FFmpeg/libwebp headers and libraries must be present; a missing backend disables itself and registers an explicit skip. FFmpeg must pass the LGPL shared/GPL/non-free license gate. | CTest covers the configured Windows module and contract paths. `format_gate` skips when clang-cl is absent on MSVC. | No separate real-device GUI audit beyond the configured CTest run. |
| Linux 2026 / SteamOS baseline | CI `linux` and `linux-sanitizers` jobs configure headless, build and run CTest on the CI runner; Windows-local verification does not run a native Linux build. | CI installs only the minimal GL/build toolchain; FFmpeg/libwebp are absent there, so optional media backends follow fail-closed/skip. Distro packages or root overrides supply a compliant backend on a Linux host. | Headless CTest runs without a window/audio backend; display/GL-dependent entries follow their configured skip rules. | Native Linux media backend acceptance, and any Linux host not represented by the CI image. |
| macOS 15+ | CI `macos-build` job configures, builds and runs the configured CTest suite on a macOS runner; Windows-local verification reviews source, CMake probe paths and CI configuration statically. | The optional `third_party/prebuilt/macos` root, Homebrew/pkg-config/system paths and `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` overrides are probed; an absent required dependency disables the backend and registers a skip. GPL/non-free FFmpeg is disabled by the license gate. | Real NSOpenGL/linear-frame GUI acceptance needs a macOS GUI session and `tools/verify_macos_linear.sh`; `tools/collect_macos_logs.sh` collects that run's logs. | Apple hardware compile/runtime observed by Windows-local verification, macOS media backend acceptance, and real-Mac GUI acceptance. |
| Android 13+ / API 33+ | CI `android-build` configures and builds the NDK r27c arm64-v8a `zcsr_phase0` shell target; Windows-local verification does not run an NDK or on-device build. | The optional `third_party/prebuilt/android-<abi>` root or `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` override supplies NDK-compatible FFmpeg/libwebp. The current Android shell does not link optional media dependencies, and absent dependencies do not fail the shell build. | On-device lifecycle, input and marker checks are driven separately by `tools/test_all_android.sh`; media backend acceptance is not part of that shell path in the current tree. | NDK compile/runtime observed by Windows-local verification, on-device acceptance, and Android FFmpeg/libwebp backend acceptance. |

## Media dependency boundary

FFmpeg and libwebp follow the root probe rules in `docs/MEDIA_T0_SPEC.md` §5. A
backend is enabled only when its headers and every required link library are
present. When a required dependency is absent, the matching backend disables
itself at configure time, reports unsupported caps/decoding, and its CTest
entry is an explicit skip; the build does not link against the missing backend.

## Apple source mapping

- `modules/platform/platform_cocoa.m` — NSWindow/native window surface lifecycle and display
  metrics.
- `modules/glrender/glrender_cocoa.m` — NSOpenGL context and renderer hooks.
- `modules/input/input_cocoa.m` — NSEvent keyboard pump.
- `modules/inputext/inputext_cocoa.m` — Cocoa mouse/text monitor and
  GameController polling.
- `modules/audio/audio_cocoa.m` — NSSound playback shim.

The Cocoa sources are selected only by the Apple CMake branch. The real-Mac
GUI acceptance script keeps its out-of-tree build under
`../zcsr-build-macos/verify_linear`, writes `verify_macos_linear.log`, and fails
if the linear-frame or GL renderer smoke marker is absent.
