#ifndef ZCSR_GLRENDER_LAYOUT_H
#define ZCSR_GLRENDER_LAYOUT_H
/* glrender_layout.h — the single place that resolves the compile-time
 * instance-layout axis into capabilities.
 *
 * ZCSR_INSTANCE_LAYOUT is an assembly-time choice (render_tier.h). No other
 * glrender translation unit compares it to ZCSR_LAYOUT_* directly; they use
 * the semantic flags and stride/attribute table selected here. Switching the
 * axis changes this mapping, not the VAO/upload/cull/draw source files; those
 * functions still contain compile-time branches on the semantic flags. */

#include "zcsr/render_tier.h"

#if ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT
#  define ZCSR_LAYOUT_IS_COMPACT 1
#  define ZCSR_LAYOUT_IS_POS_UV 0
#  define ZCSR_LAYOUT_HAS_PLAIN 0
#  define ZCSR_LAYOUT_HAS_GENERIC_ENTRY 0
#  define ZCSR_LAYOUT_USES_PACKED_ATTR 1
#  define ZCSR_GL_LAYOUT_STRIDE ZCSR_INSTANCE_STRIDE_COMPACT
#  define ZCSR_GL_LAYOUT_ATTRS zcsr_compact_attrs
#  define ZCSR_GL_LAYOUT_ATTR_COUNT ZCSR_COMPACT_ATTR_COUNT
#elif ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_POS_UV
#  define ZCSR_LAYOUT_IS_COMPACT 0
#  define ZCSR_LAYOUT_IS_POS_UV 1
#  define ZCSR_LAYOUT_HAS_PLAIN 1
#  define ZCSR_LAYOUT_HAS_GENERIC_ENTRY 1
#  define ZCSR_LAYOUT_USES_PACKED_ATTR 0
#  define ZCSR_GL_LAYOUT_STRIDE ZCSR_INSTANCE_STRIDE_POS_UV
#  define ZCSR_GL_LAYOUT_ATTRS zcsr_pos_uv_attrs
#  define ZCSR_GL_LAYOUT_ATTR_COUNT ZCSR_POS_UV_ATTR_COUNT
#else
#  define ZCSR_LAYOUT_IS_COMPACT 0
#  define ZCSR_LAYOUT_IS_POS_UV 0
#  define ZCSR_LAYOUT_HAS_PLAIN 1
#  define ZCSR_LAYOUT_HAS_GENERIC_ENTRY 1
#  define ZCSR_LAYOUT_USES_PACKED_ATTR 0
#  define ZCSR_GL_LAYOUT_STRIDE ZCSR_INSTANCE_STRIDE_FULL
#  define ZCSR_GL_LAYOUT_ATTRS zcsr_full_attrs
#  define ZCSR_GL_LAYOUT_ATTR_COUNT ZCSR_FULL_ATTR_COUNT
#endif

#endif /* ZCSR_GLRENDER_LAYOUT_H */
