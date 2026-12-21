# ZCSR Architecture

## Repository boundaries

This repository is the engine layer. It contains independently built module libraries and the shared contract headers under `include/zcsr/`. The authoritative module set is the active `zcsr_module()` entries in the top-level `CMakeLists.txt`.

UIM, the runtime shell, the editor and the 2.5D tools are separate repositories. They consume engine targets through CMake; the engine does not include their sources or know their product types.

## Process ownership and build links

Ownership (process lifetime):

```text
runtime host
  ├── editor workspace   hosted module
  └── game module        hosted module
```

Build links (compile-time dependencies, not lifecycle):

```text
editor workspace ──links──> engine static libraries + contract headers
editor workspace ──links──> UIM
game module      ──links──> engine static libraries + contract headers
runtime host     ──links──> selected engine targets (surface/render bridge)
```

Hosted means lifetime is driven by the host; linked means a compile-time
dependency with no shared lifecycle. The engine does not link any product
repository.

## Projection spaces and ownership

A **projection space** is not a camera parameter and not a renderer. It is
defined by the CPU map (`world_to_px`, `px_to_world`,
`world_to_px_size`), the GPU carrier id (not shader text), the test-side
invariant set id, and the pipeline requirements (`depth`, `depth_sort`,
`clip`). The canonical definition and current status table are in
`docs/SPACE_CONTRACT.md`.

- [IMPLEMENTED] 2D, 2.5D, 3D orthographic, and 3D perspective are four
  independent camera types (`zcsr_camera_2d`, `zcsr_camera_2_5d`,
  `zcsr_camera_3d_ortho`, `zcsr_camera_3d_persp`), each with its own complete
  computation, its own View, and its own closed env
  (projection identity + S + P + L + internal effects). `zcsr_linear_space_select`
  selects exactly one closed env and one carrier slot; GL is implemented and
  Vulkan/D3D12/Metal remain `TARGET_UNIMPLEMENTED`. See `docs/CAMERA_ARCHITECTURE.md`.
- `docs/CAMERA_MATH_MODEL.md` owns the canonical arithmetic, coordinate
  conventions, derivation, and acceptance values for the four projection identities.
  `docs/CAMERA_ARCHITECTURE.md` owns module ownership and carrier boundaries.
- The camera contract has no compatibility shell, no second formula, and no
  shared base struct or parameter-block branch.
- `glrender` owns the render path. It consumes records, not a scene document,
  and does not own camera selection. A space that needs depth or a different
  sort policy must be rejected by a host that cannot satisfy those needs; do
  not degrade silently.

`RENDER2D_CONTRACT.md` freezes the default 2.5D space used by the shipped
2D/2.5D paths. Alternate spaces are legal only as bundles with their own GPU
source and pipeline declaration. The registered `zcsr_scene` 3D ortho path is
painter-order and does not claim depth-correct rasterization. The separate
`gl_render3d` Tier 0 baseline owns the depth attachment, shadow pass, and pixel
gate; it is not a `zcsr_space` carrier.

## Render architecture: 2D and 3D are one control surface

`ARCHITECTURE.md` is the control surface for both the 2D/2.5D and 3D render
paths. "2D" and "3D" are not two engines, and they are not two scene
semantics. They share the camera/space contract headers, material and shader
identity, the culling/LOD facilities compiled into the active build, and the
RHI adapter contract. Scene/ECS, a Render Graph, asset/glTF loading, and an
asset cache are reserved slots (`TARGET_UNIMPLEMENTED`) in this tree, not
shared shipped layers. The detail documents own formulas and pixel contracts;
they do not own backend selection.

![GPU and platform backend architecture](assets/gpu-architecture-2026.png)

### Layer status and reserved slots

| layer | state | reserved slots |
|---|---|---|
| 2D / 2.5D | GL 3.3 Core path; Light2D forward/deferred | — |
| 3D orthographic / perspective | GL/GLES 3D linear pipeline: depth frame, binding-provided view/projection MVP, directional shadow map, immutable mesh slots, linear directional/point/spot lights, linear exposure and palette grade, optional metallic-roughness direct-light PBR-lite (`zcsr/gl_render3d.h`); fixed-capacity instances, per-instance tint, sorted opacity, and AABB culling (`zcsr/gl_render3d_scene.h`) | glTF + asset cache |
| native backends | DEFERRED: adapter slot only; GL is the implemented path | D3D12 (Windows), VK (Linux/SteamOS/Android), Metal (macOS) |
| consoles | DEFERRED: no slot in this tree | GNM/GNMX, D3D12, NVN after platform access |
| Web | DEFERRED: separate track | WebGL2/WebGPU |

The API contract (`include/zcsr/gl_render3d.h`): meshes are immutable
GPU slots, the frame owns a depth renderbuffer, the shadow pass owns a depth
texture, and both passes write the existing RGBA16F linear frame before
`zcsr_gl_present` applies the color pipeline once. `gl_render3d_scene.h` adds a
caller-owned, fixed-capacity instance list over the same draws: per-instance
column-major model, linear RGB tint, cast-shadow flag, opacity/blend intent, up
to three distance LOD meshes, and CPU clip-space AABB culling for the main and
shadow passes. The 3D material path decodes DISPLAY/SRGB textures in the
sampler and leaves LINEAR textures untouched; base color, tint, lights, ambient,
clear color, grade, and exposure are linear inputs. The frame exposes a bounded
directional/point/spot light list and a linear palette grade. Meshes may opt
into a metallic-roughness direct-light PBR-lite path; the default remains the
legacy Lambert path. Transparent instances are blended after opaque instances
and sorted back-to-front by view depth; this is per-instance sorting, not
per-triangle order-independent transparency. The one shadow map is directional;
point and spot lights are unshadowed in Tier 0. The pipeline does not include
open-world streaming, ray tracing, mesh shaders, full PBR/IBL, GPU instancing,
or a high-end post stack. glTF import, skinned meshes, and asset streaming are
outside this API.

### Backend matrix and selection

| platform | primary native backend | baseline | state |
|---|---|---|---|
| Windows 10+ | D3D12 | GL | DEFERRED: diagram/adapter slot only; GL is the implemented path |
| macOS 15+ | Metal | GL (deprecated by Apple) | DEFERRED: diagram/adapter slot only; no native Metal and no MoltenVK performance claim |
| Linux / SteamOS | VK | GL | DEFERRED: diagram/adapter slot only; SteamOS stable remains the curated Linux target |
| Android (API 24+) | VK | GLES | DEFERRED: diagram/adapter slot only; GLES is the implemented path |
| PS5 / Xbox / Switch | GNM/GNMX, D3D12, NVN | none | DEFERRED until platform access |
| Web | WebGL2/WebGPU | none | DEFERRED; separate maintenance track |

Backend selection is a product profile chosen at build or startup, not a
per-map or per-mode switch. In 1.0, GL/GLES is the only implemented baseline.
`NativeHighPerformance` is a reserved profile name, not a built backend: a
product cannot select an adapter that does not exist in the tree.

If a native backend is ever opened, it is justified only when all three
conditions hold:

```text
N_unique >= ~1000 distinct draws
and the frame is CPU-bound
and the GPU has at least ~20% headroom
```

`N_unique` counts distinct mesh/material/shader combinations after batching and
instancing. One mesh expanded through instancing is one draw group, not one
thousand. When the frame is GPU-bound, switching to an explicit API does not
raise throughput.

The frame and benefit model is:

```text
T_frame = max(T_cpu, T_gpu) + T_bubble
Gain    ≈ (T_cpu_GL - T_cpu_native) / T_frame
N_threshold ≈ Gain_target * T_frame / c_draw

60 Hz:  16.67 ms * 0.15 / 2 us ≈ 1250 unique draws
144 Hz:  6.94 ms * 0.15 / 2 us ≈  520 unique draws
```

`c_draw` is the measured net saving per unique draw, not a guaranteed constant.
The 15% figure is a detection threshold, not a promise of a refresh-rate step.
The policy is: GL for ordinary scenes and simple products; native only for a
measured high-draw, CPU-bound product case.

The native backends are held at the diagram/contract layer: the diagram keeps
the adapter slots and selection rules; those slots are not implemented in this
tree.

Two boundaries are explicit:

- No backend is selected per map or per mode. A DX12 build does not switch to
  GL when the player enters a small map; a GL-only product does not carry a
  native backend it never uses.
- API versions are adapter work, not an engine rewrite. A future DX13, VK 1.x
  revision, or Metal revision changes the adapter behind the RHI contract; it
  does not change camera math, material semantics, or the reserved
  Scene/Render Graph slots.

The current 1.0 platform table is the shipping path; the native backends above
are deferred design slots, not claims about code in this tree. Web is a deferred
design slot on the same basis.

The network/online layer is separate from the GPU backend decision. Transport,
versioned protocol, lobby/matchmaking/relay, replay, telemetry, and the
single-player auth/update path form their own module boundary; they do not enter
the GL 3D slice.


## Contract documents and ownership

Each contract document owns one axis and does not restate the others.

| document | axis it owns | state |
|---|---|---|
| `docs/SPACE_CONTRACT.md` | projection-space classification, bundle semantics, fail-closed rules | CURRENT; the C type is `include/zcsr/space.h`, the predicate is `modules/space/` |
| `docs/CAMERA_ARCHITECTURE.md` | camera type contracts (four independent camera types: 2D / 2.5D / 3D ortho / 3D persp), closed env bundles, environment × backend tech stack, 2.5D bridge, capacity vs projection, Joy comparison, external handout intake | CURRENT; the four strong-typed cameras are the only camera implementations in the tree |
| `docs/LINEAR_SPACE_ARCHITECTURE.md` | four closed render environments (2D, 2.5D, 3D ortho, 3D perspective); each owns projection + shadow/palette/light; stable env factories, shared D/Q/composition only | DEFINITION; 2D/2.5D bind to the Light2D minimal-input contract through the coordinator; the GL 3D carrier consumes the neutral 3D runtime binding (view/proj/S/P/L/palette/lights); the Coordinator resolves each env × backend cell, with GL implemented and Vulkan/D3D12/Metal reserved slots |
| `docs/PROJECTION_SOURCE_CONTRACT.md` | where the 2D/2.5D projection formula lives: per-camera independent generation source (`projection/camera_2d.proj.json` / `projection/camera_2_5d.proj.json`), rendered at configure time by `tools/gen_camera_projection.py` into four in-tree generated products (CPU forward inline + GLSL macro per camera), owned and called by the `zcsr_camera_2d` / `zcsr_camera_2_5d` typed cameras and the 6 geo programs; CPU/GL consistency guarded by the real GL readback test and the generated-projection sync test | CURRENT; each camera has its own source/type/product — this separation is an architecture requirement, not a duplicated wheel |
| `docs/RENDER2D_CONTRACT.md` | default 2.5D render path: coordinates, color space, G-buffer, frozen entries | CURRENT / FROZEN for the shipped path |
| `docs/DETERMINISM.md` | time ownership, frame-hash domains (linear vs encoded, scene-only vs UI), headless corpus scope, cross-platform comparison tiers; it also supplies the L3 comparison domain | input determinism is TARGET; `ZCSR_FIXED_STEP_MS`, `--replay`, frame hash and corpus are UNIMPLEMENTED |
| `docs/LOGGING_CONTRACT.md` | logging API revision, compile-time tiers, frozen limits, status/filter semantics, ordering and flush, sink lifetime and reentrancy, crash path, fork rule | CURRENT; C type is `include/zcsr/log.h`, implementation is `modules/core/log/` |
| `docs/ADMISSION_CONTRACT.md` | `func_id` ABI, registry shape (compile-time table, no dynamic loading), how external implementations are compiled in, their zero-heap boundary, L1/L2/L3 criteria, tool ownership | TARGET; `impl_registry.h`, id table and admission runner are UNIMPLEMENTED |
| `docs/ARCHITECTURE.md` (this file) | zero-heap, zero-coupling, 2D/3D render control, backend matrix, thread model, and this index | CURRENT |

Three rules follow from that table:

- **Parameter authority is not formula authority.** The strong-typed camera
  (`zcsr_camera_2d` / `zcsr_camera_2_5d` / `zcsr_camera_3d_ortho` /
  `zcsr_camera_3d_persp`) and the live `GL_VIEWPORT` own the numbers;
  `PROJECTION_SOURCE_CONTRACT.md` owns where the arithmetic is implemented.
- **Determinism is not admission.** `DETERMINISM.md` owns which pixel domain is
  compared and under which platform tier; `ADMISSION_CONTRACT.md` owns the
  level names, epsilons and pass criteria. L3 never means "cross-platform
  bit-exact".
- **A space bundle is not the formula.** A bundle carries ids and invariants;
  it never carries shader text or a second formula.

Status labels used across those documents: `CURRENT` (current in-tree contract),
`TARGET(CONTRACT)` (declared contract target), `UNIMPLEMENTED` (not present in
this tree and must not be cited as shipped).

## Zero-Heap Policy

**Definition:** zero-heap is a policy target: zcsr-owned code must not call
`malloc`, `free`, `calloc`, or `realloc`. The current tree still contains known
zcsr-owned call sites in `scene_io`, `video`, and the FFmpeg-backed music handle;
they are violations, not exceptions. New zcsr-owned heap calls are forbidden.

**Scope:** This constraint applies to all code under `modules/` and `include/` that is part of the zcsr project.

**Exclusions:** Allocations made internally by system libraries are NOT counted against the zero-heap constraint:
- Wayland client library (`libwayland-client`)
- PipeWire (`libpipewire-0.3`, `libspa-0.2`)
- EGL / OpenGL (libEGL, libOpenGL, GLAD loader)
- FFmpeg (`libavformat`, `libavcodec`, `libavutil`, `libswresample`, `libswscale`) — see DEV-002
- Vendored single-file decoders (`minimp3`, `stb_vorbis`, `dr_flac`) — see DEV-003
- Operating system APIs (Win32, Android NDK, Cocoa)

These exclusions are listed by library, not by directory or file location; zcsr-owned state structs held behind a library handle remain zcsr responsibility (see "Third-Party Allocation Boundary" below).

**Implementation:** The zero-heap target is fixed-size pools plus caller-provided memory. In the current tree the enforced fixed pools include:
- `zcsr_surface`: pool of 4 (`ZCSR_SURFACE_POOL`)
- Several modules use static buffers or caller-provided memory

Known zcsr-owned `malloc`/`free` call sites remain in `scene_io`, `video`, and the FFmpeg-backed music handle; they are recorded as violations in `docs/DEVIATIONS.md` and are not exceptions.

The native debug overlay and 2.5D workspace live in the `zcsr_tools` repository, not in this engine.

## Zero-Coupling Policy

**Definition:** Module source files may only include shared contract headers from `include/zcsr/`. They must not include headers from other modules (no `../other_module/` or `modules/other/` includes).

**Enforcement:** `tools/check_no_cross_includes.sh` verifies this at build time.

**Exception:** Same-directory internal headers (e.g., `platform_internal.h`, `audiomix_internal.h`) are allowed and never leave their module.

## Platform Backends

| Platform | Window | Rendering | Audio | Input |
|----------|--------|-----------|-------|-------|
| Windows | Win32 | WGL + OpenGL | WASAPI | Win32 message pump |
| Linux | X11/GLX or Wayland + xdg-shell | GLX/EGL + OpenGL 3.3 Core | PipeWire or ALSA | X11/XIM or Wayland (wl_keyboard, wl_pointer) |
| Android | ANativeWindow | EGL + OpenGL ES | AAudio | AInputEvent |
| macOS | Cocoa | NSOpenGL | AudioUnit | Cocoa events |

This table is the current 1.0 shipping path. D3D12, VK, and Metal are DEFERRED
design slots described in "Render architecture"; they are not implemented in
this tree and must not be cited as shipped. Web is DEFERRED.

The Linux render path is the same GL 3.3 Core code for Intel `iris`, AMD
`radeonsi`, NVIDIA, and software Mesa. GPU vendor/driver/backend is classified
at runtime from `GL_VENDOR`/`GL_RENDERER`/`GL_VERSION` for diagnostics only;
there is no vendor macro and no application call required to enable an iGPU.
Build-time macros select only window/audio backend availability
(`ZCSR_LINUX_BACKEND_X11`, `ZCSR_LINUX_BACKEND_WAYLAND`).

Host platform and compiler tests are defined once in
`include/zcsr/platform_predicates.h` (`ZCSR_PLATFORM_IS_*`,
`ZCSR_COMPILER_IS_*`). C modules do not test `_WIN32`, `__APPLE__`,
`__linux__`, `__ANDROID__`, `_MSC_VER`, or `__GNUC__` directly; the
`platform_single_source_guard` CTest rejects raw host macros outside that
header. Objective-C `.m` shims are outside that C scan; their `__APPLE__` guards are
not a C-module policy exception.

### Linux Backend Split

`modules/platform/` is split per-backend:
- `platform_common.c` — shared pool, DPI, focus callbacks, display helpers
- `platform_win32.c` — Windows backend
- `platform_x11.c` — X11 backend
- `platform_wayland.c` — Wayland backend
- `platform_android.c` — Android backend
- `platform_cocoa.m` — macOS backend
- `platform_internal.h` — shared struct definitions and internal interfaces

Each backend file contains only its platform's code; no cross-platform `#if` blocks.

## Audio Backend

`modules/audiomix/`:
- `audiomix.c` — core mixer (channel mixing, format conversion)
- `audiomix_linux_alsa.c` — Linux ALSA output backend
- `audiomix_pipewire.c` — optional PipeWire output backend (Linux)
- `audiomix_internal.h` — shared backend struct and interface

CMake selects the Linux backend by availability (`ZCSR_AUDIO_BACKEND=auto|pipewire|alsa|none`).
`auto` prefers PipeWire, then ALSA; only when neither exists does the mixer use
the documented silent fallback. `zcsr_audiomix_backend_name()` reports the
compiled backend. The PipeWire backend uses a SPSC ring buffer between the mixer
thread and the realtime process callback, with int32 accumulation and clamping
to avoid overflow.

## Input Backend

`modules/input/` — keyboard contracts (`zcsr_input`), unified `ZCSR_KEY_*` enum,
and native-to-ZCSR translation tables in `input_keymap.c`.
`modules/inputext/` — mouse + gamepad input (`zcsr_input_ext`).

Every backend translates its native code to the same `ZCSR_KEY_*` value. The
native code is not exposed as the public key identity. Text is delivered
separately (`zcsr_input_ext_take_text`); `zcsr_key_event.key` carries only a
unified physical key. X11 uses XIM/XIC for committed UTF-8 text, Wayland uses
xkbcommon keymaps, Win32 uses `WM_CHAR`/`WM_IME_CHAR`, Android uses
`KeyEvent.getUnicodeChar`, and Cocoa uses `NSEvent characters`.

## Thread Model

```
zcsr thread model:
  Owned threads (created by zcsr):
    - Main thread (game loop)           x1
    - Dedicated audio worker thread      x1 per mixer
    - Dedicated decode worker thread     x1 per zcsr_music
    - PipeWire control thread             x1 per mixer (pipewire backend only)
  External threads (created by system libs, NOT managed by zcsr):
    - PipeWire data-loop RT thread(s)    (libpipewire internal)
    - WASAPI audio thread                 (OS internal)
    - AAudio callback thread              (OS internal)
  Thread pool: none.
```

All owned threads use `include/zcsr/thread.h`: mutex, condition variable, start/join, once, and sleep. Win32 and POSIX implementations live in `modules/thread/`; business modules do not include `<windows.h>` or `<pthread.h>`. Thread storage is caller-owned and must be joined before its containing object is destroyed.

**Communication between threads:**
- SPSC lock-free ring (audio decode → audio worker / RT thread)
- Atomic flags (state, pause, volume)
- No cross-thread signal dispatch (signal router is single-threaded)

### Window and Renderer Model

- Exactly one OS top-level window / `zcsr_surface` per process.
- Exactly one GL context, one `zcsr_gl_renderer`, and one main `while` loop.
- Inventory, map, settings, pause menu, and editor panels are pages/views rendered inside that window. They are not additional OS windows, swapchains, or GL contexts.
- Multiple native windows, a second GL context, or parallel render loops are unsupported (DEV-004).

**Thread-safety contracts:**
- `zcsr_gl_renderer`: one renderer per process, one current GL context, one render thread; multi-context and parallel renderer use are unsupported (DEV-004).
- `zcsr_surface_acquire/release`: main thread only, not thread-safe
- `zcsr_mixer`: audio worker thread owned by audiomix
- `zcsr_music`: decode thread owned by zcsr_music
- `on_process` callback (PipeWire): RT-safe only (no malloc, no blocking lock, no syscall)

### Surface Pool Thread Contract

`zcsr_surfaces[4]` in `platform_common.c` is a static fixed pool owned exclusively by the engine main thread. `zcsr_surface_acquire()` and `zcsr_surface_release()` must only be called from the main thread. The current implementation provides no internal lock and does not claim thread safety.

Surface creation, destruction, and lifecycle-related operations follow the platform API's calling-thread contract. Callers must not invoke acquire/release from worker threads, audio threads, system callback threads, or any other thread; the threading contract can be extended only by a deliberate redesign that covers pool concurrency ownership, lifecycle management, slot acquire/release synchronization, cross-thread release, init-failure cleanup, and concurrent access during destruction. Adding atomic operations to the `in_use` flag alone does not constitute a multi-thread-safe refactor.

The fixed pool capacity is 4. On exhaustion, acquire must fail explicitly; it must not grow via heap allocation.

### Zero-Heap and Threading Are Orthogonal

- **Zero-heap (policy target)**: memory allocation strategy. zcsr source code must not call `malloc`/`calloc`/`realloc`/`free`; target state lives in caller-provided buffers or fixed module-level pools. The current tree still has known zcsr-owned heap call sites recorded in `docs/DEVIATIONS.md`; they are violations, not accepted exceptions.
- **Threading**: execution model. zcsr uses dedicated worker threads for async I/O (audio, decode) plus a single-threaded game loop. No thread pool.

Fixed memory buffers are used by both main thread and worker threads. Being "fixed memory" does **not** mean "single-threaded", and being "multi-threaded" does **not** require heap allocation.

### Third-Party Allocation Boundary

zcsr's own source code must not directly call `malloc`/`calloc`/`realloc`/`free`, nor indirectly execute such allocation through custom wrapper functions. The only excluded allocations are those performed inside a third-party or system library's own API implementation:
- Allocations performed internally by system or third-party libraries in their API implementations
- Native resources created and managed by OS APIs

Callers should use the creation, destruction, and lifecycle management interfaces provided by the respective API. This boundary is not expanded by code location (platform, backend, integration, or system-library adaptation layer). Private state structs, ring buffers, scratch areas, and other zcsr-owned data stores created to adapt system libraries must still use caller-provided buffers, module-level fixed storage, or pre-declared-capacity static pools — not heap allocation. Passing a zcsr-allocated pointer to a system library does not change the allocation's ownership. Using objects created by system-library APIs or buffers managed by system libraries is not considered direct zcsr heap allocation.

Direct allocation calls and indirect allocation wrappers in zcsr's own source code are checked; the boundary must not be exempted based on file path, module name, or "system adaptation layer" labels.
