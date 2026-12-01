# ZCSR Logging Contract (revision 1)

Status: CURRENT. The implementation lives in `modules/core/log/`; the public
surface is `include/zcsr/log.h`. The old `modules/core/log.c` is retired.

This document owns one axis: what a caller may rely on when it logs. It does
not describe implementation mechanics beyond what is needed to use the API
correctly.

## 1. One API, four compile-time tiers

The API is identical in every tier. Only the backend translation unit changes.

| tier | name | worker | queue | caller cost | intended use |
|---|---|---|---|---|---|
| 0 | `inert` | none | none | zero: macros expand to `(void)0` at compile level 6 | freestanding / proof build |
| 1 | `sync` | none | none | formatting + all sinks on the caller thread | production default; deterministic caller-side delivery |
| 2 | `mutex` | one | bounded ring under a mutex | formatting; short lock on enqueue | threaded targets with C17 atomics; mutex ring |
| 3 | `async` | one | bounded lock-free MPSC ring | formatting; no queue lock | opt-in when threads + atomics exist |

`auto` is the repository default and resolves to 1 (`sync`) when C17 atomics
are available, otherwise to 0 (`inert`): no worker, no queue, no drop,
caller-side dispatch. Tiers 1/2/3 require C17 atomics for the crash ring, tag
seqlock and backend accounting; an explicit active tier without atomics is a
configure error, not a silent downgrade. Tiers 2 and 3 additionally require
threads. `ZCSR_LOG_FORCE_MINIMAL=ON` resolves to 0 and defines
`ZCSR_LOG_COMPILE_LEVEL=6` for the whole build.

Tier 0 is a proof target: the engine, all modules and the public headers must
compile with every `ZCSR_LOG_*` call site removed. Direct calls to
`zcsr_log_write`/`zcsr_log_event` return `ZCSR_LOG_STATUS_DISABLED`.

Hard boundary: tier 0 strips the *macros*, not the public symbols. A direct
`zcsr_log_write` or `zcsr_log_event` call remains a real external function
call with an inert body; it is not zero-cost. Hot paths and optional
diagnostics must use the `ZCSR_LOG_*` macros, which expand to `(void)0` at
compile level 6. Do not describe tier 0 as "no logging call remains" unless
the call sites are macro call sites.

## 2. Frozen values and limits

- Levels: `TRACE=0`, `DEBUG=1`, `INFO=2`, `WARN=3`, `ERROR=4`, `FATAL=5`.
- Field types: `I64=0`, `U64=1`, `F64=2`, `STR=3`, `BOOL=4`, `PTR=5`.
- Message text: at most `ZCSR_LOG_MESSAGE_MAX` (511) bytes, excluding NUL.
- Tag: at most `ZCSR_LOG_TAG_MAX` (31) bytes, excluding NUL.
- Crash ring: `ZCSR_LOG_CRASH_SLOTS` (64) records, 255 text bytes each.
- Default queue: 1024 entries; build maximum 2048; capacity is rounded up to a
  power of two and clamped.
- The extensible public structs (`zcsr_log_record`, `zcsr_log_config`,
  `zcsr_log_sink`) start with `struct_size`. A revision may append fields; it
  may not reorder or reinterpret the frozen fields. `zcsr_log_field` is a
  fixed value type with a frozen field-type/layout set.

`FATAL` is a severity label. It never aborts, traps or terminates the process.
`ZCSR_PANIC` is the separate aborting macro in `diagnostics.h`.

## 3. Status and filtering

`zcsr_log_write` and `zcsr_log_event` return one of:

- `ACCEPTED`: the record passed the filter and was handed to the tier backend.
  In tiers 2/3 this means queued, not yet written to a sink.
- `FILTERED`: level or tag threshold rejected it before formatting.
- `DROPPED`: the queue was full and the configured policy dropped it.
- `DISABLED`: tier 0, or the backend is stopped or shutting down.
- `INVALID`: a null format string, a level outside 0..5, or an invalid event
  field/key.

Filtering is `level >= threshold`, with per-tag exact-match overrides. A tag
override replaces the global threshold for that tag; it does not combine with
it. `zcsr_log_enabled` uses the same rule and performs no formatting.

## 4. Ordering, flush and counters

- Tier 1 preserves program order on the calling thread.
- Tiers 2/3 have one worker and one FIFO queue. Records from one producer are
  dispatched in production order. Interleaving between producers follows queue
  claim order, not wall-clock order.
- `zcsr_log_flush(timeout_ms)` waits until the queue and the current dispatch
  are empty, then flushes every sink. It returns after the timeout even if
  records remain. `timeout_ms == 0` is a non-blocking sink flush and does not
  wait for an in-flight dispatch. In tier 1 it flushes sinks inline.
- `zcsr_log_flush` called from a sink callback or from the worker returns
  immediately; waiting for itself would deadlock.
- `zcsr_log_written()` counts records handed to sinks. `zcsr_log_dropped()`
  counts queue-full drops. After a successful full flush,
  `written + dropped == accepted` for ordinary records submitted in that
  interval. A record re-emitted from a sink callback is accepted but is not
  counted in `written`.
- `zcsr_log_now_ns()` is monotonic within one process lifetime; its origin is
  unspecified. Tier 0 returns 0.

There is no promise that a record reaches a sink before the process exits
unless `zcsr_log_flush` or `zcsr_log_shutdown` was called. `shutdown` drains
what the tier can drain; tier 3 first stops new submissions, waits for in-flight
producer calls, then drains the ring before stopping the worker. A shutdown
called from a sink callback or from the worker itself only requests the stop
and returns; the owner of the worker must finish the shutdown.

## 5. Sinks

A sink is a copied struct:

```c
typedef struct zcsr_log_sink {
    uint32_t                struct_size;
    const char*             name;   /* unique, <= 31 bytes */
    zcsr_log_sink_write_fn  write;  /* required */
    zcsr_log_sink_flush_fn  flush;  /* optional */
    void*                   user;
} zcsr_log_sink;
```

Rules:

- `zcsr_log_sink_add` copies the struct. The caller may let the struct go out
  of scope, but `name` and `user` must stay valid until removal.
- Sink callbacks run on the calling thread in tier 1 and on the single worker
  in tiers 2/3. The same sink is never invoked concurrently by the log system.
- `"stderr"` and `"file"` are reserved for the built-in sinks; the public
  `zcsr_log_sink_add` rejects them.
- `zcsr_log_sink_remove` does not wait for an in-flight callback. The caller
  owns `user`; free it only after a flush or a shutdown that can no longer
  reach that sink.
- A sink callback must not call `zcsr_log_shutdown`. It may call
  `zcsr_log_flush` (returns immediately) and it may call `zcsr_log_write`.
- A record is valid only for the duration of the callback. Copy anything that
  must outlive it.

### Reentrancy

A message emitted from inside a sink callback does not re-enter the sink
registry. It is formatted and written directly to the OS stderr channel, so
the callback cannot recurse into itself. It still increments the crash ring if
that ring is enabled. This rule is identical in tiers 1/2/3.

## 6. Default and file sinks

The log system installs a `"stderr"` sink by default. On Windows it uses
`WriteConsoleW` when stderr is a console and `WriteFile` otherwise, and mirrors
the line to `OutputDebugStringA` when a debugger is attached. On Android it
uses logcat; on Apple it uses `os_log`; elsewhere it uses `write(2)`.

`zcsr_log_file_open(path, max_bytes, backups)` adds a rotating UTF-8 file sink.
It is additive: the stderr sink and user sinks continue to receive records.
`max_bytes` 0 selects 1 MiB; values below 4096 are rejected. `backups` 0
selects 5; explicit values are 1..16. Opening while a sink is active swaps the
handle after the new file is ready. A write/rotation failure disables the file
sink; `zcsr_log_file_open` re-enables it.

## 7. Crash path

`zcsr_log_crash_open(path)` pre-opens an append handle and enables the last-64
record ring. Normal records are pushed synchronously at the call site, before
they enter the queue, so a crash does not lose the last messages that reached
the API.

`zcsr_log_crash_write(tag, text)` writes one raw line with no heap, no locks,
no stdio and no `vsnprintf`. It is intended for a host-installed signal
handler. `zcsr_log_crash_flush()` writes the ring in chronological order and
syncs the file. The engine never installs a signal handler.

## 8. Thresholds and configuration

`zcsr_log_config_init` and `zcsr_log_sink_init` are the only supported
initializers; they set `struct_size` correctly and set the default level to
`INFO` in every build configuration. `zcsr_log_init(NULL)` uses the compile
defaults. A first log call lazily installs the defaults; after shutdown the
lazy path is closed and a new explicit init is required. A later explicit
`zcsr_log_init` may replace that lazy configuration once. After an explicit
init, another `zcsr_log_init` is a no-op until `zcsr_log_shutdown`.

`ZCSR_LOG_COMPILE_LEVEL` is 0..6. Values 0..5 remove call sites below the
threshold; 6 removes every public logging call macro, including the
rate-limited `ZCSR_LOG_ONCE/FIRST_N/EVERY_N/EVERY_MS` forms. It does not change
the runtime filter and it does not affect direct `zcsr_log_write` calls.

Tag thresholds are a fixed table of 32 entries. A new tag consumes a free slot;
when the table is full, adding a new tag fails (`false`). Updating an existing
tag always succeeds. `zcsr_log_reset_tag_levels` clears all overrides.

## 9. Concurrency and fork

- Initialization (`zcsr_log_init`) and level/tag configuration are intended
  for the main thread and must not run concurrently with logging. `shutdown`
  is different: it may run while producers are still calling `zcsr_log_write`;
  it stops new submissions, waits for in-flight producer calls, drains the
  queue and only then tears down sinks. Sinks must not be removed or freed
  concurrently with a producer that is still using them. Logging itself is
  thread-safe in tiers 2/3. File/crash open/close stay lifecycle operations.
- Tier 1 is documented as single-threaded for configuration and logging. It
  has no worker and no queue.
- Tier 3 does not wait for queue capacity with the default `DROP_NEWEST`
  policy. It still takes a short internal mutex when publishing the first
  pending record (to wake the worker); this is not a hard-real-time
  guarantee. Formatting happens on the caller thread. `BLOCK` is for
  diagnostic builds only.
- Fork is not supported after the log system has started. Call
  `zcsr_log_shutdown()` before `fork()` and `zcsr_log_init()` in the child.
  The backend deliberately does not install `pthread_atfork` handlers: a
  half-reset queue is worse than an explicit lifecycle rule.

## 10. Build and test obligations

Every tier must build and pass the log contract tests:

```
cmake -S . -B <out>                          # auto => tier 1
cmake -S . -B <out> -DZCSR_LOG_MODE=3
cmake -S . -B <out> -DZCSR_LOG_MODE=2
cmake -S . -B <out> -DZCSR_LOG_MODE=1 -DZCSR_HAS_THREADS=0
cmake -S . -B <out> -DZCSR_LOG_FORCE_MINIMAL=ON
```

The suite includes `log`, `log_tiers`, `log_async`, `log_file`, `log_crash`,
`log_event`, `log_fuzz`, `log_default`, `log_no_malloc`,
`log_platform_isolation`, `log_source_manifest`, `log_tier0_symbols`,
`c17_contract` and `header_cxx_smoke`. The opt-in Clang-only
`log_libfuzzer` target runs the real libFuzzer harness. `log_source_manifest`
compares the directory contents with the explicit CMake manifest;
`log_tier0_symbols` proves `zcsr_log_write` is present and a backend symbol is
absent. Tier 0 must also compile every module with `ZCSR_LOG_COMPILE_LEVEL=6`;
that is the proof that no call site still depends on formatting arguments.

Measured on 2026-12-01 (MSVC 19.52, Windows 10.0.19045, Release, no
prebuilt FFmpeg/libwebp backend): the auto/tier1 configuration registered
**78 CTest entries: 69 passed, 9 skipped, 0 failed**. After the 2026-12-02
preprocessor/tier integration the same Windows host registered **80 entries:
71 passed, 9 skipped, 0 failed**; the extra two are `preprocessor_guard` and
`tier_option_contract`. The 9 skips are eight backend-missing media entries
(`image_hdr`, `image_webp`, `image_webp_anim`, `music_aac`, `music_m4a`,
`music_opus`, `video_mp4_h264`, `video_webm_vp9`) plus the hardware-dependent
`audio_switch`. Passed, skipped and failed are reported separately: a skip is
not a pass. On a host with the prebuilt media backends the skip set shrinks;
re-read the counts from `ctest -N` and `ctest` instead of reusing these numbers.
Tier 0 adds the MSVC-only `log_tier0_symbols` entry; its own pass/skip/fail
split must be measured in that build, which compiles the full tree with
compile level 6 and is not a log-only build.

On 2026-12-01, Clang 21.1.8 on Kali registered 77 tests under both
ASan+UBSan and TSan; both suites reported 70 passed, 7 skipped, 0 failed
(seven environment/hardware skips). `format_gate` passed under Clang, and
the `log_libfuzzer` smoke test passed 1000 inputs.

On the same date, Android NDK r27c with Clang 18.0.3, target arm64-v8a and
API 24, completed a clean C17 build of `zcsr_phase0`; all seven tier 1 log
translation units were compiled into the AArch64 shared library.

## 11. Non-goals for revision 1

- No runtime registration of levels, tags or transports beyond the sink API.
- No log-owned heap allocation anywhere in the log path. Formatting uses
  fixed-size stack buffers and vsnprintf on the caller thread; the crash raw
  path uses no stdio.
- No dynamic library loading, no global constructors, no stdio in the crash
  path.
- No promise of real-time safety at tier 3; it is a bounded, non-blocking
  producer path with explicit drop accounting.
- No compatibility shims for the retired API. The old names are gone on
  purpose; keeping them would preserve the parameter shapes this revision
  exists to replace.
