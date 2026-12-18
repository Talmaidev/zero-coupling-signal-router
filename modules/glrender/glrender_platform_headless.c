/* glrender_platform_headless.c — no-window backend (ZCSR_LINUX_WINDOW_BACKEND=none).
 *
 * Headless builds still link zcsr_glrender (CPU tests, UI runtime tests, tools), but
 * there is no GL context to create. platform_init therefore fails deliberately, so
 * zcsr_gl_create() returns NULL before any GL call is made; the remaining entry
 * points are no-ops. This keeps the headless target linkable without pretending to
 * render anything.
 *
 * Platform leaf: no OS/GL headers are pulled here. CMake compiles this leaf only
 * for the Linux headless target; the other backends are excluded by the same
 * platform selection.
 */
#include "glrender_internal.h"
#include "glrender_gl.h" /* module-private resolver ABI (zcsr_gl_proc), not a GL call */

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    (void)surface;
    if (r) {
        zcsr_gl_platform_expect(r, false, 3, 3, true);
        r->width = 1;
        r->height = 1;
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "headless-platform",
                              "headless build has no GL context backend", 0);
    }
    return false; /* no GL context in a headless build */
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    if (!r) return;
    r->width = 0;
    r->height = 0;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) { (void)r; return false; }

void zcsr_gl_update_size(zcsr_gl_renderer* r) { (void)r; }

void zcsr_gl_swap(zcsr_gl_renderer* r) { (void)r; }

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    (void)r;
    (void)on;
}

/* Headless target has no GL loader to resolve through. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    (void)name;
    return NULL;
}

const char* zcsr_gl_platform_backend_name(void) {
    return "headless";
}
