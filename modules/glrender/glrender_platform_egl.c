/* glrender_platform_egl.c — Android / EGL backend (OpenGL ES 3.0 via ANativeWindow).
 *
 * Platform leaf: this translation unit owns the Android native / EGL headers and
 * the concrete EGLDisplay / EGLSurface / EGLContext handles. The shared contract
 * in glrender_internal.h stores those handles as opaque void* slots; this file
 * casts back to the typed EGL handles on store/load. CMake compiles this leaf
 * only for the Android target.
 */

#include "glrender_internal.h"
#include "glrender_gl.h"

#include <android/native_window.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <dlfcn.h>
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
#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif
#ifndef EGL_CONTEXT_CLIENT_TYPE
#define EGL_CONTEXT_CLIENT_TYPE 0x3097
#endif
#ifndef EGL_CONTEXT_MAJOR_VERSION
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#endif
#ifndef EGL_CONTEXT_MAJOR_VERSION_KHR
#define EGL_CONTEXT_MAJOR_VERSION_KHR 0x3098
#endif
#ifndef EGL_CONTEXT_MINOR_VERSION_KHR
#define EGL_CONTEXT_MINOR_VERSION_KHR 0x30FB
#endif

/* Client fallback library handle is retained for process lifetime so resolved
 * GLES function pointers stay valid; never dlclose after dlsym. */
static void* s_egl_client_lib = NULL;

/* Single EGL/Android resolver. On EGL < 1.5 without
 * EGL_KHR_get_all_proc_addresses, core GLES entry points are resolved from the
 * client library when eglGetProcAddress does not return them. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    EGLDisplay disp;
    const char* ver;
    const char* exts;
    int major = 0, minor = 0;
    bool need_client = false;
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
        need_client = major < 1 || (major == 1 && minor < 5);
    } else {
        need_client = true;
    }
    if (exts && strstr(exts, "EGL_KHR_get_all_proc_addresses")) need_client = false;
    if (need_client) {
        if (!s_egl_client_lib) {
            s_egl_client_lib = dlopen("libGLESv3.so", RTLD_LAZY | RTLD_LOCAL);
            if (!s_egl_client_lib) {
                s_egl_client_lib = dlopen("libGLESv2.so", RTLD_LAZY | RTLD_LOCAL);
            }
        }
        if (s_egl_client_lib) {
            void* lib = s_egl_client_lib;
            union { void* p; zcsr_gl_proc proc; } s;
            s.p = dlsym(lib, name);
            if (s.proc) return s.proc;
        }
    }
    return NULL;
}

static GLADgenericproc zcsr_egl_load(const char* name) {
    union { zcsr_gl_proc proc; GLADgenericproc generic; } u;
    u.proc = zcsr_gl_resolve(name);
    return u.generic;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    if (!(r && r->egl_initialized
          && r->display != NULL
          && r->egl_surface != NULL
          && r->ctx != NULL)) return false;
    disp = (EGLDisplay)r->display;
    surf = (EGLSurface)r->egl_surface;
    ectx = (EGLContext)r->ctx;
    /* eglMakeCurrent is a round-trip; skip it when already current. */
    if (eglGetCurrentContext() == ectx &&
        eglGetCurrentSurface(EGL_DRAW) == surf &&
        eglGetCurrentDisplay() == disp) {
        return true;
    }
    return eglMakeCurrent(disp, surf, surf, ectx) == EGL_TRUE;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    EGLint width = 0, height = 0;
    EGLDisplay disp;
    EGLSurface surf;
    if (!r || !r->egl_initialized || r->egl_surface == NULL) return;
    disp = (EGLDisplay)r->display;
    surf = (EGLSurface)r->egl_surface;
    if (eglQuerySurface(disp, surf, EGL_WIDTH, &width) == EGL_TRUE
        && eglQuerySurface(disp, surf, EGL_HEIGHT, &height) == EGL_TRUE) {
        r->width = width > 0 ? (int)width : 1;
        r->height = height > 0 ? (int)height : 1;
    }
}

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    ANativeWindow* window;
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
    EGLint client_type = 0, client_version = 0;
    const char* extensions;
    EGLint error;
    /* Default framebuffer is only the final full-screen encode target, drawn
     * with depth/stencil testing disabled; depth/stencil 0 is intentional.
     * A future normal pass that depth-tests the default framebuffer must
     * update this request. */
    const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
    };
    const EGLint context_attrs_core[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 0,
        EGL_NONE
    };
    const EGLint context_attrs_khr[] = {
        EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
        EGL_CONTEXT_MINOR_VERSION_KHR, 0,
        EGL_NONE
    };
    const EGLint* context_attrs;
    if (!r) return false;
    zcsr_gl_platform_expect(r, true, 3, 0, false);
    r->display = NULL;
    r->egl_surface = NULL;
    r->ctx = NULL;
    r->egl_initialized = false;
    if (!surface) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "egl-android-surface", "surface is NULL", 0);
        return false;
    }
    window = (ANativeWindow*)zcsr_surface_native_handle(surface);
    if (!window) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "egl-android-window", "ANativeWindow is NULL", 0);
        return false;
    }
    disp = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    r->display = disp;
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
    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "eglBindAPI", "eglBindAPI(EGL_OPENGL_ES_API) failed",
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
                              "eglChooseConfig", "eglChooseConfig failed",
                              (long)eglGetError());
        return false;
    }
    if (count < 1) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "eglChooseConfig",
                              "no EGLConfig supports a GLES 3 window surface",
                              (long)eglGetError());
        return false;
    }
    /* Skip EGL_SLOW_CONFIG entries (often software/emulation configs), then
     * verify the selected config really advertises ES3 renderable. */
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
                              "only EGL_SLOW_CONFIG matches the GLES 3 window surface",
                              (long)eglGetError());
        return false;
    }
    if (eglGetConfigAttrib(disp, config, EGL_RENDERABLE_TYPE, &renderable_type) != EGL_TRUE ||
        !(renderable_type & EGL_OPENGL_ES3_BIT_KHR)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "egl-config-renderable",
                              "selected EGLConfig lacks EGL_OPENGL_ES3_BIT_KHR",
                              (long)eglGetError());
        return false;
    }
    if (eglGetConfigAttrib(disp, config, EGL_NATIVE_VISUAL_ID, &visual_id) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "egl-config-visual", "EGL_NATIVE_VISUAL_ID query failed",
                              (long)eglGetError());
        return false;
    }
    if (ANativeWindow_setBuffersGeometry(window, 0, 0, visual_id) != 0) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "android-set-buffers-geometry",
                              "ANativeWindow_setBuffersGeometry failed", 0);
        return false;
    }
    surf = eglCreateWindowSurface(disp, config,
        (EGLNativeWindowType)window, NULL);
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
    r->ctx = ectx;
    if (ectx == EGL_NO_CONTEXT) {
        error = eglGetError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "eglCreateContext",
                              "eglCreateContext rejected GLES 3.0 context request",
                              (long)error);
        return false;
    }
    if (eglMakeCurrent(disp, surf, surf, ectx) != EGL_TRUE) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT,
                              "eglMakeCurrent", "eglMakeCurrent failed",
                              (long)eglGetError());
        return false;
    }
    if (!gladLoadGLLoader(zcsr_egl_load)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "egl-glad-load", "gladLoadGLLoader failed",
                              (long)eglGetError());
        return false;
    }
    if (eglQueryContext(disp, ectx, EGL_CONTEXT_CLIENT_TYPE, &client_type) != EGL_TRUE ||
        client_type != EGL_OPENGL_ES_API ||
        eglQueryContext(disp, ectx, EGL_CONTEXT_CLIENT_VERSION, &client_version) != EGL_TRUE ||
        client_version < 3) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_VALIDATION,
                              "eglQueryContext",
                              "actual EGL context is not GLES >= 3.0 for EGL_OPENGL_ES_API",
                              (long)eglGetError());
        return false;
    }
    zcsr_gl_update_size(r);
    __android_log_print(ANDROID_LOG_INFO, "zcsr-gl",
        "EGL %d.%d; GLES context type=0x%x version=%d; size=%dx%d",
        major, minor, (unsigned int)client_type, (int)client_version,
        r->width, r->height);
    return true;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLContext ectx;
    if (!r) return;
    disp = (EGLDisplay)r->display;
    surf = (EGLSurface)r->egl_surface;
    ectx = (EGLContext)r->ctx;
    if (disp != EGL_NO_DISPLAY && r->egl_initialized) {
        (void)eglMakeCurrent(disp, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surf != EGL_NO_SURFACE) (void)eglDestroySurface(disp, surf);
        if (ectx != EGL_NO_CONTEXT) (void)eglDestroyContext(disp, ectx);
        (void)eglTerminate(disp);
    }
    r->display = NULL;
    r->egl_surface = NULL;
    r->ctx = NULL;
    r->egl_initialized = false;
    r->width = 0;
    r->height = 0;
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    EGLDisplay disp;
    EGLSurface surf;
    EGLint error;
    if (!r || !r->egl_initialized || r->egl_surface == NULL) return;
    disp = (EGLDisplay)r->display;
    surf = (EGLSurface)r->egl_surface;
    if (eglSwapBuffers(disp, surf) != EGL_TRUE) {
        error = eglGetError();
        __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
            "eglSwapBuffers failed: 0x%x", (unsigned int)error);
    }
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    EGLDisplay disp;
    if (!r || !r->egl_initialized) return;
    disp = (EGLDisplay)r->display;
    (void)eglSwapInterval(disp, on ? 1 : 0);
}

const char* zcsr_gl_platform_backend_name(void) {
    return "egl-android";
}