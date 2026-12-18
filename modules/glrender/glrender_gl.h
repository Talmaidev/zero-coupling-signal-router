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
#include <stddef.h>
#include <stdint.h>

#include "glad/glad.h"

/* GL 3.2 / GLES 3.0 sync types absent from the minimal GL 1.1 headers on
 * Windows (and some Linux GL headers). Platform core headers define these on
 * macOS/Android; only fill them in when the base header did not. */
#if !defined(GL_VERSION_3_2) && !defined(GL_ES_VERSION_3_0)
typedef struct __GLsync* GLsync;
typedef uint64_t GLuint64;
#endif
#ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117u
#endif
#ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#define GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001u
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED 0x911Au
#endif
#ifndef GL_TIMEOUT_EXPIRED
#define GL_TIMEOUT_EXPIRED 0x911Bu
#endif
#ifndef GL_CONDITION_SATISFIED
#define GL_CONDITION_SATISFIED 0x911Cu
#endif
#ifndef GL_WAIT_FAILED
#define GL_WAIT_FAILED 0x911Du
#endif
#ifndef GL_TIMEOUT_IGNORED
#define GL_TIMEOUT_IGNORED 0xFFFFFFFFFFFFFFFFull
#endif

/* Depth-attachment constant absent from the minimal GL 1.1 header on Windows.
 * Kept here with a module-private name, not in vendored glad, so the loader
 * surface stays untouched. */
#define ZCSR_GL_DEPTH_ATTACHMENT 0x8D00

/* Module-private creation-phase error classification. Matched by numeric value,
 * never gated on a platform header defining GL_CONTEXT_LOST. */
#define ZCSR_GL_CONTEXT_LOST 0x0507u
#define ZCSR_GL_ERROR_DRAIN_MAX 16u

typedef struct zcsr_gl_error_report {
    bool any;
    bool out_of_memory;
    bool context_lost;
    bool drain_exhausted;
} zcsr_gl_error_report;

/* Platform resolver ABI. Each platform leaf implements exactly one
 * zcsr_gl_resolve(); GL entry addresses are function pointers and never pass
 * through object/void* copies. */
typedef void (GLAPIENTRY *zcsr_gl_proc)(void);
zcsr_gl_proc zcsr_gl_resolve(const char* name);

/* Bounded creation/teardown error drain (implemented in glrender_core.c). */
zcsr_gl_error_report zcsr_gl_drain_errors(const char* phase);

/* Module-local type/slot surface for the persistent ring and sync operations.
 * These are not public API and never live in a global GL function table. */
typedef void*     (GLAPIENTRY *zcsr_pfn_map_buffer_range)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
typedef void      (GLAPIENTRY *zcsr_pfn_buffer_storage)(GLenum, GLsizeiptr, const void*, GLbitfield);
typedef GLboolean (GLAPIENTRY *zcsr_pfn_unmap_buffer)(GLenum);
typedef void      (GLAPIENTRY *zcsr_pfn_vertex_attrib_i_pointer)(GLuint, GLint, GLenum, GLsizei, const void*);
typedef void      (GLAPIENTRY *zcsr_pfn_uniform_matrix4fv)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef GLsync    (GLAPIENTRY *zcsr_pfn_fence_sync)(GLenum, GLbitfield);
typedef GLenum    (GLAPIENTRY *zcsr_pfn_client_wait_sync)(GLsync, GLbitfield, GLuint64);
typedef void      (GLAPIENTRY *zcsr_pfn_delete_sync)(GLsync);

/* GL 4.5 / GL_ARB_clip_control entry. Resolved only when the context advertises
 * core 4.5 or the extension; the stored pointer is never invoked when NULL. */
typedef void (GLAPIENTRY *zcsr_pfn_clip_control)(GLenum origin, GLenum depth);

#ifndef GL_LOWER_LEFT
#define GL_LOWER_LEFT 0x8CA1u
#endif
#ifndef GL_UPPER_LEFT
#define GL_UPPER_LEFT 0x8CA2u
#endif
#ifndef GL_NEGATIVE_ONE_TO_ONE
#define GL_NEGATIVE_ONE_TO_ONE 0x935Eu
#endif
#ifndef GL_ZERO_TO_ONE
#define GL_ZERO_TO_ONE 0x935Fu
#endif
#ifndef GL_CLIP_ORIGIN
#define GL_CLIP_ORIGIN 0x935Cu
#endif
#ifndef GL_CLIP_DEPTH_MODE
#define GL_CLIP_DEPTH_MODE 0x935Du
#endif

/* Depth-range / clear-depth platform split: desktop GL uses double-valued
 * glDepthRange/glClearDepth; GLES 3.0 uses the float-valued glDepthRangef/
 * glClearDepthf. The desktop names must never appear in the GLES branch. */
#if ZCSR_PLATFORM_IS_ANDROID
static inline void zcsr_gl_depth_range(float near_z, float far_z) {
    glDepthRangef(near_z, far_z);
}
static inline void zcsr_gl_clear_depth(float depth) {
    glClearDepthf(depth);
}
#else
static inline void zcsr_gl_depth_range(float near_z, float far_z) {
    glDepthRange((GLdouble)near_z, (GLdouble)far_z);
}
static inline void zcsr_gl_clear_depth(float depth) {
    glClearDepth((GLdouble)depth);
}
#endif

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
/* GLES EXT_buffer_storage spellings; values match the core/ARB enums. */
#ifndef GL_MAP_PERSISTENT_BIT_EXT
#define GL_MAP_PERSISTENT_BIT_EXT 0x0040u
#endif
#ifndef GL_MAP_COHERENT_BIT_EXT
#define GL_MAP_COHERENT_BIT_EXT 0x0080u
#endif
#ifndef GL_DYNAMIC_STORAGE_BIT_EXT
#define GL_DYNAMIC_STORAGE_BIT_EXT 0x0100u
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
