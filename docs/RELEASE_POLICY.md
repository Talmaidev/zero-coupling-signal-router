# Release Policy (internal test tree)

This tree is an internal test tree, not a product release.

- Product version: `1.0.0` (`include/zcsr/version.h`); the version pin is
  fixed in this tree as an internal version, not a published release.
- The logging contract revision 1 is internal-only: it is not part of the
  1.0.0 product version pin and must not be described as released.
- No release tag or GitHub release is currently created. The `main` branch is
  the canonical source; the release repository records current `main`
  snapshots only.
- A future release boundary is a separate, later decision; this tree's
  contract covers only the pinned version and the internal-only revision
  relationship above.
