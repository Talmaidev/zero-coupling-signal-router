/* glrender_platform_egl_wayland.c — Linux / EGL on Wayland backend (OpenGL 3.3 Core).
 *
 * Reuses the Android EGL backend pattern but creates the EGL surface from a
 * wl_egl_window (wl_egl_window_create) instead of eglCreateWindowSurface(ANativeWindow).
 *
 * Platform leaf: 本文件独占 Wayland / EGL 头与 EGLDisplay / EGLSurface / EGLContext /
 * wl_egl_window 句柄；共享契约头 glrender_internal.h 以 opaque void* 槽位保存这些句柄，
 * 本文件在存取处转回具体类型。CMake 仅在选中 Wayland 后端（ZCSR_LINUX_BACKEND_WAYLAND）
 * 时编入本叶子，GLX 后端由同一选择互斥排除。
 *
 * Lifecycle:
 *   platform_init  — eglGetDisplay(wl_display) → eglInitialize → eglBindAPI(GL)
 *                    → eglChooseConfig → wl_egl_window_create → eglCreateWindowSurface
 *                    → eglCreateContext(3.3 core) → eglMakeCurrent → gladLoadGLLoader
 *   platform_destroy — eglMakeCurrent(NULL) → destroy context/surface → wl_egl_window_destroy
 *                    → eglTerminate (reverse order)
 */

#include "glrender_internal.h"
#include "glrender_gl.h"

#include <wayland-client.h>
#include <wayland-egl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <string.h>

#ifndef EGL_CONFIG_CAVEAT
#define EGL_CONFIG_CAVEAT 0x3027
#endif
#ifndef EGL_SLOW_CONFIG
#define EGL_SLOW_CONFIG 0x3050
#endif
#ifndef EGL_NO_CONFIG_CAVEAT
#define EGL_NO_CONFIG_CAVEAT 0x3051
#endif

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    EGLint major = 0, minor = 0;
    EGLConfig config = NULL;
    EGLConfig configs[8];
    EGLint n = 0;
    int k;
    bool picked = false;
    struct wl_display* wl_dpy;
    struct wl_surface* wl_surf;
    struct wl_egl_window* ewin = NULL;
    EGLDisplay disp = EGL_NO_DISPLAY;
    EGLSurface surf = EGL_NO_SURFACE;
    EGLContext ectx = EGL_NO_CONTEXT;
    int w, h;

    if (!r || !surface) return false;

    wl_dpy = (struct wl_display*)zcsr_surface_native_display(surface);
    wl_surf = (struct wl_surface*)zcsr_surface_native_handle(surface);
    if (!wl_dpy || !wl_surf) return false;

    r->egl_display = NULL;
    r->egl_surface = NULL;
    r->egl_context = NULL;
    r->egl_window = NULL;

    disp = eglGetDisplay((EGLNativeDisplayType)wl_dpy);
    r->egl_display = disp;
    if (disp == EGL_NO_DISPLAY) return false;

    if (!eglInitialize(disp, &major, &minor)) goto fail_init;
    if (!eglBindAPI(EGL_OPENGL_API)) goto fail_init;

    {
        EGLint cfg_attrs[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0,
            EGL_NONE
        };
        if (!eglChooseConfig(disp, cfg_attrs, configs, 8, &n) || n < 1)
            goto fail_init;
    }
    /* Match the GLX / Android EGL backends: skip EGL_SLOW_CONFIG candidates
     * instead of taking the first returned config. */
    for (k = 0; k < n; ++k) {
        EGLint caveat = EGL_NO_CONFIG_CAVEAT;
        eglGetConfigAttrib(disp, configs[k], EGL_CONFIG_CAVEAT, &caveat);
        if (caveat == EGL_SLOW_CONFIG) continue;
        config = configs[k];
        picked = true;
        break;
    }
    if (!picked) goto fail_init;

    zcsr_surface_get_client_size(surface, &w, &h);
    ewin = wl_egl_window_create(wl_surf, w > 0 ? w : 800, h > 0 ? h : 600);
    r->egl_window = ewin;
    if (!ewin) goto fail_init;

    surf = eglCreateWindowSurface(disp, config,
                        (EGLNativeWindowType)ewin, NULL);
    r->egl_surface = surf;
    if (surf == EGL_NO_SURFACE) goto fail_window;

    {
        EGLint ctx_attrs[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 3,
            EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
            EGL_NONE
        };
        ectx = eglCreateContext(disp, config, EGL_NO_CONTEXT, ctx_attrs);
        r->egl_context = ectx;
    }
    if (ectx == EGL_NO_CONTEXT) goto fail_surface;

    if (!eglMakeCurrent(disp, surf, surf, ectx))
        goto fail_context;

    if (!gladLoadGLLoader((GLADloadproc)eglGetProcAddress)) goto fail_context;

    r->width = w > 0 ? w : 800;
    r->height = h > 0 ? h : 600;
    return true;

fail_context:
    eglDestroyContext(disp, ectx);
    r->egl_context = NULL;
fail_surface:
    eglDestroySurface(disp, surf);
    r->egl_surface = NULL;
fail_window:
    wl_egl_window_destroy(ewin);
    r->egl_window = NULL;
fail_init:
    eglTerminate(disp);
    r->egl_display = NULL;
    return false;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    struct wl_egl_window* ewin;
    if (!r) return;
    disp = (EGLDisplay)r->egl_display;
    surf = (EGLSurface)r->egl_surface;
    ectx = (EGLContext)r->egl_context;
    ewin = (struct wl_egl_window*)r->egl_window;
    if (disp != EGL_NO_DISPLAY) {
        eglMakeCurrent(disp, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (ectx != EGL_NO_CONTEXT)
            eglDestroyContext(disp, ectx);
        if (surf != EGL_NO_SURFACE)
            eglDestroySurface(disp, surf);
        eglTerminate(disp);
    }
    if (ewin) wl_egl_window_destroy(ewin);
    r->egl_display = NULL;
    r->egl_context = NULL;
    r->egl_surface = NULL;
    r->egl_window = NULL;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    if (!(r && r->egl_display != NULL)) return false;
    disp = (EGLDisplay)r->egl_display;
    surf = (EGLSurface)r->egl_surface;
    ectx = (EGLContext)r->egl_context;
    /* eglMakeCurrent is a round-trip; skip it when already current. */
    if (eglGetCurrentContext() == ectx &&
        eglGetCurrentSurface(EGL_DRAW) == surf &&
        eglGetCurrentDisplay() == disp) {
        return true;
    }
    return eglMakeCurrent(disp, surf, surf, ectx) == EGL_TRUE;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    int w, h;
    struct wl_egl_window* ewin;
    if (!r || !r->surface) return;
    zcsr_surface_get_client_size(r->surface, &w, &h);
    ewin = (struct wl_egl_window*)r->egl_window;
    if ((w != r->width || h != r->height) && ewin && w > 0 && h > 0) {
        wl_egl_window_resize(ewin, w, h, 0, 0);
        r->width = w;
        r->height = h;
    }
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    if (r && r->egl_display != NULL) {
        disp = (EGLDisplay)r->egl_display;
        surf = (EGLSurface)r->egl_surface;
        eglSwapBuffers(disp, surf);
    }
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    EGLDisplay disp;
    if (r && r->egl_display != NULL) {
        disp = (EGLDisplay)r->egl_display;
        eglSwapInterval(disp, on ? 1 : 0);
    }
}

/* Platform proc-address resolver for the Wayland EGL backend. */
void* zcsr_gl_proc_address(const char* name) {
    if (!name) return NULL;
    return (void*)eglGetProcAddress(name);
}

const char* zcsr_gl_platform_backend_name(void) {
    return "egl-wayland";
}
