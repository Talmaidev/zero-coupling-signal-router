# Testing

## Build directory layout (enforced, not advisory)

Build and test artifacts **never** live inside the repository tree. All build
outputs go to a sibling build root; the repository checkout contains only
source, fixtures, and documentation.

- Source checkout: `<repo>`
- Shared out-of-tree build root: `<build-root>`, fixed layout
  `<build-root>/<repo>/<preset>`; the default preset is `main`, and separate
  configurations use separate preset directories. Existing preset directories
  are kept and updated incrementally by rebuilds; do not delete them when
  source changes.

Do not create `build`, `build-*`, `out`, `out-*`, or any scratch directory
inside the repository root. This layout is enforced by three layers:

1. **Configure-time guard** — the root `CMakeLists.txt` refuses any build tree
   that equals or sits under the source tree (`CMAKE_BINARY_DIR` under
   `CMAKE_SOURCE_DIR`) with a fatal configure error. In-repo configure fails;
   out-of-tree configure succeeds. The Android standalone project carries its
   own equivalent guard because the root guard does not cover `-S android`.
2. **`repo_hygiene` CTest gate** — registered under `LABELS
   "gate;hygiene"` (only when `ZCSR_BUILD_TESTS=ON`). It is a pure CMake
   `cmake -P` script (`cmake/repo_hygiene_check.cmake`), cross-platform, with
   no PowerShell/shell dependency, and it writes nothing inside the source
   tree. It scans this repository only: any `build*/`, `out*/`,
   `CMakeCache.txt`, `CMakeFiles/`, `Testing/`, `_dl/`, `_src/`, or stray
   `*.obj/*.pdb/*.ilk/*.exe` outside the allowlist fails the gate.
   `tests/data/**`, `tests/video_data/**`, `third_party/prebuilt/**`,
   `third_party/**`, and `.git/**` are allowed.
3. **Multi-repository read-only sweep** — the shared hygiene sweep script
   scans the router and its sibling repositories. Exit codes: `0` clean,
   `1` violations found, `2` required repo missing / scan incomplete. A
   checkout holding only this repository does not fail for missing siblings;
   the full sibling sweep does not run there.

Run the gate together with the test suite:

```sh
ctest -L gate --output-on-failure
```

## Build commands

### Windows (MSVC, x64, Release)

The `-G` generator below is an example for a local Visual Studio 18 2026
install; CI uses the runner default generator and does not pin `-G`.

```sh
cmake -S <repo> -B <build-root>/<repo>/main -G "Visual Studio 18 2026" -A x64
cmake --build <build-root>/<repo>/main --config Release
ctest --test-dir <build-root>/<repo>/main -C Release --output-on-failure
```

### Linux (GCC / Clang, Release; ASan+UBSan preset)

```sh
# GCC
cmake -S <repo> -B <build-root>/<repo>/main \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc

# Clang
cmake -S <repo> -B <build-root>/<repo>/clang \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang

# ASan + UBSan (GCC)
cmake -S <repo> -B <build-root>/<repo>/asan \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc \
  -DZCSR_ENABLE_SANITIZERS=ON

cmake --build <build-root>/<repo>/<preset> -j
ctest --test-dir <build-root>/<repo>/<preset> --output-on-failure
```

### macOS (Clang, Release; Cocoa backends)

```sh
cmake -S <repo> -B <build-root>/<repo>/macos -DCMAKE_BUILD_TYPE=Release
cmake --build <build-root>/<repo>/macos -j
ctest --test-dir <build-root>/<repo>/macos --output-on-failure
```

The configured CTest/CI coverage and remaining host-specific verification
evidence are listed in `docs/PLATFORM_VERIFICATION.md`. The real
NSOpenGL/linear-frame GUI acceptance is a separate macOS GUI-session script,
`tools/verify_macos_linear.sh`; media backends follow the same FFmpeg/libwebp
probe rules as other hosts.

### libFuzzer (Clang only, opt-in)

```sh
cmake -S <repo> -B <build-root>/<repo>/fuzz \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
  -DZCSR_BUILD_FUZZERS=ON -DZCSR_LOG_MODE=3
cmake --build <build-root>/<repo>/fuzz --target fuzz_log -j
ctest --test-dir <build-root>/<repo>/fuzz -R log_libfuzzer --output-on-failure
```

The normal build does not require Clang; `ZCSR_BUILD_FUZZERS=ON` is rejected on
non-Clang compilers instead of silently skipping the harness.

### Android (NDK r27c, arm64-v8a, Android 13+ / API 33+)

```sh
cmake -S <repo>/android -B <build-root>/<repo>/android-arm64 -G "Unix Makefiles" \
  -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-33 \
  -DCMAKE_BUILD_TYPE=Release
cmake --build <build-root>/<repo>/android-arm64 --parallel
```

The Android shell is a C17 build. It compiles the full engine plus the explicit
tier 1 log source list; it is a build/link verification target. The on-device
runtime check is driven separately by `tools/test_all_android.sh` (install,
launch, input injection, HOME resume, lifecycle and marker assertions); the
behavior assertion set is listed in `android/README.md`. Optional FFmpeg and
libwebp media backends follow the root CMake dependency rules; the current
Android shell target does not link them, and missing dependencies leave those
backend paths disabled rather than failing the NDK build. Host verification
status is recorded in `docs/PLATFORM_VERIFICATION.md`.

## Test inventory

Entry count is read from `ctest -N` (or `ctest --show-only=json-v1`) after
configure. Outcomes split into three separate buckets — passed, skipped,
failed — and a skip is not a pass: CTest's summary line reports failures only
among runnable entries, so "0 failed" must not be read as "all passed". Each
host reports its own passed/skipped/failed split.

These three buckets are per-run outcome classes, not implementation-status
labels. They do not map one-to-one onto the API/contract status states in
`docs/API_REFERENCE.md` (CURRENT / TARGET(CONTRACT) / UNIMPLEMENTED /
DEFERRED / OUT_OF_CONTRACT): a skipped entry means the host lacked the
display/backend the entry needs, not that the feature is unimplemented, and a
passed entry only proves that entry's checks on that host. Exit code 77 marks a
GL/display-dependent entry as skipped; see the `glrender`, `compact_pixel`,
and `glrender3d` registrations in `tests/engine/CMakeLists.txt`.

### Labels and entry classes

- `module`: engine module tests that link the real engine modules and their
  platform dependencies (not reduced to fake pure-CPU tests). The engine
  module set itself is the `module`-labeled subset listed by `ctest -L module`.
- `contract`: compile/header contracts, e.g. `c17_contract`, `header_cxx_smoke`.
- `guard` / `gate`: scripted source-level guards (listed below).
- `acceptance` / `audit`: camera, linear-space, Light2D and GL 3D carrier
  behavioral audits, split into `cpu` and `gl` entries.
- `fast`: short CPU contract entries; `fuzz`: opt-in libFuzzer entry.

The remaining entries are not engine module tests:

- compile/header contracts: `c17_contract`, `header_cxx_smoke`;
- scripted guards: `log_platform_isolation`, `log_source_manifest`,
  `log_no_malloc`, `glrender_tier_absence`, `repo_hygiene`;
- format-gate and fuzz entries (`format_gate`, `clang_tidy_format`, and the
  opt-in `log_libfuzzer`) are build checks, not engine module tests;
- the explicit skips carry the `skip` label.

### Platform-conditional registration

- `log_no_malloc` — MSVC only (dumpbin-based symbol scan).
- `input_win32_pump` — WIN32 only (real Win32 message path).
- `inputext_x11` — Linux X11 only (registered when `XTest.h` and
  `libXtst` are found).
- `preprocessor_guard` — Windows only; its runner is the PowerShell scanner.
- `glrender_only_consumer` — pins the `zcsr_glrender` link closure; skips
  (exit 77) when no display or GL 3.3 context exists.
- `log_tier0_symbols` — registered only under `ZCSR_LOG_FORCE_MINIMAL=ON`.
- FFmpeg/libwebp-backed media entries (AAC/M4A/Opus music, WebP static/animated,
  and both video T0 entries) are explicit skips when the configure probe did
  not find the required headers and every required library; the skip reason
  names the missing backend, and the entry is not linked against it.

### Guard criteria

Each guard checks a fixed contract predicate; a violation is a failure:

- `public_header_guards` — every header that declares an external C function
  must carry an `extern "C"` pair so a C++ TU links the unmangled symbol.
- `header_cxx_smoke` — every public header (except the Android-only headers)
  must be includable from a C++ translation unit; the source is generated
  from the real header list so a newly added header cannot silently escape.
- `header_link_smoke` — a C++ TU calls real C entry points; the linker
  resolves the unmangled C symbols from the C static library.
- `log_platform_isolation` — only the log platform leaf may include
  Windows/POSIX/Android/Apple OS headers.
- `log_source_manifest` — the explicit log source manifest and the directory
  contents do not drift apart.
- `log_no_malloc` — the log library defines no `malloc`/`free` symbol
  (dumpbin symbol scan).
- `glrender_tier_absence` — the entry the active layout tier did not compile
  must not be defined by the library, while the control entry must be
  present; the absent/present pair follows the resolved layout. An unresolved
  or unknown layout must not register a direction-ambiguous check; configure
  fails instead.
- `log_tier0_symbols` — in tier 0, `zcsr_log_write` is present while the
  backend symbol is absent.
- `format_gate` — the malformed format-string fixture fails compilation and
  the good fixture passes. On MSVC, when clang-cl is absent the entry is
  registered as an explicit visible skip (`SKIP_RETURN_CODE 0`) instead of
  silently removed. `clang_tidy_format` registers only when the installed
  clang-tidy actually lists `bugprone-format-string`.
- `version_pin` — the version pin contract.
- `doc_refs` — repository documentation cross-reference integrity.
- `linear_space_boundary` — linear-space module boundary contract.
- `legacy_camera_absent` — the removed camera modules, headers and entry
  points are absent from the tree; the four strong-typed cameras are the only
  camera implementations.
- `generated_projection_sync` — regenerates the projection products under
  `${CMAKE_CURRENT_BINARY_DIR}/check_generated_projection` (passed explicitly as
  `WORK_DIR`; never the source tree or working directory) and byte-compares
  (MD5) them against the in-tree products; it asserts that the 2D products
  carry no height-shear/`u_k` and that the 2.5D products carry the shear term.
- `gl_backend_contract_static` — GL backend frozen-contract static source
  check; paired with the behavioral fake-leaf entry
  (`gl_backend_contract_test`), which supplies the platform entry points and
  GL function-pointer double at link time, so no real display or driver is
  needed.
- `no_stdio_glrender` — the glrender module must use `ZCSR_LOG_*`, not direct
  `printf`/`fprintf`; shader formatting via `snprintf` is not an output call
  and is not matched.
- `preprocessor_guard` — audits `modules/` conditional preprocessor directives
  against the committed baseline snapshot; the exclusion rules and debt
  categories are documented in `docs/PREPROCESSOR_GUARD.md`.
- `platform_single_source_guard` — only `include/zcsr/platform_predicates.h`
  may test host platform/compiler macros; raw host macros elsewhere are
  rejected.
- `tier_option_contract` — locks the layout/sort/persistent-ring legal value
  tables, the layout resolver direction pair, and the root cache declaration
  enumeration; documented in `docs/TIER_OPTION_CONTRACT.md`.

### Media gate targets

The T0 media gate registers the format targets below, plus one music negative
contract:

| Domain | Targets |
|---|---|
| Image | `image_png`, `image_jpeg`, `image_gif`, `image_gif_anim`, `image_webp`, `image_webp_anim`, `image_bmp` |
| Music | `music_mp3`, `music_aac`, `music_m4a`, `music_wav`, `music_flac`, `music_ogg`, `music_opus` |
| Music negative | `music_negative` |
| Video | `video_mp4_h264`, `video_webm_vp9` |
| Font | `font_ttf`, `font_otf` |

Legacy and regression targets: `image_hdr`, `image_ico`, `music_api`,
`music_flac_legacy`, `music_flac_codec`, `font`, and the engine/core/ui
suites.

## Fixture passing conventions

The test domains pass fixture paths differently; the CTest registration
matches each convention explicitly.

- **Image tests** read the directory from the environment variable
  `ZCSR_TEST_DATA_DIR` (they do not inspect `argv`; fallback `"data"`). The
  registration sets `ZCSR_TEST_DATA_DIR=<repo>/tests/data` for all image
  targets.
- **Music and font tests** read the directory from `argv[1]` (fallback
  `"tests/data"`). They are registered as explicit targets with
  `COMMAND <target>_test <repo>/tests/data`.
- **Video tests** check `argv[1]` first, then fall back to
  `ZCSR_VIDEO_DATA_DIR`. Both are set: the command line passes
  `<repo>/tests/video_data` and the test property exports
  `ZCSR_VIDEO_DATA_DIR=<repo>/tests/video_data`.

Because every test runs from a per-test `run_<name>` build folder, no
relative `"."` or `"data"` fallback can resolve the fixtures; absolute paths
are always supplied by the registration.

## Device locks and timeouts

- Music targets hold the `zcsr_audio_device` resource lock so audio tests do
  not contend on the mixer/device. Timeout: **8 s**.
- Video targets: timeout **60 s** (decode + seek + failure paths).
- Font targets: timeout **10 s**.
- GUI/display targets hold the `zcsr_gui_display` lock.
- Fast CPU contract targets use a **30 s** cap: it is a hang guard, not a
  performance budget.

## Runtime dependencies

### Windows DLL placement

FFmpeg ships as shared DLLs. A POST_BUILD step (`zcsr_copy_ffmpeg_runtime`)
copies `${ZCSR_FFMPEG_ROOT}/bin/*.dll` next to every test executable that
links the FFmpeg backend (all music and video targets, plus `music_api`).
Image targets do not need the FFmpeg DLLs.

### Linux shared-library resolution

On Linux the FFmpeg shared libraries (`libav*.so`) resolve through the build
rpath: `${ZCSR_FFMPEG_ROOT}/lib` is added to `CMAKE_BUILD_RPATH` for FFmpeg
linked targets. No DLL copy step exists off Windows. If a local build drops
the rpath (e.g. a packaged binary), export
`LD_LIBRARY_PATH=${ZCSR_FFMPEG_ROOT}/lib` before running the tests.

On macOS, the prebuilt root, Homebrew prefix and pkg-config library directories
probed for FFmpeg/libwebp are added to the build rpath alongside
`${ZCSR_FFMPEG_ROOT}/lib`. If a local build strips that rpath, set
`DYLD_LIBRARY_PATH` to the probed FFmpeg or libwebp library directory before
running the tests.

On Android, supply NDK-compatible FFmpeg/libwebp libraries through the
ABI-specific prebuilt root or `ZCSR_FFMPEG_ROOT` / `ZCSR_LIBWEBP_ROOT`; the
current shell target does not link those optional media dependencies.

### Sanitizer noise allowance

FFmpeg's own global allocations can outlive `avformat`/`avio` teardown and
are reported by ASan as `<unknown module>` leaks. FFmpeg-linked music and
video targets run with `ASAN_OPTIONS=detect_leaks=0`; ASan/UBSan detection
otherwise stays enabled. Leaks, heap-buffer-overflow, or use-after-free
reports attributed to zcsr code are treated as defects, not noise.

## Warning policy

- MSVC: `/W4 /WX` — warnings are errors; a clean build means zero `warning C`
  diagnostics.
- GCC / Clang: `-Wall -Wextra -Wpedantic`; on Linux the strict gate promotes
  those warnings to errors via `-Werror` (`ZCSR_ENABLE_WERROR`, default ON;
  `-DZCSR_ENABLE_WERROR=OFF` is a local-bisect escape hatch only). macOS and
  Android NDK targets keep the warn-only policy; this Linux gate does not
  apply to them.
- Pre-existing baseline warnings are limited to frozen headers/modules: the variadic-macro extension in `diagnostics.h` and the >4095-char shader literal in `glrender_instanced.c`. New code must compile warning-free on both toolchains.
