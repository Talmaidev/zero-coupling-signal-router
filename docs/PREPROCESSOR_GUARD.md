# Preprocessor Guard

## Purpose

Compile-time `#if` branches are a debt axis: they hide platform, tier, and
variant differences inside module sources. This guard makes that debt
enumerable, classifies it, and keeps it from growing silently. It audits the
source tree; it does not rewrite engine code.

## Scope and ownership boundary

- **Scanned:** `modules/**/*.c` and `modules/**/*.h`.
- **Excluded upstream ownership boundary:** actual vendored/upstream files under
  a `third_party/` or `vendored/` path segment (for example
  `modules/music/third_party/dr_flac.h`). Those sources are owned upstream;
  their conditionals are not engine debt and are not counted in the baseline.
- **Not a blanket vendored exclusion:** `third_party/glad` is a
  zcsr-maintained minimal GL loader, not an upstream drop (see
  `third_party/glad/README.md`). The scanner root is `modules/`, so top-level
  `third_party` is outside the current scan; if the scope is ever widened,
  `glad` must be treated as an explicit loader/platform exception, not as
  upstream vendored code.
- **Out of scope:** public headers under `include/` are not part of this debt
  baseline; the separate platform single-source guard still scans their
  conditional directives for raw host macros. Objective-C translation units
  (`.m`, `.mm`) are not part of the C scan.

## Directives counted

Counted: `#if`, `#ifdef`, `#ifndef`, `#elif`. Not counted: `#else`,
`#endif`.

`#ifndef` is retained because feature or availability guards written with it
are real conditional branches; only the file-inclusion guard described below
is removed.

### Header inclusion guard exclusion

A `#ifndef MACRO` / `#ifdef MACRO` opening line is treated as an inclusion
guard when MACRO follows the guard convention (upper-case identifier ending
`_H`) and either the same file defines MACRO with `#define MACRO`, or the file
carries `#pragma once`. Such a line protects the file from repeated inclusion;
it is not a business conditional branch and is excluded from the debt count.

## Categories

Each counted directive is classified from its condition text.

- **os** — host OS, toolchain, or platform-backend boundary: OS detection
  (`_WIN32`, `__APPLE__`, `__linux__`, `__ANDROID__`, ...), compiler detection
  (`_MSC_VER`, `__GNUC__`, `__clang__`, ...), the sanctioned predicate form
  (`ZCSR_PLATFORM_IS_*`, `ZCSR_COMPILER_IS_*`), platform backend selection
  (`ZCSR_LINUX_BACKEND_X11/WAYLAND`, `ZCSR_AUDIO_BACKEND_PIPEWIRE/ALSA`), and
  platform capability probes (XRandR, evdev/X11 event codes, clock feature
  macros).
- **tier** — render / codec / compile-time configuration tier: instance
  layout, color and sort tiers, log tier, engine compile knobs, codec
  availability macros (`ZCSR_HAVE_LIBWEBP`, `ZCSR_HAVE_FFMPEG`, ...), and
  GL/EGL extension probes.
- **variant** — everything else: debug/validation knobs, compiler-helper
  fallbacks, and local feature variants that match neither family.

Precedence: a mixed condition inherits the most platform-bound family it
references — os first, then tier, then variant. The classification triages
debt; it is not a semantic proof of what the branch selects.

The baseline record carries a **file-level** category in addition to the
per-directive category above. When one file contains directives from more than
one of `os` / `tier` / `variant`, its record category is `mixed`; this is a
file grouping label, not a fourth directive category.

## Single-source ownership

Host platform and compiler macros are tested only in
`include/zcsr/platform_predicates.h`. The `platform_single_source_guard`
CTest scans conditional directives in `include/` and `modules/`, ignores
prose in comments, and rejects raw host macros (`_WIN32`, `__APPLE__`,
`__linux__`, `__ANDROID__`, `_MSC_VER`, `__GNUC__`, `__clang__`, and similar)
everywhere else. It is a semantic boundary, not an extension allowlist, and
it keeps exactly one header as the owner instead of adding a second exception
list.

## Baseline snapshot

The committed snapshot (`tests/preprocessor_baseline.txt`) is an upper bound.
Each record line has the form:

```
record: <relative-path>|<category>|<count>|<comma-separated line numbers>
```

Paths are repository-relative with forward slashes; the snapshot holds no
machine-specific absolute path.

Verify fails when:

- a scanned file carries directives absent from the baseline (new debt must be
  triaged and recorded deliberately);
- a baseline file disappears (removed debt requires an explicit baseline
  refresh so the snapshot cannot silently rot);
- a file's category differs from its baseline category;
- a file's directive count exceeds its baseline count.

Recorded line numbers are traceability only; a line-number shift caused by an
edit does not fail the gate.

## Refreshing the baseline

After a reviewed change that removes or deliberately triages preprocessor
branches, regenerate the snapshot through the runner:

```sh
pwsh -NoProfile -File tools/check_preprocessor_guard.ps1 -SourceDir <repo-root> -WriteBaseline
```

Run the test suite and commit the refreshed snapshot together with the source
change. A count increase that is not paired with a reviewed reason fails the
gate.

## Relationship to other gates

`repo_hygiene` keeps build products out of the source tree;
`log_platform_isolation` keeps OS headers out of neutral log units;
`platform_single_source_guard` keeps host macro tests in one header. This
guard bounds the preprocessor branch axis and complements them without
restating their rules. The scanner lives at
`tools/check_preprocessor_guard.ps1`; the CTest entry `preprocessor_guard`
invokes it through `tests/check_preprocessor_guard.cmake`.

The runner requires PowerShell, so non-Windows CTest currently skips this gate;
the Windows CI/gate job is the enforcement point. A future cross-platform runner
must preserve the same baseline format and exit codes before the Linux skip can
be removed.
