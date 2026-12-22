/* glrender_platform_egl_wayland.c — Linux/Wayland EGL backend (Desktop OpenGL
 * 3.3 Core).
 *
 * Platform leaf: this file exclusively owns the Wayland/EGL headers and
 * wl_egl_window/EGLSurface/EGLContext handles. The shared contract header
 * glrender_internal.h stores these handles in opaque void* slots; this file
 * casts back to the concrete types at store/load sites. CMake compiles this
 * leaf only when the Wayland backend (ZCSR_LINUX_BACKEND_WAYLAND) is selected,
 * and links ${CMAKE_DL_LIBS} to support Desktop GL client-library fallback.
 *
 * glrender_platform_egl_wayland.c — Linux / Wayland EGL 后端（Desktop OpenGL 3.3 Core）。
 *
 * Platform leaf: 本文件独占 Wayland / EGL 头与 wl_egl_window / EGLSurface / EGLContext
 * 句柄；共享契约头 glrender_internal.h 以 opaque void* 槽位保存这些句柄，本文件在
 * 存取处转回具体类型。CMake 仅在选中 Wayland 后端（ZCSR_LINUX_BACKEND_WAYLAND）时
 * 编入本叶子，并链接 ${CMAKE_DL_LIBS} 以支持 Desktop GL 客户端库回退。
 */

#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include <dlfcn.h>
#include <string.h>
#include <stdint.h>

#ifndef EGL_OPENGL_BIT
#define EGL_OPENGL_BIT 0x0008
#endif
#ifndef EGL_CONFIG_CAVEAT
#define EGL_CONFIG_CAVEAT 0x3027
#endif
#ifndef EGL_SLOW_CONFIG
#define EGL_SLOW_CONFIG 0x3050
#endif
#ifndef EGL_NO_CONFIG_CAVEAT
#define EGL_NO_CONFIG_CAVEAT 0x3051
#endif
#ifndef EGL_CONTEXT_CLIENT_TYPE
#define EGL_CONTEXT_CLIENT_TYPE 0x3097
#endif
#ifndef EGL_CONTEXT_CLIENT_VERSION
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#endif
#ifndef EGL_CONTEXT_MAJOR_VERSION
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#endif
#ifndef EGL_CONTEXT_OPENGL_PROFILE_MASK
#define EGL_CONTEXT_OPENGL_PROFILE_MASK 0x30FD
#endif
#ifndef EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT 0x00000001
#endif
#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif
#ifndef EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR
#define EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR 0x30FD
#endif
#ifndef EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR
#define EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR 0x00000001
#endif

/* Desktop GL client-library fallback handle retained for process lifetime so
 * resolved function pointers never dangle after dlclose. Never opens GLES. */
static void* s_gl_client_lib = NULL;

/* Single Wayland/EGL resolver: eglGetProcAddress first, then Desktop GL client
 * library fallback (libGL.so.1 / libOpenGL.so.0) where the EGL version or
 * EGL_KHR_get_all_proc_addresses does not guarantee core entries. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    EGLDisplay disp;
    const char* ver;
    const char* exts;
    int major = 0, minor = 0;
    bool need_client = true;
    union { zcsr_gl_proc proc; void (*f)(void); } u;
    if (!name) return NULL;
    u.f = (void (*)(void))eglGetProcAddress(name);
    if (u.proc) return u.proc;

    disp = eglGetCurrentDisplay();
    if (disp == EGL_NO_DISPLAY) disp = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    ver = disp != EGL_NO_DISPLAY ? eglQueryString(disp, EGL_VERSION) : NULL;
    exts = disp != EGL_NO_DISPLAY ? eglQueryString(disp, EGL_EXTENSIONS) : NULL;
    if (ver) {
        const char* p = ver;
        while (*p >= '0' && *p <= '9') { major = major * 10 + (*p - '0'); ++p; }
        if (*p == '.') {
            ++p;
            while (*p >= '0' && *p <= '9') { minor = minor * 10 + (*p - '0'); ++p; }
        }
    }
    need_client = (major < 1 || (major == 1 && minor < 5));
    if (exts && strstr(exts, "EGL_KHR_get_all_proc_addresses")) need_client = false;
    /* Even with EGL 1.5, eglGetProcAddress may decline a Desktop GL entry that
     * lives in the client library; the fallback is still Desktop-only. */
    (void)need_client;
    if (!s_gl_client_lib) {
        s_gl_client_lib = dlopen("libGL.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!s_gl_client_lib) {
            s_gl_client_lib = dlopen("libOpenGL.so.0", RTLD_LAZY | RTLD_LOCAL);
        }
    }
    if (s_gl_client_lib) {
        void* lib = s_gl_client_lib;
        union { void* p; zcsr_gl_proc proc; } s;
        s.p = dlsym(lib, name);
        if (s.proc) return s.proc;
    }
    return NULL;
}

static GLADgenericproc zcsr_wl_load(const char* name) {
    union { zcsr_gl_proc proc; GLADgenericproc generic; } u;
    u.proc = zcsr_gl_resolve(name);
    return u.generic;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    if (!(r && r->egl_initialized
          && r->egl_display != NULL
          && r->egl_surface != NULL
          && r->egl_context != NULL)) return false;
    disp = (EGLDisplay)r->egl_display;
    surf = (EGLSurface)r->egl_surface;
    ectx = (EGLContext)r->egl_context;
    if (eglGetCurrentContext() == ectx &&
        eglGetCurrentSurface(EGL_DRAW) == surf &&
        eglGetCurrentDisplay() == disp) {
        return true;
    }
    return eglMakeCurrent(disp, surf, surf, ectx) == EGL_TRUE;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    int w = 0, h = 0;
    if (!r) return;
    if (r->surface) zcsr_surface_get_client_size(r->surface, &w, &h);
    if (w <= 0) w = 1;
    if (h <= 0) h = 1;
    r->width = w;
    r->height = h;
    if (r->egl_window && r->width > 0 && r->height > 0) {
        wl_egl_window_resize((struct wl_egl_window*)r->egl_window, w, h, 0, 0);
    }
}

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    struct wl_display* wl_dpy;
    struct wl_surface* wl_surf;
    struct wl_egl_window* ewin = NULL;
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    EGLConfig config = NULL;
    EGLConfig configs[8];
    int k;
    bool picked = false;
    bool egl15;
    bool has_khr_create_context;
    EGLint major = 0, minor = 0, count = 0, visual_id = 0;
    EGLint renderable_type = 0;
    EGLint client_type = 0;
    EGLint client_version = 0;
    const char* extensions;
    EGLint error;
    int w = 0, h = 0;
    /* Default framebuffer is only the final full-screen encode target, drawn
     * with depth/stencil testing disabled; depth/stencil 0 is intentional.
     * A future normal pass that depth-tests the default framebuffer must
     * update this request. */
    const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
    };
    const EGLint context_attrs_core[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
        EGL_NONE
    };
    const EGLint context_attrs_khr[] = {
        EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
        EGL_CONTEXT_MINOR_VERSION_KHR, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,
        EGL_NONE
    };
    const EGLint* context_attrs;

    if (!r) return false;
    zcsr_gl_platform_expect(r, false, 3, 3, true);
    r->egl_display = NULL;
    r->egl_surface = NULL;
    r->egl_context = NULL;
    r->egl_window = NULL;
    r->egl_initialized = false;
    if (!surface) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wayland-surface", "surface is NULL", 0);
        return false;
    }
    wl_dpy = (struct wl_display*)zcsr_surface_native_display(surface);
    wl_surf = (struct wl_surface*)zcsr_surface_native_handle(surface);
    if (!wl_dpy || !wl_surf) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wayland-window", "wl_display or wl_surface is NULL", 0);
        return false;
    }
    disp = eglGetDisplay((EGLNativeDisplayType)wl_dpy);
    r->egl_display = disp;
    if (disp == EGL_NO_DISPLAY) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "eglGetDisplay", "eglGetDisplay failed",
                              (long)eglGetError());
        return false;
    }
    if (eglInitialize(disp, &major, &minor) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "eglInitialize", "eglInitialize failed",
                              (long)eglGetError());
        return false;
    }
    r->egl_initialized = true;
    if (major < 1 || (major == 1 && minor < 4)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "egl-version", "EGL >= 1.4 is required", 0);
        return false;
    }
    if (eglBindAPI(EGL_OPENGL_API) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "eglBindAPI", "eglBindAPI(EGL_OPENGL_API) failed",
                              (long)eglGetError());
        return false;
    }
    egl15 = (major > 1 || (major == 1 && minor >= 5));
    extensions = eglQueryString(disp, EGL_EXTENSIONS);
    has_khr_create_context = (extensions != NULL &&
                              strstr(extensions, "EGL_KHR_create_context") != NULL);
    if (!egl15 && !has_khr_create_context) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "egl-create-context-capability",
                              "EGL 1.5 or EGL_KHR_create_context is required",
                              (long)eglGetError());
        return false;
    }
    if (eglChooseConfig(disp, config_attrs, configs, 8, &count) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "eglChooseConfig",
                              "eglChooseConfig failed for desktop OpenGL",
                              (long)eglGetError());
        return false;
    }
    if (count < 1) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "eglChooseConfig",
                              "no EGLConfig supports a desktop OpenGL window surface",
                              (long)eglGetError());
        return false;
    }
    for (k = 0; k < count; ++k) {
        EGLint caveat = EGL_NO_CONFIG_CAVEAT;
        eglGetConfigAttrib(disp, configs[k], EGL_CONFIG_CAVEAT, &caveat);
        if (caveat == EGL_SLOW_CONFIG) continue;
        config = configs[k];
        picked = true;
        break;
    }
    if (!picked) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "egl-config-caveat",
                              "only EGL_SLOW_CONFIG matches the desktop OpenGL surface",
                              (long)eglGetError());
        return false;
    }
    if (eglGetConfigAttrib(disp, config, EGL_RENDERABLE_TYPE, &renderable_type) != EGL_TRUE ||
        !(renderable_type & EGL_OPENGL_BIT)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "egl-config-renderable",
                              "selected EGLConfig lacks EGL_OPENGL_BIT",
                              (long)eglGetError());
        return false;
    }
    if (eglGetConfigAttrib(disp, config, EGL_NATIVE_VISUAL_ID, &visual_id) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "egl-config-visual", "EGL_NATIVE_VISUAL_ID query failed",
                              (long)eglGetError());
        return false;
    }
    (void)visual_id;
    zcsr_surface_get_client_size(surface, &w, &h);
    ewin = wl_egl_window_create(wl_surf, w > 0 ? w : 800, h > 0 ? h : 600);
    r->egl_window = ewin;
    if (!ewin) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wl_egl_window_create", "wl_egl_window_create failed", 0);
        return false;
    }
    surf = eglCreateWindowSurface(disp, config, (EGLNativeWindowType)ewin, NULL);
    r->egl_surface = surf;
    if (surf == EGL_NO_SURFACE) {
        error = eglGetError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "eglCreateWindowSurface", "eglCreateWindowSurface failed",
                              (long)error);
        return false;
    }
    context_attrs = egl15 ? context_attrs_core : context_attrs_khr;
    ectx = eglCreateContext(disp, config, EGL_NO_CONTEXT, context_attrs);
    r->egl_context = ectx;
    if (ectx == EGL_NO_CONTEXT) {
        error = eglGetError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "eglCreateContext",
                              "eglCreateContext rejected Desktop OpenGL 3.3 Core request",
                              (long)error);
        return false;
    }
    if (eglMakeCurrent(disp, surf, surf, ectx) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT,
                              "eglMakeCurrent", "eglMakeCurrent failed",
                              (long)eglGetError());
        return false;
    }
    if (!gladLoadGLLoader(zcsr_wl_load)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "wayland-glad-load", "gladLoadGLLoader failed",
                              (long)eglGetError());
        return false;
    }
    if (eglQueryContext(disp, ectx, EGL_CONTEXT_CLIENT_TYPE, &client_type) != EGL_TRUE ||
        client_type != EGL_OPENGL_API) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_VALIDATION,
                              "eglQueryContext",
                              "actual EGL context client type is not EGL_OPENGL_API",
                              (long)eglGetError());
        return false;
    }
    (void)eglQueryContext(disp, ectx, EGL_CONTEXT_CLIENT_VERSION, &client_version);
    zcsr_gl_update_size(r);
    ZCSR_LOG_INFO("gl", "Wayland EGL %d.%d; context client type=0x%x client_version=%d; size=%dx%d",
                  major, minor, (unsigned int)client_type, (int)client_version,
                  r->width, r->height);
    return true;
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
    if (disp != EGL_NO_DISPLAY && r->egl_initialized) {
        (void)eglMakeCurrent(disp, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surf != EGL_NO_SURFACE) (void)eglDestroySurface(disp, surf);
        if (ewin) wl_egl_window_destroy(ewin);
        if (ectx != EGL_NO_CONTEXT) (void)eglDestroyContext(disp, ectx);
        (void)eglTerminate(disp);
    }
    r->egl_display = NULL;
    r->egl_surface = NULL;
    r->egl_context = NULL;
    r->egl_window = NULL;
    r->egl_initialized = false;
    r->width = 0;
    r->height = 0;
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    if (!r || !r->egl_initialized || r->egl_surface == NULL) return;
    eglSwapBuffers((EGLDisplay)r->egl_display, (EGLSurface)r->egl_surface);
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    if (!r || !r->egl_initialized || r->egl_display == NULL) return;
    eglSwapInterval((EGLDisplay)r->egl_display, on ? 1 : 0);
}

const char* zcsr_gl_platform_backend_name(void) {
    return "egl-wayland";
}