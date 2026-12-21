# Classic 2D Game Core (Phase 0: contracts)

Extends the zero-coupling `zcsr` foundation into a minimal 2D game core. Same rules: modules
include **only** `include/zcsr/*` contracts (never each other); no heap (fixed/caller buffers);
`tools/check_no_cross_includes.sh` enforces it. C11.

## Modules
| Module             | Contracts | Owns |
|--------------------|-----------|------|
| `modules/input`     | `clock.h`, `input.h`, `window_event.h` | keyboard down/up, window close + cleanup, 60FPS frame timer |
| `modules/audio`     | `audio.h` | WAV player in ONE dedicated thread; **signals only** (`PLAY_SOUND`/`STOP_SOUND`) |
| `modules/render`    | `texture.h`, `sprite.h` | PNG via stb_image (single-header) + resource cache; batch sprite renderer |
| `modules/gamelogic` | `collision.h`, `save.h` | AABB collision; binary save/load (header + checksum) |
| integration/tests   | — | per-module logic tests; bench (200 sprites <1ms/frame); zero-coupling guard |

## Key invariants
- Audio talks to the rest of the game ONLY through the **signal router** (`signal.h`): wire
  `PLAY_SOUND` → `zcsr_audio_slot_play`, `STOP_SOUND` → `zcsr_audio_slot_stop`. No direct calls
  from game logic into audio.
- Rendering reuses the platform **surface** (`platform.h`) — no new windowing.
- `stb_image.h` is vendored under `third_party/` and included **only** by `modules/render`
  (configured with `STBI_MALLOC` to allocate from the cache buffer, no global heap growth).
- All cross-module communication is via contracts + signals; no module includes another module.
- Later extension work may make small behavior-preserving fixes to this core when required for
  coexistence with a new module. Such fixes must preserve the public contract, remain no-heap and
  zero-coupled, and be documented explicitly.

## Bench / acceptance
- `200 sprites render < 1ms/frame` (gate); renderer should scale toward n*10000 sprites.
- The coupling guard holds; existing modules are unaffected.
