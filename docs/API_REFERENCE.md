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
| `TARGET_UNIMPLEMENTED` — non-GL backend/adapter slot | `DEFERRED` (contract slot, no adapter code in this tree) |
| `TARGET_UNIMPLEMENTED` — other absent target capability | `UNIMPLEMENTED` |
| `ACCEPTED_LIMITATION` | `CURRENT` (accepted, documented boundary) |
| `OUT_OF_CURRENT_CONTRACT` | `OUT_OF_CONTRACT` |

The nine-state labels remain the camera/math-model evidence vocabulary; the five
states above are the only API-level status words. Coordinator backend-slot
statuses in `coordinator.h` (`ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED`) are
code symbols for the env×backend slot state, not a sixth API status.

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

## Out-of-contract scope

The following are `OUT_OF_CONTRACT`: explicitly outside the current contract
scope. No public API, ABI surface, or feature commitment is made for them, and
they must not be cited as shipped.

| Area | Boundary |
|---|---|
| glTF import | Asset import beyond the own scene serialization in `scene_io.h`. |
| Asset cache | Runtime asset/source cache beyond the retain/reload surface in `resource.h`. |
| Skinned mesh | Skeletal animation and skinned vertex deformation. |
| Full PBR material pipeline | Replaceable full PBR surface; the current lighting boundary is the linear-space environment surface and the direct-light PBR-lite path. |
| IBL | Image-based lighting and irradiance/environment-map sampling. |
| Post-processing | Screen-space post passes after present. |
| GPU instancing | Hardware-instanced draw batching beyond the fixed CPU instance path. |
| Asset streaming | Background or async asset streaming with loading progression. |

## Rules

- A module may include only `include/zcsr/*.h`; it must not include another module's source or a relative header.
- Public handles are opaque. Callers use create/destroy and the functions declared in the matching header.
- Memory ownership is normative per `docs/MEMORY_OWNERSHIP.md`. Zero-heap is a policy target; public APIs with internal allocation and their release functions are listed there. Those allocations are known violations, not exceptions.
- CMake target names match the module directories under `modules/`.
- Result-enum APIs return `ZCSR_Result` (`ZCSR_OK` is 0) or the module result enum declared with the matching header: `zcsr_file_result_t`, `zcsr_resource_result_t`, `zcsr_scene_io_result`. The code list and shared `ZCSR_ERR_*` values are defined in `ui_types.h`; module-specific codes live in the module header.
- Failure returns are per-header, not global errno state: opaque create functions return NULL on failure; bool out-arg getters return false and leave the out-arg untouched; a module that exposes a failed/last-error accessor keeps the reason there; capacity and encoded-length `size_t` functions state their failure return in the header comment.
- Naming: free functions use lowercase `zcsr_<area>_*`; opaque types, enums, result codes, node/resource IDs and flags use uppercase `ZCSR_`; UI component accessors are `zcsr_node_*` and `zcsr_<component>_*`. The casing convention is a documentation statement; shipped API symbols are not renamed here.
- Perspective is not a scene raster: `zcsr_camera_3d_persp_billboard` and the inverse perspective pick are CPU utilities. Perspective world points and billboards reach Path A screen quads through CPU input; 3D scene rendering goes through the independent `gl_render3d` / `gl_render3d_scene` linear pipeline. The boundary is defined in `docs/SPACE_CONTRACT.md`.

## Function index

Each public free function (and the header's exported data symbol, where
present) is listed once per header that declares it; a function declared by
two headers appears under both. `inline` marks a header-defined inline accessor;
`data` marks an exported data symbol. The status is the header-level status
from the group table above unless the function's own header comment marks it
otherwise. Signatures, ownership and error return conventions are in the
header; this index does not reproduce prototypes.

| Function | Header | Status | Contract |
|---|---|---|---|
| `zcsr_arena_init` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_arena_alloc` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_arena_reset` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_arena_used` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_arena_capacity` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_arena_alloc_count` | `include/zcsr/arena.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_state_init` | `include/zcsr/state_buffer.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_state_get` | `include/zcsr/state_buffer.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_state_has` | `include/zcsr/state_buffer.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_state_set` | `include/zcsr/state_buffer.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_none (inline)` | `include/zcsr/value.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_bool (inline)` | `include/zcsr/value.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_int (inline)` | `include/zcsr/value.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_str (inline)` | `include/zcsr/value.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_log_level (data)` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_config_init` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_sink_init` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_init` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_shutdown` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_sink_add` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_sink_remove` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_set_level` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_get_level` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_set_tag_level` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_get_tag_level` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_reset_tag_levels` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_enabled` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_write` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_event` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_flush` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_mode` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_mode_name` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_dropped` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_written` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_now_ns` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_file_open` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_file_close` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_crash_open` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_crash_close` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_crash_write` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_crash_flush` | `include/zcsr/log.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_write` | `include/zcsr/diagnostics.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_log_now_ns` | `include/zcsr/diagnostics.h` | CURRENT | [LOGGING_CONTRACT.md](LOGGING_CONTRACT.md) |
| `zcsr_mutex_init` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mutex_destroy` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mutex_lock` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mutex_unlock` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_init` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_destroy` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_wait` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_timedwait` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_signal` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_cond_broadcast` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_thread_start` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_thread_join` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_thread_is_current` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_thread_sleep_ms` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_once` | `include/zcsr/thread.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| — | `include/zcsr/version.h` | CURRENT | [RELEASE_POLICY.md](RELEASE_POLICY.md) |
| `zcsr_emit` | `include/zcsr/signal.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_hsm_create` | `include/zcsr/hsm.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_hsm_destroy` | `include/zcsr/hsm.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_hsm_dispatch` | `include/zcsr/hsm.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_hsm_current` | `include/zcsr/hsm.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_create` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_create_opaque` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_destroy` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_native_handle` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_native_display` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_pump_events` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_attach_native` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_detach_native` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_display_count` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_display_get` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_mode` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_client_size` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_drag_region` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_move_to_display` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_refresh_hz` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_get_client_size` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_get_dpi_scale` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_dpi_callback` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_size_limits` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_focus_callback` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_notify_focus` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_platform_android_dispatch_focus` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_platform_android_set_config` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_platform_android_set_display_refresh_hz` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_cursor_shape` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_cursor_visible` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_set_cursor_bitmap` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_surface_reset_cursor` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_platform_capabilities` | `include/zcsr/platform.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| — | `include/zcsr/platform_predicates.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_window_close_requested` | `include/zcsr/window_event.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_init` | `include/zcsr/input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_pump` | `include/zcsr/input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_poll` | `include/zcsr/input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_is_down` | `include/zcsr/input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_inject_key` | `include/zcsr/input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mouse_state_update_edges` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mouse_state_merge_event_edges` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_text_input_capabilities` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_soft_keyboard_available` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_init` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_shutdown` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_pump` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_mouse` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_take_text` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_pad` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_touch` | `include/zcsr/input_ext.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_android_bind_activity` | `include/zcsr/input_ext_android.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_android_event` | `include/zcsr/input_ext_android.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_ext_android_reset` | `include/zcsr/input_ext_android.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_android_event` | `include/zcsr/input_android.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_input_android_reset` | `include/zcsr/input_android.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_keycode_from_native` | `include/zcsr/input_keymap.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_clock_now_ns` | `include/zcsr/clock.h` | CURRENT | [DETERMINISM.md](DETERMINISM.md) |
| `zcsr_frame_timer_init` | `include/zcsr/clock.h` | CURRENT | [DETERMINISM.md](DETERMINISM.md) |
| `zcsr_frame_timer_tick` | `include/zcsr/clock.h` | CURRENT | [DETERMINISM.md](DETERMINISM.md) |
| `zcsr_frame_timer_delta_ns` | `include/zcsr/clock.h` | CURRENT | [DETERMINISM.md](DETERMINISM.md) |
| `zcsr_gl_renderer_bytes_required` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_create` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_destroy` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_renderer_failed` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_render_backend_available` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_create_with_backend` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_query_gpu_info` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_depth_clip_control_available` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_query_capabilities` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_vsync` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_present` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_read_rgba` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_clear` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_clear_target` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_create` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_create_ex` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_upload` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_filter` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_destroy` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_query_meta` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_quad` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_begin` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_flush` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_batch` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_scissor` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_scissor_off` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_target` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_text` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_font_atlas` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_get_font_atlas` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_font_buffer_bytes_required` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_font_from_file` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_font_from_bytes` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_font_default` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_texture_filter_default` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_get_texture_filter_default` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_texture_quality` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_get_texture_quality` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_atlas_batch` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_path_a_tint_linear` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_get_path_a_tint_linear` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_instances` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_instances_visible` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_instances_plain` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_instances_compact` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_color_ramp` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_instance_upload` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_set_instance_orphan` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_scanned` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_touch_bytes` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_upload_bytes` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_skipped` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_dead` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_offscreen` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_alpha0` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_cull_path` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_upload_calls` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_map_writes` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_persistent_ready` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_instance_stats_reset` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_sort_instances` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_instance_run` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_instance_batch` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_sorted_runs` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_sort_state` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_submit_state` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_gpu_timer_begin` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_gpu_timer_end` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_gpu_timer_last_ms` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_fill_rect` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_line` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_draw_rect` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_texture_upload_region` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_queue_atlas_sprite` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_queue_atlas_sprite_rot` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_fill_circle` | `include/zcsr/gl_render.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_l2d_geo_begin_2d` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_begin_2_5d` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_face` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_tex_face` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_tex_face_ex` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_nmap_face` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_geo_end` | `include/zcsr/gl_render_l2d_geo.h` | CURRENT | [LIGHT2D_PIPELINE_MAP.md](LIGHT2D_PIPELINE_MAP.md) |
| `zcsr_gl_l2d_set_color_pipeline` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_get_color_pipeline` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_post_process_hook` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_state_push` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_state_pop` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_target_create` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_target_resize` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_target_destroy` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_gbuffer_begin` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_gbuffer_is_bound` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_bind_default_target` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_bind_composite_target` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_finalize_composite` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_bind_target_textures` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_program` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_light_env_kind` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_1f` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_2f` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_3f` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_4f` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_1i` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_uniform_vec4_array` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_ray_boxes` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_blend_mode` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_draw_fullscreen_quad` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_draw_quad` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_shadow_begin` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_shadow_edge` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_shadow_fill` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_shadow_end` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_lightbuf_begin` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_light_emit` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_lightbuf_end` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_bind_light_texture` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_l2d_set_msaa` | `include/zcsr/gl_render_light2d_ext.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_gl_3d_validate_scale` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_validate_model_matrix` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_validate_shadow_bias` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_mat4_identity` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_mat4_multiply` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_mesh_create` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_mesh_destroy` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_begin` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_draw_mesh` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_draw_mesh_tinted` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_draw_mesh_material` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_end` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_begin_shadow` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_end_shadow` | `include/zcsr/gl_render3d.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_scene_init` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_scene_add` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_scene_add_ex` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_scene_add_lod` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_draw_scene` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_draw_scene_shadow` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_scene_transparent_dropped` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_gl_3d_clip_aabb_visible` | `include/zcsr/gl_render3d_scene.h` | CURRENT | [GL_BACKEND_CONTRACT.md](GL_BACKEND_CONTRACT.md) |
| `zcsr_color_pipeline_tier` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_color_pipeline_tier_encodes` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_color_pipeline_default` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_color_pipeline_build_encode_lut` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_color_pipeline_to_display` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_color_pipeline_to_linear` | `include/zcsr/color_pipeline.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_glsl_display_to_linear (data)` | `include/zcsr/color_shader_segments.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_glsl_hsv_pair (data)` | `include/zcsr/color_shader_segments.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_glsl_oklab_pair (data)` | `include/zcsr/color_shader_segments.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_glsl_apply_recolor (data)` | `include/zcsr/color_shader_segments.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| — | `include/zcsr/texture.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_atlas_pack` | `include/zcsr/texture_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_atlas_build_regions` | `include/zcsr/texture_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_atlas_lookup` | `include/zcsr/texture_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_atlas_blit` | `include/zcsr/texture_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_sprite_draw` | `include/zcsr/sprite.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_sprite_draw_at_height` | `include/zcsr/sprite.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_sprite_draw_lit` | `include/zcsr/sprite.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| — | `include/zcsr/color.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_transform_set_position (inline)` | `include/zcsr/transform.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_transform_set_rotation (inline)` | `include/zcsr/transform.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_transform_set_scale (inline)` | `include/zcsr/transform.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_transform_identity (inline)` | `include/zcsr/transform.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_init` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_set_workspace` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_update` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_display_to_logic` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_logic_to_display` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_viewport_hit_content` | `include/zcsr/viewport.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_sort_key_order (inline)` | `include/zcsr/instance_sort.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_sort_merge_index (inline)` | `include/zcsr/instance_sort.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_sort_merge_rec (inline)` | `include/zcsr/instance_sort.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_sort_index_stable (inline)` | `include/zcsr/instance_sort.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_sort_instance_order (inline)` | `include/zcsr/instance_sort.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_tier_stride (inline)` | `include/zcsr/render_tier.h` | CURRENT | [TIER_OPTION_CONTRACT.md](TIER_OPTION_CONTRACT.md) |
| `zcsr_camera_2d_init` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_set_viewport` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_set_zoom` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_move_to` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_view_make` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_world_to_px` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_px_to_world` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2d_world_to_px_size` | `include/zcsr/camera_2d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_init` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_set_viewport` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_move_to` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_set_pitch_deg` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_pitch_to_shear` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_get_pitch_deg` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_view_make` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_world_to_px` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_px_to_world_at_z` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_px_to_world_ground` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_world_to_px_size` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_2_5d_sort_key` | `include/zcsr/camera_2_5d.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_init` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_set_target` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_set_viewport` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_view_make` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_project` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_screen_to_ground` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_ortho_screen_to_plane` | `include/zcsr/camera_3d_ortho.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_init` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_set_viewport` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_set_clip` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_look_at` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_view_make` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_project` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_screen_to_ground` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_screen_to_plane` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_billboard` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_camera_3d_persp_px_per_unit` | `include/zcsr/camera_3d_persp.h` | CURRENT | [CAMERA_ARCHITECTURE.md](CAMERA_ARCHITECTURE.md) |
| `zcsr_space_get` | `include/zcsr/space.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_space_id_name` | `include/zcsr/space.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_space_can_attach` | `include/zcsr/space.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| — | `include/zcsr/linear_space.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_env_allows_light (inline)` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_env_config_2d` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_env_config_2_5d` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_env_config_3d` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_mat4_transform_vec4` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_mat4_transform_point` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_shadow_pcf` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_compose` | `include/zcsr/linear_space/env.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_env_2d` | `include/zcsr/linear_space/env_2d.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_env_2_5d` | `include/zcsr/linear_space/env_2_5d.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_env_3d_ortho` | `include/zcsr/linear_space/env_3d_ortho.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_env_3d_perspective` | `include/zcsr/linear_space/env_3d_perspective.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_clamp01` | `include/zcsr/linear_space/detail_2d_common.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_2d_view_valid` | `include/zcsr/linear_space/detail_2d_common.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_ramp_sample` | `include/zcsr/linear_space/detail_2d_common.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_palette_height_tint` | `include/zcsr/linear_space/detail_2d_common.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_radial_fade` | `include/zcsr/linear_space/detail_2d_common.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_backend (data)` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_count` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_backend_count` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_id_at` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_backend_at` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_identity` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_select_env` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_backend_slot` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_backend_status` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_backend_status_name` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_select` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_env_name` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_backend_name` | `include/zcsr/linear_space/coordinator.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_binding_light_is_valid (inline)` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_binding_3d_is_valid (inline)` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_binding_light_default_parallel` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_env_allows_light` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_bind_3d_ortho` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_bind_3d_persp` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_linear_space_bind_light_ortho` | `include/zcsr/linear_space/runtime_binding.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_light2d_env_kind_from_linear_env` | `include/zcsr/linear_space/light2d_bridge.h` | CURRENT | [LINEAR_SPACE_ARCHITECTURE.md](LINEAR_SPACE_ARCHITECTURE.md) |
| `zcsr_light2d_scene_lighting_default` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_scene_lighting_is_valid` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_sun_to_light` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_parallel_shadow_length_px` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_camera_2d` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_camera_2_5d` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_get_camera_2d` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_get_camera_2_5d` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_gbuffer_handle` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_limits_default` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_buffer_bytes_required_ex` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_buffer_bytes_required` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_create` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_create_ex` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_destroy` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_resize` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_quality` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_begin_geometry` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_begin_lighting` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_add_light` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_end_lighting` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_scene_lighting` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_get_scene_lighting` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_env_input_make` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_env_input_is_valid` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_env_input_supported` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_env_input_accepts_light` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_env_input` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_get_env_input` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_clear_lights` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_set_options` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_get_options` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_add_occluder` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_clear_occluders` | `include/zcsr/light2d.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_create` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_destroy` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_set_size` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_set_tint` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_get_size` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_floor_render` | `include/zcsr/light2d_floor.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_create` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_destroy` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_set_geometry` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_set_tint` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_get_geometry` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_wall_render` | `include/zcsr/light2d_wall.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_create` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_destroy` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_set_geometry` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_set_tint` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_get_geometry` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_box_render` | `include/zcsr/light2d_box.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_create` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_destroy` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_set_position` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_set_radius` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_set_color` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_set_intensity` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_get_position` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_get_radius` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_get_color` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_get_intensity` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_light2d_light_to_zcsr_light` | `include/zcsr/light2d_light.h` | CURRENT | [LIGHT2D_INTEGRATION.md](LIGHT2D_INTEGRATION.md) |
| `zcsr_audio_playback_available` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audio_start` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audio_stop` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audio_register_wav` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audio_slot_play` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audio_slot_stop` | `include/zcsr/audio.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_audiomix_backend_name` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_output_supported` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_start` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stop` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_set_device_callback` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_register_wav` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_play` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_play_ex` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_set_master_gain` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_set_bus_gain` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_list_output_devices` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_set_output_device` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_get_output_device` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stop_channel` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_slot_play` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_slot_stop` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_poll_finished` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_attach_stream` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_feed_stream` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stream_set_volume` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stream_set_paused` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stream_consumed_frames` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stream_flush` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mix_stream_detach` | `include/zcsr/audio_mix.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_music_format_supported` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_get_spec` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_detect_format` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_buffer_bytes_required` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_load` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_destroy` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_attach_mixer` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_play` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_stop` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_pause` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_resume` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_set_volume` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_set_loop` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_get_state` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_position_ms` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_duration_ms` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_seek_ms` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_get_error` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_get_info` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_cover_bytes_required` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_get_cover` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_set_threaded` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_music_pump` | `include/zcsr/music.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_set_base_dir` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_set_android_asset_manager` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_read` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_resolve` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_texture_with_buffers` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_font` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_assets_sound` | `include/zcsr/assets.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_resource_result_t` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_init` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_shutdown` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_register_processor` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_load` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_retain` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_unload` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_get_stats` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_get_metadata` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_get_data` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_resource_reload` | `include/zcsr/resource.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_file_service_create` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_service_destroy` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_service_mount` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_service_unmount` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_service_resolve` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_stat` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_exists` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_open` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_next` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_close` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_create` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_create_recursive` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_open_read` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_open_write` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_read` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_write` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_seek` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_close` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_delete` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dir_delete` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_rename` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_file_copy` | `include/zcsr/file_service.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_image_detect_format` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_caps` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_format_name` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_decode` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_chroma_key` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_make_variant` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_palette_remap` | `include/zcsr/image.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_info_of` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_buffer_bytes` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_open` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_frame` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_delay_ms` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_image_anim_close` | `include/zcsr/image_animation.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_font_buffer_bytes_required` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_glyph_buffer_bytes` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_load` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_destroy` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_get_metrics` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_rasterize` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_get_kerning` | `include/zcsr/font.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_buffer_bytes_required` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_create` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_destroy` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_set_font` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_begin_frame` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_atlas_get_metrics` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_font_draw_text` | `include/zcsr/font_atlas.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_video_platform_caps` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_open` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_get_info` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_frame_bytes` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_read_frame` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_seek_ms` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_seek_frame` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_close` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_last_error` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_video_error_string` | `include/zcsr/video.h` | CURRENT | [MEDIA_T0_SPEC.md](MEDIA_T0_SPEC.md) |
| `zcsr_scene_init` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_add` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_remove` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_get` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_get_const` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_entity_quad` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_set_quad` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_has_quad` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_clear_quad` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_build_order` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_pick` | `include/zcsr/scene.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_serialize` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_free_text` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_deserialize` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_save` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_load` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_io_result_name` | `include/zcsr/scene_io.h` | CURRENT | [SPACE_CONTRACT.md](SPACE_CONTRACT.md) |
| `zcsr_scene_build_instances` | `include/zcsr/scene_render.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_build_quad_instances` | `include/zcsr/scene_render.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_draw_quads` | `include/zcsr/scene_render.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_submit_camera_2_5d` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_entity_world_quad` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_build_lit_order` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_submit` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_submit_3d_begin_ortho` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_scene_submit_3d_begin_persp` | `include/zcsr/scene_submit.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_aabb_intersect` | `include/zcsr/collision.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_aabb_contains_point` | `include/zcsr/collision.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_aabb_ray_intersect` | `include/zcsr/collision.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_circle_aabb_intersect` | `include/zcsr/collision.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_aabb_sweep` | `include/zcsr/collision.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_save_write` | `include/zcsr/save.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_save_read` | `include/zcsr/save.h` | CURRENT | [MEMORY_OWNERSHIP.md](MEMORY_OWNERSHIP.md) |
| `zcsr_aabb_in_view` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_cull_linear` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_grid_build` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_grid_query` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_view_coverage` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_clear` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_set` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_clear_bit` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_test` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_count` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_bitmap_to_indices` | `include/zcsr/culling.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_mesh_preset_count` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mesh_preset_stable_key` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mesh_preset_defaults` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mesh_preset_validate` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mesh_preset_counts` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_mesh_preset_generate` | `include/zcsr/mesh_presets.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_create` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_destroy` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_set_viewport` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_create` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_destroy` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_set_rect` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_rect` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_world_rect` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_set_flags` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_flags` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_set_z_order` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_set_parent` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_component_id` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_parent` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_child_count` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_child_at` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_set_focus` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_get_focus` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_get_dropped_events` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_get_dropped_draw` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_set_color` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_node_get_color` | `include/zcsr/ui.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_poll_event` | `include/zcsr/ui_event.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_peek_event` | `include/zcsr/ui_event.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_clear_events` | `include/zcsr/ui_event.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| — | `include/zcsr/ui_types.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_button_set_text` | `include/zcsr/ui_button.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_button_set_enabled` | `include/zcsr/ui_button.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_toggle_set_value` | `include/zcsr/ui_toggle.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_toggle_get_value` | `include/zcsr/ui_toggle.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_toggle_set_text` | `include/zcsr/ui_toggle.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_toggle_set_enabled` | `include/zcsr/ui_toggle.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_set_range` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_set_step` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_set_value` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_get_value` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_set_orientation` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_slider_set_enabled` | `include/zcsr/ui_slider.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_clear_items` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_add_item` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_set_selected` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_get_selected` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_get_item_count` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_get_item_text` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_set_max_popup_height` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_dropdown_set_enabled` | `include/zcsr/ui_dropdown.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_label_set_text` | `include/zcsr/ui_label.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_label_set_color` | `include/zcsr/ui_label.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_label_set_alignment` | `include/zcsr/ui_label.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_separator_set_orientation` | `include/zcsr/ui_separator.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_separator_set_color` | `include/zcsr/ui_separator.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_separator_set_thickness` | `include/zcsr/ui_separator.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_image_set_resource` | `include/zcsr/ui_image.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_image_set_uv` | `include/zcsr/ui_image.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_image_set_tint` | `include/zcsr/ui_image.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_image_set_fit_mode` | `include/zcsr/ui_image.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_text` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_get_text` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_max_bytes` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_read_only` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_placeholder` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_cursor` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_get_cursor` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_selection` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_input_set_enabled` | `include/zcsr/ui_text_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_utf8_codepoint (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_utf8_decode (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_utf8_valid (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_utf8_next (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_utf8_prev (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_on_boundary (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_bind (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_has_selection (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_selection_bounds (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_set (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_erase_range (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_delete_selection (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_insert (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_backspace (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_delete_forward (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_move_cursor (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_cursor_home (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_cursor_end (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_set_cursor (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_select_all (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_text_set_selection (inline)` | `include/zcsr/ui_text_edit.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_content_size` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_offset` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_get_offset` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_scroll_axes` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_scrollbar_visibility` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_scrollbar_thickness` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_scroll_view_set_enabled` | `include/zcsr/ui_scroll_view.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_process_input` | `include/zcsr/ui_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_release_pointer` | `include/zcsr/ui_input.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_ui_build_draw_list` | `include/zcsr/ui_draw_v2.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_ui_get_draw_command_count` | `include/zcsr/ui_draw_v2.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_ui_get_draw_command` | `include/zcsr/ui_draw_v2.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_ui_gl_render_v2` | `include/zcsr/ui_gl_render_v2.h` | CURRENT | [RENDER2D_CONTRACT.md](RENDER2D_CONTRACT.md) |
| `zcsr_ui_tr` | `include/zcsr/ui_i18n.h` | CURRENT | [ARCHITECTURE.md](ARCHITECTURE.md) |
| `zcsr_generated_camera_2d_forward (inline)` | `include/zcsr/generated/camera_2d_forward.h` | CURRENT | [PROJECTION_SOURCE_CONTRACT.md](PROJECTION_SOURCE_CONTRACT.md) |
| `zcsr_generated_camera_2_5d_forward (inline)` | `include/zcsr/generated/camera_2_5d_forward.h` | CURRENT | [PROJECTION_SOURCE_CONTRACT.md](PROJECTION_SOURCE_CONTRACT.md) |
| — | `include/zcsr/generated/camera_2d_projection.h` | CURRENT | [PROJECTION_SOURCE_CONTRACT.md](PROJECTION_SOURCE_CONTRACT.md) |
| — | `include/zcsr/generated/camera_2_5d_projection.h` | CURRENT | [PROJECTION_SOURCE_CONTRACT.md](PROJECTION_SOURCE_CONTRACT.md) |

### Headers without a free function

- `include/zcsr/version.h` — Version macros only.
- `include/zcsr/platform_predicates.h` — Platform/compiler predicate macros only; no free function.
- `include/zcsr/texture.h` — Type: `zcsr_texture_color_space`; no free function.
- `include/zcsr/color.h` — Types: `zcsr_color_mode`, `zcsr_color_transform`; no free function.
- `include/zcsr/linear_space.h` — Include aggregator; no declarations of its own.
- `include/zcsr/ui_types.h` — UI opaque types, result code and enums; no free function.
- `include/zcsr/generated/camera_2d_projection.h` — GLSL projection macro product; see `docs/PROJECTION_SOURCE_CONTRACT.md`.
- `include/zcsr/generated/camera_2_5d_projection.h` — GLSL projection macro product; see `docs/PROJECTION_SOURCE_CONTRACT.md`.
