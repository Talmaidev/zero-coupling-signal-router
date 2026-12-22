# ZCSR

[简体中文](README.zh-CN.md)

ZCSR is a cross-platform C17 render and scene kernel delivered as a static library with public contract headers. It creates no window: the window, native window surface, input pump and main loop belong to the runtime host. The kernel receives the caller-owned record array and count; it does not read game object structures or infer a batch size. Game logic, visibility policy and batching grouping are outside the kernel.

## Features

- Four camera modes and matching render environments: 2D, 2.5D height-shear, 3D orthographic and 3D perspective. All four share the external linear color contract and define their own color, lighting, shadow and texture rules; see `docs/CAMERA_ARCHITECTURE.md` and `docs/LINEAR_SPACE_ARCHITECTURE.md`.
- Single render backend baseline: OpenGL 3.3 Core / GLES 3.x. D3D12, Vulkan and Metal are contract slots without adapter code; the CPU backend is reserved and unavailable. When no GPU context is available, renderer creation fails; there is no software fallback.
- Optional FFmpeg and libwebp media backends. The libraries are not shipped in the repository; a missing dependency disables the backend fail-closed instead of failing the build.
- Input determinism: with a fixed input sequence, fixed assets, a host-provided `dt` and a fixed step, the same engine version reproduces state progression and the submitted frame. Recording, replay, frame hash and corpus comparison are not part of the engine contract.

## Usage

Include `zcsr/gl_render.h` and link the `zcsr_glrender` static library. The native window surface is supplied by the runtime host; renderer state lives in a caller-owned buffer.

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

The required renderer buffer size is returned by `zcsr_gl_renderer_bytes_required()`. `ZCSR_GL_RENDERER_BYTES` is a static arena upper bound, not a minimum reservation and not a value to pass blindly. Buffer alignment and memory ownership are documented in `docs/GL_BACKEND_CONTRACT.md` and `docs/MEMORY_OWNERSHIP.md`.

## Build

The ZCSR umbrella checkout provides the workspace-level build entry `tools/zcsr_build.sh`, a pure POSIX sh script; run it through a POSIX shell on Linux, macOS, Git Bash, MSYS2 or WSL.

```
sh tools/zcsr_build.sh --config Release
```

Useful entry arguments: `--only <component>` to select a component, `--build-root <dir>` for an out-of-tree build root, and `--dry-run` to print the plan without creating a build tree. The build root must stay outside every component checkout; the entry rejects a root inside the workspace.

To build the engine standalone:

```
cmake -S <engine-checkout> -B <out-of-tree-build-root>/engine/main -DCMAKE_BUILD_TYPE=Release
cmake --build <out-of-tree-build-root>/engine/main --config Release
```

In-tree builds are blocked by a repository guard. The complete CMake option list and defaults are in the root `CMakeLists.txt`; relevant opt-in options include `ZCSR_ENABLE_BOX2D` (fetches Box2D v3.1.1 at configure time, off by default) and `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT` to override the media prebuilt roots. Reproduction commands and opt-in sanitizer/fuzz presets are in `docs/TESTING.md`.

## Platforms

Maintenance baselines: Windows 10+, macOS 15+, Android 13+ (API 33+), and the Linux 2026 / SteamOS current PC baseline. Older systems may run by accident; the project does not commit to compatibility shims or add artificial version gates. GL 3.3 Core / GLES 3.x context requirements, Android `minSdkVersion=33` and the macOS 15.0 deployment target are recorded in `docs/GL_BACKEND_CONTRACT.md`.

Verification status is per platform and does not transfer across hosts:

- Windows 10+: the CI `windows` job configures, builds Release and runs CTest; a local out-of-tree Release configure, build and CTest run has also been performed, and the local FFmpeg/libwebp prebuilt roots are probed and enabled.
- Linux 2026 / SteamOS: CI `linux` and `linux-sanitizers` jobs configure headless, build and run CTest on the runner. A Windows-local verification does not run a native Linux build; native Linux media backend acceptance remains unverified locally.
- macOS 15+: the CI `macos-build` job configures, builds and runs the configured CTest suite on a macOS runner; Windows-local review covers source, CMake probe paths and CI configuration statically. Real-Mac NSOpenGL and linear-frame GUI acceptance requires a macOS GUI session and is handled by `tools/verify_macos_linear.sh`; Apple hardware compile/runtime and media backend acceptance have not been observed locally.
- Android 13+ / API 33+: the CI `android-build` job configures and builds the NDK r27c `arm64-v8a` shell target. Windows-local verification does not run an NDK or on-device build; on-device lifecycle, input and marker checks, and Android media backend acceptance, are not part of that shell target.

Platform source branches cover Win32, Cocoa, X11/GLX, Wayland/EGL and Android input and AAudio audio. The full per-platform matrix, media dependency boundaries and unverified items are in `docs/PLATFORM_VERIFICATION.md`.

## Documentation

`docs/README.md` is the documentation index. The tree keeps three ownership axes:

- `docs/API_REFERENCE.md` indexes public functions with parameters, returns, ownership and error-convention pointers; public headers are the signature authority.
- Module manuals keep their own math, physics and discrete technical classifications and evidence states.
- `docs/ARCHITECTURE.md` owns the system boundary, the out-of-contract scope table and component relations.

Other entry points:

- `docs/SPACE_CONTRACT.md` — projection-space classification, bundle fields and fail-closed rules.
- `docs/MEDIA_T0_SPEC.md` — frozen media contract: format tiers, dependency probing, decoder and seek boundaries.
- `docs/PLATFORM_VERIFICATION.md` — per-platform build/run verification matrix and remaining unverified items.
- `docs/TESTING.md` — test layering, build layout, reproduction commands and gate criteria.

## License

ZCSR source is licensed under GNU AGPL-3.0; the full text is in `LICENSE`. Copyright (C) 2026 Talmaidev.

Vendored and prebuilt third-party components keep their original licenses; AGPL-3.0 does not replace or override those terms. Notices are in `THIRD_PARTY_NOTICES.md`, and media dependency provenance, license requirements and directory layout are in `third_party/DEPENDENCIES.md`. The FFmpeg backend accepts an LGPL shared build only; GPL or non-free variants are not enabled by the license gate.