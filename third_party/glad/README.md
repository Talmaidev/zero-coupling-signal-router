# glad — in-tree minimal GL loader

**Status: zcsr-maintained, not an upstream glad drop.**

This directory is a deliberately small OpenGL 3.3 Core loader surface. It uses
the glad-style `glad_gl*` function-pointer naming and a single
header/source boundary, but it is maintained in this repository and contains
only the entry points the renderer uses. It is not the generated upstream glad
distribution.

## Evidence / history

- Introduced with the Linux OpenGL backend (`f3b74a7`, 2026-05-25).
- Rewritten when the inherited light2d baseline was sealed (`cc8a888`,
  2026-10-26): `glad.c` changed 261 insertions / 117 deletions in that commit.
- Eight commits touch this directory; none imports an upstream glad release or
  a generated `glad.zip`.
- `glad.c` is about 7.9 KB and defines only the loader subset used by
  `modules/glrender`.
- No upstream MIT license text, Khronos copyright notice, or glad version
  manifest is present in this directory.

## License / provenance

The directory is part of the zcsr source tree and is covered by the repository
license (`AGPL-3.0`, root `LICENSE`) to the extent it is original work. It is
**not** represented as an upstream vendored dependency and must not be added to
a vendored checksum manifest as if it were an unmodified glad drop.

If any portion is later identified as copied or derived from the upstream glad
project, add its MIT notice and a precise provenance note before redistribution;
do not silently rely on the `third_party/` directory name as a license label.

## Audit boundary

Because this is zcsr-maintained code, a blanket "exclude everything under
`third_party/`" audit rule must not be used for this directory. Its platform
`#if` blocks are a loader/platform boundary. The current preprocessor scanner
starts at `modules/`, so this top-level directory is outside its scan; if the
scan scope is widened, `glad` must be recorded as an explicit loader exception
and its ownership kept visible.
