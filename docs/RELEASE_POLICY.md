# Release Policy (internal test tree)

This tree is an internal test tree. It is not a product release.

- Product version: `1.0.0` in `include/zcsr/version.h`. Do not bump it.
- Do not create a git tag.
- Do not re-cut `zcsr-release`; its five repository pins remain at v1.0.0.
- The logging contract revision 1 is internal-only. It is not part of the
  v1.0.0 release pin and may not be described as released.
- Before any future release, the owner must approve a version boundary and the
  release checklist; neither has happened.

Any command, script, or workflow that creates a tag or publishes a package is
out of scope for this tree until that approval is recorded.
