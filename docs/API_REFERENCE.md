# ZCSR API Reference

The public API is defined by the headers in `include/zcsr/`; each module implements the functions declared in its own contract header.

The headers are authoritative. This page is an index, not a second copy of the prototypes.

## Status legend

Public APIs carry one of five status states. The state describes the evidence
level in this tree, not a test-run outcome (pass/skip/failed are per-host CTest
buckets; see `docs/TESTING.md`).

| Status | Meaning |
|---|---|
| `CURRENT` | Declared in a public header and implemented in this tree; runtime-backed behavior is covered by a test where the behavior requires a live display/context. |
| `TARGET(CONTRACT)` | Public contract target not yet proven in this tree: build/link, runtime, or dynamic evidence is still pending. The contract commits to the boundary, not to a shipped implementation. |
| `UNIMPLEMENTED` | Absent from this tree; must not be cited as shipped. |
| `DEFERRED` | Reserved native backend/adapter slot. GL/GLES is the only implemented baseline; D3D12/Vulkan/Metal are diagram/contract slots with no adapter code here. |
| `OUT_OF_CONTRACT` | Explicitly outside the current contract scope; no public API, uniform, or feature commitment is made. |

### Mapping to the camera math-model states

`docs/CAMERA_MATH_MODEL.md` uses a nine-state evidence vocabulary. The mapping
to the five API states is:

| Camera math-model state | API reference state |
|---|---|
| `CONFIRMED_MATH` | `CURRENT` (math/derivation verified) |
| `CONFIRMED_NORMAL_TRANSFORM_LIMITATION` | `CURRENT` (source-fact limitation confirmed, scope not extrapolated) |
| `SOURCE_REVIEW_REQUIRED` | `TARGET(CONTRACT)` |
| `BUILD_REQUIRED` | `TARGET(CONTRACT)` |
| `NOT_VERIFIED` | `TARGET(CONTRACT)` |
| `CONTRACT_REQUIRED` | `TARGET(CONTRACT)` |
| `TARGET_UNIMPLEMENTED` | `UNIMPLEMENTED` |
| `ACCEPTED_LIMITATION` | `CURRENT` (accepted, documented boundary) |
| `OUT_OF_CURRENT_CONTRACT` | `OUT_OF_CONTRACT` |

## Contract groups

| Area | Status | Headers |
|---|---|---|
| Core | `CURRENT` | `arena.h`, `state_buffer.h`, `value.h`, `log.h`, `diagnostics.h`, `thread.h`, `version.h` |
| Signal / state machine | `CURRENT` | `signal.h`, `hsm.h` |
| Platform / input | `CURRENT` | `platform.h`, `platform_predicates.h`, `window_event.h`, `input.h`, `input_ext.h`, `input_ext_android.h`, `input_android.h`, `input_keymap.h`, `clock.h` |
| Rendering | `CURRENT`; native non-GL backends are `DEFERRED` | `gl_render.h`, `gl_render_l2d_geo.h`, `gl_render_light2d_ext.h`, `gl_render3d.h`, `gl_render3d_scene.h`, `color_pipeline.h`, `color_shader_segments.h`, `texture.h`, `texture_atlas.h`, `sprite.h`, `color.h`, `transform.h`, `viewport.h`, `instance_sort.h`, `render_tier.h` |
| Cameras | `CURRENT` | `camera_2d.h`, `camera_2_5d.h`, `camera_3d_ortho.h`, `camera_3d_persp.h` |
| Linear space / projection space | `CURRENT`; non-GL env×backend cells are `DEFERRED` | `space.h`, `linear_space.h`, `linear_space/env.h`, `linear_space/env_2d.h`, `linear_space/env_2_5d.h`, `linear_space/env_3d_ortho.h`, `linear_space/env_3d_perspective.h`, `linear_space/detail_2d_common.h`, `linear_space/coordinator.h`, `linear_space/runtime_binding.h`, `linear_space/light2d_bridge.h` |
| Light2D | `CURRENT` | `light2d.h`, `light2d_floor.h`, `light2d_wall.h`, `light2d_box.h`, `light2d_light.h` |
| Audio | `CURRENT` | `audio.h`, `audio_mix.h`, `music.h` |
| Assets / imaging / media | `CURRENT` | `assets.h`, `resource.h`, `file_service.h`, `image.h`, `image_animation.h`, `font.h`, `font_atlas.h`, `video.h` |
| Scene | `CURRENT` | `scene.h`, `scene_io.h`, `scene_render.h`, `scene_submit.h` |
| Game / runtime data | `CURRENT` | `collision.h`, `save.h`, `culling.h`, `mesh_presets.h` |
| UI | `CURRENT` | `ui.h`, `ui_event.h`, `ui_types.h`, `ui_button.h`, `ui_toggle.h`, `ui_slider.h`, `ui_dropdown.h`, `ui_label.h`, `ui_separator.h`, `ui_image.h`, `ui_text_input.h`, `ui_text_edit.h`, `ui_scroll_view.h`, `ui_input.h`, `ui_draw_v2.h`, `ui_gl_backend.h`, `ui_gl_render_v2.h`, `ui_i18n.h` |

## Rules

- A module may include only `include/zcsr/*.h`; it must not include another module's source or a relative header.
- Public handles are opaque. Callers use create/destroy and the functions declared in the matching header.
- Memory ownership is normative per `docs/MEMORY_OWNERSHIP.md`. Zero-heap is a policy target; public APIs with internal allocation and their release functions are listed there. Those allocations are known violations, not exceptions.
- CMake target names match the module directories under `modules/`.
