#include "zcsr/platform_predicates.h"
#ifndef ZCSR_GLRENDER_GL_H
#define ZCSR_GLRENDER_GL_H
/* Module-private GL surface for the GL-calling translation units of modules/glrender.
 *
 * This header is the ONLY place the vendored GL loader (and the base GL header it
 * pulls per platform) enters the module. The pure C internal contract lives in
 * glrender_internal.h and intentionally stays free of GL/OS types and headers;
 * platform-specific system headers (Win32 / EGL / GLX / Wayland / Android native)
 * remain confined to the per-platform leaf translation units.
 *
 * The zero-coupling guard (tools/check_no_cross_includes.sh) bans "../" and
 * "modules/" includes; a same-directory internal header like this one is allowed
 * and never leaves the module.
 */

#include <stdbool.h>

#include "glad/glad.h"

/* Depth-attachment constant absent from the minimal GL 1.1 header on Windows.
 * Kept here with a module-private name, not in vendored glad, so the loader
 * surface stays untouched. */
#define ZCSR_GL_DEPTH_ATTACHMENT 0x8D00

/* Persistent-mapped storage enums: the vendored loader does not carry the
 * ARB_buffer_storage symbols, so provide numeric fallbacks (core ARB values). */
#ifndef GL_MAP_WRITE_BIT
#define GL_MAP_WRITE_BIT 0x0002u
#endif
#ifndef GL_MAP_PERSISTENT_BIT
#define GL_MAP_PERSISTENT_BIT 0x0040u
#endif
#ifndef GL_MAP_COHERENT_BIT
#define GL_MAP_COHERENT_BIT 0x0080u
#endif
#ifndef GL_DYNAMIC_STORAGE_BIT
#define GL_DYNAMIC_STORAGE_BIT 0x0100u
#endif

/* GLSL version selection: GLES 3.0 on Android, GLSL 330 core everywhere else. */
#if ZCSR_PLATFORM_IS_ANDROID
#  define ZCSR_GL_GLSL_VERSION "#version 300 es\n"
#  define ZCSR_GL_GLSL_FRAGMENT_PRECISION "precision highp float;\n"
#  define ZCSR_GL_DEPTH_TEX_FORMAT 0x81A5 /* GL_DEPTH_COMPONENT16 */
#  define ZCSR_GL_DEPTH_TEX_TYPE GL_UNSIGNED_SHORT
#else
#  define ZCSR_GL_GLSL_VERSION "#version 330 core\n"
#  define ZCSR_GL_GLSL_FRAGMENT_PRECISION ""
#  define ZCSR_GL_DEPTH_TEX_FORMAT 0x81A6 /* GL_DEPTH_COMPONENT24 */
#  define ZCSR_GL_DEPTH_TEX_TYPE GL_UNSIGNED_INT
#endif

/* GLES 3.0 has no GL_FRAMEBUFFER_SRGB enable cap; sRGB conversion is implied
 * by the attachment format. Desktop GL needs the explicit state toggle. */
#if ZCSR_PLATFORM_IS_ANDROID
static inline void zcsr_gl_set_framebuffer_srgb(bool enable) {
    (void)enable;
}
#else
static inline void zcsr_gl_set_framebuffer_srgb(bool enable) {
    if (enable) {
        glEnable(GL_FRAMEBUFFER_SRGB);
    } else {
        glDisable(GL_FRAMEBUFFER_SRGB);
    }
}
#endif

#endif /* ZCSR_GLRENDER_GL_H */
