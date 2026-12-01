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

static bool zcsr_gl_egl_fail(zcsr_gl_renderer* r, const char* stage) {
    EGLint error = eglGetError();
    __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
        "%s failed: EGL error=0x%x", stage, (unsigned int)error);
    zcsr_gl_platform_destroy(r);
    return false;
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
    EGLint major = 0, minor = 0, count = 0, visual_id = 0;
    const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_NONE
    };
    const EGLint context_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    const GLubyte* version;
    if (!r) return false;
    r->display = NULL;
    r->egl_surface = NULL;
    r->ctx = NULL;
    r->egl_initialized = false;
    if (!surface) return false;
    window = (ANativeWindow*)zcsr_surface_native_handle(surface);
    if (!window) return false;
    disp = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    r->display = disp;
    if (disp == EGL_NO_DISPLAY) return zcsr_gl_egl_fail(r, "eglGetDisplay");
    if (eglInitialize(disp, &major, &minor) != EGL_TRUE)
        return zcsr_gl_egl_fail(r, "eglInitialize");
    r->egl_initialized = true;
    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE)
        return zcsr_gl_egl_fail(r, "eglBindAPI");
    if (eglChooseConfig(disp, config_attrs, configs, 8, &count) != EGL_TRUE)
        return zcsr_gl_egl_fail(r, "eglChooseConfig");
    if (count < 1) {
        __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
            "No EGLConfig supports a GLES 3 window surface");
        zcsr_gl_platform_destroy(r);
        return false;
    }
    /* Match the GLX backend: do not blindly take the first candidate. Skip
     * EGL_SLOW_CONFIG entries (often software/emulation configs) before the
     * existing native-visual matching runs on the chosen config. */
    for (k = 0; k < count; ++k) {
        EGLint caveat = EGL_NO_CONFIG_CAVEAT;
        eglGetConfigAttrib(disp, configs[k], EGL_CONFIG_CAVEAT, &caveat);
        if (caveat == EGL_SLOW_CONFIG) continue;
        config = configs[k];
        picked = true;
        break;
    }
    if (!picked) {
        __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
            "Only EGL_SLOW_CONFIG matches the GLES 3 window surface request");
        zcsr_gl_platform_destroy(r);
        return false;
    }
    if (eglGetConfigAttrib(disp, config, EGL_NATIVE_VISUAL_ID, &visual_id) != EGL_TRUE)
        return zcsr_gl_egl_fail(r, "eglGetConfigAttrib");
    if (ANativeWindow_setBuffersGeometry(window, 0, 0, visual_id) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
            "ANativeWindow_setBuffersGeometry failed");
        zcsr_gl_platform_destroy(r);
        return false;
    }
    surf = eglCreateWindowSurface(disp, config,
        (EGLNativeWindowType)window, NULL);
    r->egl_surface = surf;
    if (surf == EGL_NO_SURFACE)
        return zcsr_gl_egl_fail(r, "eglCreateWindowSurface");
    ectx = eglCreateContext(disp, config, EGL_NO_CONTEXT, context_attrs);
    r->ctx = ectx;
    if (ectx == EGL_NO_CONTEXT)
        return zcsr_gl_egl_fail(r, "eglCreateContext");
    if (eglMakeCurrent(disp, surf, surf, ectx) != EGL_TRUE)
        return zcsr_gl_egl_fail(r, "eglMakeCurrent");
    version = glGetString(GL_VERSION);
    if (!version || strncmp((const char*)version, "OpenGL ES 3.", 12) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, "zcsr-gl",
            "Expected GLES 3.x, actual version: %s",
            version ? (const char*)version : "(null)");
        zcsr_gl_platform_destroy(r);
        return false;
    }
    zcsr_gl_update_size(r);
    __android_log_print(ANDROID_LOG_INFO, "zcsr-gl",
        "EGL %d.%d; GLES=%s; size=%dx%d",
        major, minor, (const char*)version, r->width, r->height);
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

/* Platform proc-address resolver for the Android EGL backend. */
void* zcsr_gl_proc_address(const char* name) {
    if (!name) return NULL;
    return (void*)eglGetProcAddress(name);
}

const char* zcsr_gl_platform_backend_name(void) {
    return "egl-android";
}
