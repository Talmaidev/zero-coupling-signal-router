#ifndef ZCSR_GL_AUDIT_DIAG_H
#define ZCSR_GL_AUDIT_DIAG_H

/* Shared audit diagnostics helpers for the GL 3D acceptance tests.
 *
 * These helpers are compiled only into the audit test executables. They read
 * the live GL context through the public loader and existing GL interface and
 * record the fixed depth baseline (Normal-Z, clip [-1,1], LOWER_LEFT, range
 * [0,1], clear depth 1.0, GL_LESS, depth write TRUE). No production code
 * depends on this header.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#include "glad/glad.h"
#include "zcsr/gl_render.h"

#ifndef GL_DEPTH_RANGE
#define GL_DEPTH_RANGE 0x0B70u
#endif
#ifndef GL_DEPTH_CLEAR_VALUE
#define GL_DEPTH_CLEAR_VALUE 0x0B73u
#endif
#ifndef GL_DEPTH_FUNC
#define GL_DEPTH_FUNC 0x0B74u
#endif
#ifndef GL_DEPTH_WRITEMASK
#define GL_DEPTH_WRITEMASK 0x0B75u
#endif
#ifndef GL_DEPTH_TEST
#define GL_DEPTH_TEST 0x0B71u
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8Cu
#endif
#ifndef GL_LESS
#define GL_LESS 0x0201u
#endif
#ifndef GL_TRUE
#define GL_TRUE 1u
#endif
#ifndef GL_FALSE
#define GL_FALSE 0u
#endif
#ifndef GL_CLIP_ORIGIN
#define GL_CLIP_ORIGIN 0x935Cu
#endif
#ifndef GL_CLIP_DEPTH_MODE
#define GL_CLIP_DEPTH_MODE 0x935Du
#endif

/* Record the full GL identity + current depth state for one lifecycle stage.
 * `r` may be NULL before context creation; the fixed legacy convention is
 * recorded instead of unknown. */
static inline void audit_diag_stage(const char* stage, const zcsr_gl_renderer* r) {
    GLint depth_func = 0;
    GLint write_mask = 0;
    GLint depth_test = 0;
    GLint clip_origin = -1;
    GLint clip_mode = -1;
    GLfloat depth_range[2] = { 0.0f, 0.0f };
    GLfloat clear_depth = 0.0f;
    bool clip_control = false;
    const char* version_text = glGetString(GL_VERSION)
                                   ? (const char*)glGetString(GL_VERSION) : "(null)";

    printf("[DIAG] stage=%s\n", stage);
    printf("  GL_VERSION=%s\n", version_text);
    printf("  GL_SHADING_LANGUAGE_VERSION=%s\n",
           glGetString(GL_SHADING_LANGUAGE_VERSION)
               ? (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION) : "(null)");
    printf("  GL_VENDOR=%s\n",
           glGetString(GL_VENDOR) ? (const char*)glGetString(GL_VENDOR) : "(null)");
    printf("  GL_RENDERER=%s\n",
           glGetString(GL_RENDERER) ? (const char*)glGetString(GL_RENDERER) : "(null)");

    if (r != NULL) {
        zcsr_gl_gpu_info gpu;
        const char* family = strncmp(version_text, "OpenGL ES ", 10) == 0
                                 ? "OpenGL ES" : "OpenGL desktop";
        memset(&gpu, 0, sizeof gpu);
        if (zcsr_gl_query_gpu_info(r, &gpu)) {
            printf("  context_method=%s backend=%s software=%s\n",
                   family, gpu.backend[0] ? gpu.backend : "(unknown)",
                   gpu.software ? "yes" : "no");
        } else {
            printf("  context_method=%s backend=(unavailable)\n", family);
        }
        clip_control = zcsr_gl_depth_clip_control_available(r);
    } else {
        printf("  context_method=(no renderer/context)\n");
    }
    printf("  clip_control (GL 4.5 / ARB_clip_control): %s\n",
           clip_control ? "yes" : "no (fixed LOWER_LEFT, [-1,1] legacy)");

    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glGetIntegerv(GL_DEPTH_WRITEMASK, &write_mask);
    glGetFloatv(GL_DEPTH_RANGE, depth_range);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE, &clear_depth);
    depth_test = glIsEnabled(GL_DEPTH_TEST);
    if (clip_control) {
        glGetIntegerv(GL_CLIP_ORIGIN, &clip_origin);
        glGetIntegerv(GL_CLIP_DEPTH_MODE, &clip_mode);
    }
    printf("  depth_test=%s depth_func=0x%04x (GL_LESS=0x%04x) write_mask=%d\n",
           depth_test ? "enabled" : "disabled", depth_func, (int)GL_LESS,
           (int)write_mask);
    printf("  depth_range=[%.3f, %.3f] clear_depth=%.3f\n",
           depth_range[0], depth_range[1], clear_depth);
    if (clip_control) {
        printf("  GL_CLIP_ORIGIN=0x%04x GL_CLIP_DEPTH_MODE=0x%04x\n",
               clip_origin, clip_mode);
    }
}

/* True when the live depth state matches the fixed baseline: GL_LESS, write
 * TRUE, range [0,1], clear depth 1.0. */
static inline bool audit_diag_depth_baseline_ok(const zcsr_gl_renderer* r) {
    GLint depth_func = 0;
    GLint write_mask = 0;
    GLfloat depth_range[2] = { 0.0f, 0.0f };
    GLfloat clear_depth = 0.0f;
    (void)r;
    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glGetIntegerv(GL_DEPTH_WRITEMASK, &write_mask);
    glGetFloatv(GL_DEPTH_RANGE, depth_range);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE, &clear_depth);
    return depth_func == (GLint)GL_LESS && write_mask == (GLint)GL_TRUE &&
           depth_range[0] == 0.0f && depth_range[1] == 1.0f &&
           clear_depth == 1.0f;
}

/* Read and report the live GL error latch once (does not loop or hide entries).
 * Returns true only when no error was pending at the call site. */
static inline bool audit_diag_gl_error_clean(const char* phase) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        printf("  gl_error=0x%04x during %s\n", (unsigned)err,
               phase ? phase : "(drain)");
        return false;
    }
    return true;
}

/* When clip control is exposed, verify the live clip origin/depth mode match
 * LOWER_LEFT (0x8CA1) and NEGATIVE_ONE_TO_ONE (0x935E). When unsupported there
 * is no entry to query; the fixed legacy convention is reported instead. */
static inline bool audit_diag_clip_state_ok(const zcsr_gl_renderer* r) {
    GLint clip_origin = 0;
    GLint clip_mode = 0;
    bool clip_control = zcsr_gl_depth_clip_control_available(r);
    if (!clip_control) return true;
    glGetIntegerv(GL_CLIP_ORIGIN, &clip_origin);
    glGetIntegerv(GL_CLIP_DEPTH_MODE, &clip_mode);
    return clip_origin == 0x8CA1 && clip_mode == 0x935E;
}

#endif /* ZCSR_GL_AUDIT_DIAG_H */
