# macOS (Cocoa) Support

Official macOS backends for the zero-coupling game core. Each platform-touching module gains a
Cocoa backend behind its **unchanged** `include/zcsr/*.h` contract — `core` / `signal` / `hsm` /
`gamelogic` are pure C and untouched.

## Design — thin C-ABI shim

Cocoa requires Objective-C, but the module logic, structs, and state stay in the existing `.c`
files. Each module's macOS path delegates through a small **C-ABI shim** implemented in a
sibling `*_cocoa.m`:

| Module | C side (`#elif defined(__APPLE__)`) | Objective-C shim (`*_cocoa.m`) |
|--------|--------------------------------------|--------------------------------|
| platform | `zcsr_surface_*` → shim | `platform_cocoa.m` — borderless/transparent/top NSWindow, event pump |
| overlay  | `zcsr_overlay_render` → shim | `overlay_cocoa.m` — dark bg + text + bitmap + ≤3 buttons |
| render   | `zcsr_sprite_batch_flush` → shim | `render_cocoa.m` — solid-rect fill per sprite (placeholder, like X11/Win32) |
| input    | `zcsr_input_pump` → shim + trampoline | `input_cocoa.m` — NSEvent key down/up drain |
| audio    | `backend_play/stop` → shim | `audio_cocoa.m` — NSSound (single-stream) |

The `*_cocoa.h` headers are pure C (same-module, no cross-module/relative includes), so the
zero-coupling guard holds. The guard script `tools/check_no_cross_includes.sh` scans `.c`/`.m`
files, with `third_party/` as the sanctioned exception.

## Build (on a Mac)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(sysctl -n hw.ncpu)
./tools/check_no_cross_includes.sh
```

CMake enables the `OBJC` language only on Apple, globs `modules/*/*.m` into each module, compiles
the `.m` with `-fobjc-arc`, and links `-framework Cocoa` to platform/overlay/render/input/audio.
Linux/Windows builds stay pure C and are unaffected.

## Capability gates

- Build: CMake enables the OBJC language only on Apple; Linux/Windows builds stay pure C.
- Render: `zcsr_render_bench` draws 200 sprites in a window; best flush `<1ms`.
- Overlay: a dark always-on-top window shows text, a bitmap, and Start/Pause/Stop buttons;
  `<1ms/frame`.
- Input: key presses over the surface through `zcsr_input_poll` / `is_down`.
- Audio: registering a WAV and emitting `PLAY_SOUND` / `STOP_SOUND` plays/stops the sound.

## Scope notes

- **Build gate**: the Cocoa backends require a macOS toolchain to build; this archive does not
  record a macOS build.
- **Coordinate flip**: Cocoa origin is bottom-left; zcsr uses top-left. Overlay/render flip `y`
  against the view height; pixel offsets may need tuning on-device.
- **Immediate drawing**: `lockFocus`/`unlockFocus` mirrors the X11/Win32 immediate backends but
  is deprecated on recent macOS; the `NSView`+`drawRect:` path is outside this design.
- **RGBA blit**: render draws solid rects (first-pixel color), like the other backends; a
  `CGImage`/`IOSurface` blit is outside this design.
- **Event-pump ownership**: `zcsr_surface_pump_events` drains all NON-key events and leaves key
  down/up for `zcsr_input_pump` to consume, so a "surface pump then input pump" loop delivers keys.
- **Close semantics**: borderless windows have no close button; input treats "window no longer
  visible" as a close request.
- **Audio**: NSSound is single-stream (one current sound), matching Win32 `PlaySound`.
