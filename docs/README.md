# Documentation

This page is the single documentation directory for the engine. Each contract
document owns one axis and does not restate the others; the public headers and
this tree are authoritative. This index lists the current tree only; archived
material lives in `archive/` and does not describe the current implementation.

The documentation splits into three axes: `API_REFERENCE.md` indexes public
functions and their parameters/returns; module manuals keep their own math,
physics and discrete technical classifications and evidence states; and
`ARCHITECTURE.md` owns the system boundary, the out-of-contract scope table and
component relations.

## Architecture and ownership

- [ARCHITECTURE](ARCHITECTURE.md) — zero-heap policy target, zero-coupling, system boundary and out-of-contract scope table, component relations, and platform/audio/input backend and thread model.
- [DECISIONS](DECISIONS.md) — definitions of the `Ruling N` tags referenced in zcsr_glrender comments.
- [ADMISSION_CONTRACT](ADMISSION_CONTRACT.md) — `func_id` ABI, compile-time registry, how external implementations are compiled in, L1/L2/L3 and tool ownership; the registry header/table and the admission runner are not in this tree.
- [DEVIATIONS](DEVIATIONS.md) — known syntax and ABI deviations.
- [RELEASE_POLICY](RELEASE_POLICY.md) — internal test-tree version pin contract.
- [PREPROCESSOR_GUARD](PREPROCESSOR_GUARD.md) — compile-time `#if` baseline guard and debt classification.
- [PLATFORM_VERIFICATION](PLATFORM_VERIFICATION.md) — per-platform build/run verification matrix; real-Mac GUI acceptance and missing-dependency skip notes.

## Rendering, spaces and cameras

- [SPACE_CONTRACT](SPACE_CONTRACT.md) — projection-space classification, bundle fields, implementation state and fail-closed rules.
- [RENDER2D_CONTRACT](RENDER2D_CONTRACT.md) — default 2.5D render pipeline: coordinates, color space, G-buffer and frozen entries.
- [GL_BACKEND_CONTRACT](GL_BACKEND_CONTRACT.md) — zcsr_glrender backend: entry layering, ABI, platform address resolution, persistent instance ring, six-domain state cache and deployment baseline.
- [LINEAR_SPACE_ARCHITECTURE](LINEAR_SPACE_ARCHITECTURE.md) — linear space and the four closed render environments: identities, shadow/palette/light and formula boundaries.
- [CAMERA_ARCHITECTURE](CAMERA_ARCHITECTURE.md) — four strong-typed cameras ownership map, projection identities, 2.5D bridge, capacity vs projection and environment × backend stack.
- [CAMERA_MATH_MODEL](CAMERA_MATH_MODEL.md) — coordinate conventions, projection identities, restricted bridging, clipping/depth, unprojection/picking and acceptance values.
- [PROJECTION_SOURCE_CONTRACT](PROJECTION_SOURCE_CONTRACT.md) — where the 2D/2.5D projection formulas live: per-camera source JSON, generated products and their guards.
- [COLOR_LIGHT_SHADOW_CONTRACT](COLOR_LIGHT_SHADOW_CONTRACT.md) — cross-module color / light / shadow contract.
- [LIGHT2D_MATH_MODEL](LIGHT2D_MATH_MODEL.md) — zcsr_light2d math and design baseline.
- [LIGHT2D_INTEGRATION](LIGHT2D_INTEGRATION.md) — zcsr_light2d integration layer and implementation contract.
- [LIGHT2D_PIPELINE_MAP](LIGHT2D_PIPELINE_MAP.md) — zcsr_light2d pipeline structure, file responsibilities and boundaries.
- [TIER_OPTION_CONTRACT](TIER_OPTION_CONTRACT.md) — layout / sort / persistent-ring compile-time axis legal value tables and guards.
- [DETERMINISM](DETERMINISM.md) — time ownership, frame-hash domains, headless corpus scope and cross-platform comparison tiers; replay, hash and corpus status.

## Memory, logging and media

- [MEMORY_OWNERSHIP](MEMORY_OWNERSHIP.md) — normative allocation/release table for public APIs; known violations.
- [LOGGING_CONTRACT](LOGGING_CONTRACT.md) — logging API revision, worker/queue and shutdown contract.
- [MEDIA_T0_SPEC](MEDIA_T0_SPEC.md) — frozen media T0 contract: format tiers, enums, assertion criteria, dependency probing, decoder/seek boundaries, and retained legacy scope.

## API and tests

- [API_REFERENCE](API_REFERENCE.md) — public function index with parameters/returns, ownership and error-convention pointers; public headers are the authoritative signature source.
- [TESTING](TESTING.md) — test layering, build layout, reproduction commands, sanitizer/fuzz opt-in presets and gate criteria.

## Repository files and tools

- [`../CHANGES.txt`](../CHANGES.txt) — internal revision history.
- [`../third_party/README.md`](../third_party/README.md) — third-party and optional dependency ownership, provenance and license notes.
- [`../tools/heap_audit.ps1`](../tools/heap_audit.ps1) / [`../tools/heap_audit.sh`](../tools/heap_audit.sh) — heap-policy audit scripts.
- [`../tools/gen_camera_projection.py`](../tools/gen_camera_projection.py) — projection-table generator source product.
- [`../tools/collect_macos_logs.sh`](../tools/collect_macos_logs.sh) / [`../tools/test_all_macos.sh`](../tools/test_all_macos.sh) — macOS log collection and full test script.
- Build-option navigation: Box2D, the `zcsr_benchmark` benchmark target, fuzzers, sanitizer/TSAN and format-gate options are listed in the README build-option table; opt-in preset commands are in [TESTING](TESTING.md).

## Archive

`archive/` keeps historical architecture and API notes. It is retained for
context only; an archived statement is not a current implementation contract.

- [API_REFERENCE_2026-10-19](archive/API_REFERENCE_2026-10-19.md) — archived API reference snapshot.
- [BOX2D_INTEGRATION](archive/BOX2D_INTEGRATION.md) — archived optional Box2D v3.1.1 integration note.
- [ENGINE_EXTENSION](archive/ENGINE_EXTENSION.md) — archived engine extension / game-usable core boundary note.
- [GAME_CORE](archive/GAME_CORE.md) — archived classic 2D game-core Phase 0 contract note.
- [MACOS](archive/MACOS.md) — archived macOS Cocoa support note.
- [UI_RUNTIME_ARCHITECTURE_retired](archive/UI_RUNTIME_ARCHITECTURE_retired.md) — retired UI runtime four-layer architecture.
- [ZCSR_PRIMITIVE_API_MAP_retired](archive/ZCSR_PRIMITIVE_API_MAP_retired.md) — retired primitive API map.
- [ZCSR_RECEIVER_EMITTER_MAP_retired](archive/ZCSR_RECEIVER_EMITTER_MAP_retired.md) — retired receiver/emitter map.
