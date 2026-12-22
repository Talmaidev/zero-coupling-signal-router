# macOS verification status

## Current state

The repository selects the Cocoa platform, GL, input, inputext and audio
sources on Apple through the root CMake branch. The macOS CI job configures,
builds and runs the configured CTest suite on a macOS runner.

This Windows checkout has not run the macOS sources on Apple hardware. The
sources, CMake probe paths and CI configuration are reviewed statically here;
real macOS compilation and runtime acceptance remain the macOS CI and real-Mac
verification path.

## Build and CTest

```sh
cmake -S <repo> -B <build-root>/<repo>/macos -DCMAKE_BUILD_TYPE=Release
cmake --build <build-root>/<repo>/macos -j
ctest --test-dir <build-root>/<repo>/macos --output-on-failure
```

## Real GUI acceptance

The unified linear-frame and NSOpenGL backbuffer check needs a macOS GUI
session. Run `tools/verify_macos_linear.sh` on a real Mac; it keeps its
out-of-tree build under `../zcsr-build-macos/verify_linear`, writes
`verify_macos_linear.log`, and fails if the linear-frame or GL renderer smoke
marker is absent.

## Media dependencies

FFmpeg and libwebp follow the root media probe rules in
`docs/MEDIA_T0_SPEC.md` §5. When a required macOS dependency is absent, the
matching backend disables itself at configure time and its CTest entry is an
explicit skip; the build does not link against the missing backend.

## Cocoa source mapping

- `modules/platform/platform_cocoa.m` — NSWindow/surface lifecycle and display
  metrics.
- `modules/glrender/glrender_cocoa.m` — NSOpenGL context and renderer hooks.
- `modules/input/input_cocoa.m` — NSEvent keyboard pump.
- `modules/inputext/inputext_cocoa.m` — Cocoa mouse/text monitor and
  GameController polling.
- `modules/audio/audio_cocoa.m` — NSSound playback shim.
