# Tier Option Contract

## Purpose

The instanced renderer resolves three compile-time axes through CMake cache
strings and source `#ifndef` defaults. This contract fixes the legal value
tables, the layout-tier link-boundary symbol pair, and what the guards below
check. It describes assembly-time choices; there is no per-frame runtime tier
table.

## Axes and legal values

| Axis | Legal values | Notes |
|---|---|---|
| `ZCSR_INSTANCE_LAYOUT` | `full`, `pos_uv`, `compact` | Record layout tier; see `include/zcsr/render_tier.h`. |
| `ZCSR_SORT_TIER` | `key`, `none`, `full` | Sort pipeline stage tier. |
| `ZCSR_INST_PERSISTENT_RING` | `0`, `1` | Boolean root CMake option, default `OFF`, emitted as a global compile definition. `render_tier.h` / `glrender_internal.h` keep an `#ifndef` default for TUs assembled outside this build. |

An out-of-enum value must not silently fall back to the default tier.

## Layout link boundary

The two instance entry chains are compiled by layout tier:

- `full` and `pos_uv` compile the generic chain. `zcsr_gl_draw_instances` is
  present; `zcsr_gl_draw_instances_compact` is absent.
- `compact` compiles the reverse. `zcsr_gl_draw_instances_compact` is present;
  `zcsr_gl_draw_instances` is absent.

A caller that needs an entry the active tier did not compile fails at link
time; there is no runtime stub for the missing entry.

The boundary check derives its absent/present pair from the resolved layout.
If the layout variable is unresolved or carries a value outside the legal
table, the check must not register a vacuous direction; configure fails
explicitly instead.

## Guards

- `glrender_tier_absence` (MSVC, dumpbin): reads the `zcsr_glrender` symbol
  table and asserts both directions — the absent entry is not defined, and the
  present entry is defined so the scan cannot be vacuous. The pair follows the
  resolved layout as above.
- `tier_option_contract` (pure CMake, every platform): holds the legal tables,
  re-derives the layout pair for every legal value, rejects unknown or
  malformed inputs, and audits the root `CMakeLists.txt` cache and `STRINGS`
  declarations for drift.

## Validation boundary

End-to-end rejection — an out-of-enum configure value aborting with
`FATAL_ERROR` instead of defaulting — is enforced by the root `CMakeLists.txt`
validation. The `tier_option_contract` gate does not nest a configure against
the current root: out-of-enum values still default silently there, so a nested
negative configure would fail for the wrong reason. At the parsing layer it
covers the resolver direction table, rejection of unknown test-side inputs, and
enumeration-declaration drift. Once the root rejection lands, the negative
configure path can be exercised end to end.

## Test fixture tier isolation

- `glrender` (`test_glrender.c`): the NULL-safety, CPU sort, L2D target,
  scene-submit, color-pipeline, and texture-meta contracts run on every layout.
  The hue-remap / ramp / glow / chroma / emissive stages operate on instances
  that carry recolor, mode, and rotation fields the `pos_uv` and `compact`
  records do not retain; that block is compiled out on those layouts and prints
  a visible `SKIP` instead of failing a draw. Assertions inside the block are
  unchanged when it does compile.
- `compact_pixel`: compact uses the 36 B compact entry; `pos_uv` uses the
  40 B plain entry (rotation/alpha only, no tint/mode/recolor); `full` uses the
  168 B generic entry. The rotated/mode fixture is therefore only meaningful on
  the record layout that retains those fields.
- `instance_alpha_sort`: the null-renderer entry check is split by layout —
  compact exercises the compact entry, the other layouts exercise the generic
  entry.

## Baseline assembly note

On the current root, each axis is exhaustive: `pos_uv` resolves to `ZCSR_LAYOUT_POS_UV(1)`, `full` to `FULL(0)`, and `compact` to `COMPACT(2)`; an unknown value aborts configure instead of falling back. `ZCSR_INST_PERSISTENT_RING` is a root boolean option wired to the global compile definition, with the source guard retained as the out-of-build fallback.
