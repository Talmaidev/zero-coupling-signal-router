/* glrender_platform_glx.c — Linux/X11 Desktop OpenGL 3.3 Core backend (GLX).
 *
 * Platform leaf: this file exclusively owns the X11/GLX headers and
 * GLXContext/GLXFBConfig handles. The shared contract header glrender_internal.h
 * stores these handles in opaque void* slots; this file casts back to the concrete
 * types at store/load sites. CMake compiles this leaf only when the X11 backend
 * (ZCSR_LINUX_BACKEND_X11) is selected.
 *
 * glrender_platform_glx.c — Linux / X11 的 Desktop OpenGL 3.3 Core 后端（GLX）。
 *
 * Platform leaf: 本文件独占 X11 / GLX 头与 GLXContext / GLXFBConfig 句柄；共享契约头
 * glrender_internal.h 以 opaque void* 槽位保存这些句柄，本文件在存取处转回具体类型。
 * CMake 仅在选中 X11 后端（ZCSR_LINUX_BACKEND_X11）时编入本叶子。
 */

#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"

#include <GL/glx.h>

#include <string.h>
#include <stdint.h>

typedef GLXContext (*PFN_glXCreateContextAttribsARB)(Display*, GLXFBConfig, GLXContext,
                                                     Bool, const int*);
typedef void (*PFN_glXSwapIntervalEXT)(Display*, GLXDrawable, int);
typedef int  (*PFN_glXSwapIntervalMESA)(unsigned);

/* The single GLX resolver. glXGetProcAddressARB returns a GL function pointer;
 * every consumer (loader callback, bootstrap entries, module slots) goes
 * through this one function. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    union { void (*f)(void); zcsr_gl_proc proc; } u;
    if (!name) return NULL;
    u.f = (void (*)(void))glXGetProcAddressARB((const GLubyte*)name);
    return u.proc;
}

static GLADgenericproc zcsr_glx_load(const char* name) {
    union { zcsr_gl_proc proc; GLADgenericproc generic; } u;
    u.proc = zcsr_gl_resolve(name);
    return u.generic;
}

/* Fallback child drawable. Single GLX renderer per process; this transient
 * state records whether the drawable is a child window owned by the leaf. */
static Window s_glx_child_window = 0;
static int s_glx_trap_error = 0;

static int zcsr_glx_error_handler(Display* dpy, XErrorEvent* ev) {
    (void)dpy;
    if (ev) s_glx_trap_error = (int)ev->error_code;
    return 0;
}

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    Display* dpy;
    Window win;
    GLXFBConfig* configs = NULL;
    GLXFBConfig chosen = NULL;
    int n_configs = 0;
    int i;
    VisualID window_visual = 0;
    XWindowAttributes window_attrs;
    int major = 0, minor = 0;
    bool visual_matched = false;
    const char* extensions;
    PFN_glXCreateContextAttribsARB create_attribs;
    GLXContext glx_ctx = NULL;
    XErrorHandler prev_handler;
    int ctx_attrs[] = {
        GLX_CONTEXT_MAJOR_VERSION_ARB, 3,
        GLX_CONTEXT_MINOR_VERSION_ARB, 3,
        GLX_CONTEXT_PROFILE_MASK_ARB, GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
        None
    };
    /* Default framebuffer is only the final full-screen encode target, drawn
     * with depth/stencil testing disabled; depth/stencil 0 is intentional.
     * A future normal pass that depth-tests the default framebuffer must
     * update this request. */
    static const int fb_attrs[] = {
        GLX_X_RENDERABLE, True,
        GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
        GLX_RENDER_TYPE, GLX_RGBA_BIT,
        GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR,
        GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_ALPHA_SIZE, 8,
        GLX_DEPTH_SIZE, 0, GLX_STENCIL_SIZE, 0,
        GLX_DOUBLEBUFFER, True,
        None
    };

    if (!r) return false;
    zcsr_gl_platform_expect(r, false, 3, 3, true);
    if (!surface) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "glx-surface", "surface is NULL", 0);
        return false;
    }

    dpy = (Display*)zcsr_surface_native_display(surface);
    win = (Window)(uintptr_t)zcsr_surface_native_handle(surface);
    if (!dpy || !win) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "glx-window", "X11 display or window is NULL", 0);
        return false;
    }

    s_glx_child_window = 0;
    r->glx_display = dpy;
    r->glx_window = (unsigned long)win;
    r->glx_context = NULL;
    r->glx_fbconfig = NULL;

    if (!glXQueryVersion(dpy, &major, &minor)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "glx-query-version", "GLX server has no GLX extension", 0);
        return false;
    }
    if (major < 1 || (major == 1 && minor < 3)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "glx-version", "GLX >= 1.3 is required", 0);
        return false;
    }

    extensions = glXQueryExtensionsString(dpy, DefaultScreen(dpy));
    if (!extensions || !strstr(extensions, "GLX_ARB_create_context")) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "glx-extension-check",
                              "GLX_ARB_create_context missing", 0);
        return false;
    }
    if (!strstr(extensions, "GLX_ARB_create_context_profile")) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "glx-extension-check",
                              "GLX_ARB_create_context_profile missing", 0);
        return false;
    }
    {
        union { zcsr_gl_proc proc; PFN_glXCreateContextAttribsARB fn; } u;
        u.proc = zcsr_gl_resolve("glXCreateContextAttribsARB");
        create_attribs = u.fn;
    }
    if (!create_attribs) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "glx-create-context-attribs",
                              "glXGetProcAddressARB(glXCreateContextAttribsARB) failed", 0);
        return false;
    }

    /* The X11 window was created with CopyFromParent visual. Select the config
     * whose GLX_VISUAL_ID matches the actual window when possible. */
    if (XGetWindowAttributes(dpy, win, &window_attrs) && window_attrs.visual)
        window_visual = window_attrs.visual->visualid;

    configs = glXChooseFBConfig(dpy, DefaultScreen(dpy), fb_attrs, &n_configs);
    if (!configs || n_configs < 1) {
        if (configs) XFree(configs);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "glx-choose-fbconfig",
                              "no RGBA/double-buffered GLXFBConfig found", 0);
        return false;
    }
    for (i = 0; i < n_configs; ++i) {
        XVisualInfo* vi;
        int double_buffer = 0;
        int caveat = 0;
        glXGetFBConfigAttrib(dpy, configs[i], GLX_DOUBLEBUFFER, &double_buffer);
        glXGetFBConfigAttrib(dpy, configs[i], GLX_CONFIG_CAVEAT, &caveat);
        if (!double_buffer || caveat == GLX_SLOW_CONFIG) continue;
        vi = glXGetVisualFromFBConfig(dpy, configs[i]);
        if (vi) {
            bool match = (window_visual == 0 || vi->visualid == window_visual);
            XFree(vi);
            if (match) { chosen = configs[i]; visual_matched = true; break; }
        }
    }
    if (!chosen) {
        for (i = 0; i < n_configs; ++i) {
            int double_buffer = 0, caveat = 0;
            glXGetFBConfigAttrib(dpy, configs[i], GLX_DOUBLEBUFFER, &double_buffer);
            glXGetFBConfigAttrib(dpy, configs[i], GLX_CONFIG_CAVEAT, &caveat);
            if (double_buffer && caveat != GLX_SLOW_CONFIG) { chosen = configs[i]; break; }
        }
    }
    XFree(configs);
    if (!chosen) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "glx-choose-fbconfig",
                              "no non-slow double-buffered FBConfig matches window", 0);
        return false;
    }
    r->glx_fbconfig = chosen;

    /* Trap X errors around context creation so a rejected 3.3 Core request is
     * classified distinctly instead of being reported as a missing extension. */
    s_glx_trap_error = 0;
    prev_handler = XSetErrorHandler(zcsr_glx_error_handler);
    glx_ctx = create_attribs(dpy, (GLXFBConfig)r->glx_fbconfig, NULL, True, ctx_attrs);
    XSync(dpy, False);
    XSetErrorHandler(prev_handler);
    r->glx_context = glx_ctx;
    if (!glx_ctx) {
        ZCSR_LOG_ERROR("glrender",
            "GLX 3.3 Core context request rejected (GLX_ARB_create_context, X error=%d)",
            s_glx_trap_error);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "glx-create-3.3-core",
                              "GLX_ARB_create_context rejected OpenGL 3.3 Core request",
                              (long)s_glx_trap_error);
        return false;
    }

    /* Visual-mismatch fallback: create a child window on the chosen config's
     * visual; the parent SDL window keeps events/input. */
    if (window_visual != 0 && !visual_matched) {
        XVisualInfo* fvi = glXGetVisualFromFBConfig(dpy, chosen);
        Colormap child_cmap;
        XSetWindowAttributes cwa;
        Window child;
        int cw = 0, ch = 0;
        if (!fvi) {
            zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                                  "glx-fallback-visual",
                                  "no X visual for chosen GLXFBConfig", 0);
            return false;
        }
        zcsr_surface_get_client_size(surface, &cw, &ch);
        if (cw <= 0) cw = 800;
        if (ch <= 0) ch = 600;
        child_cmap = XCreateColormap(dpy, RootWindow(dpy, DefaultScreen(dpy)),
                                    fvi->visual, AllocNone);
        cwa.colormap = child_cmap;
        cwa.event_mask = ExposureMask;
        child = XCreateWindow(dpy, win, 0, 0, cw, ch, 0, fvi->depth,
                              InputOutput, fvi->visual, CWColormap | CWEventMask, &cwa);
        XFreeColormap(dpy, child_cmap);
        XFree(fvi);
        XMapWindow(dpy, child);
        s_glx_child_window = child;
        r->glx_window = (unsigned long)child;
    }

    if (!glXMakeCurrent(dpy, (Window)(uintptr_t)r->glx_window,
                        (GLXContext)r->glx_context)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT,
                              "glx-make-current", "glXMakeCurrent failed", 0);
        return false;
    }

    if (!gladLoadGLLoader(zcsr_glx_load)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "glx-glad-load", "gladLoadGLLoader failed", 0);
        return false;
    }

    zcsr_surface_get_client_size(surface, &r->width, &r->height);
    if (r->width <= 0)  r->width = 800;
    if (r->height <= 0) r->height = 600;
    r->glx_swap_interval_set = -1;
    return true;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    if (!r) return;
    if (r->glx_display) {
        Display* dpy = (Display*)r->glx_display;
        if (r->glx_context) {
            glXMakeCurrent(dpy, None, NULL);
            glXDestroyContext(dpy, (GLXContext)r->glx_context);
            r->glx_context = NULL;
        }
        if (s_glx_child_window) {
            XDestroyWindow(dpy, s_glx_child_window);
            s_glx_child_window = 0;
        }
    }
    r->glx_context = NULL;
    r->glx_fbconfig = NULL;
    r->glx_display = NULL;
    r->glx_window = 0;
    r->width = 0;
    r->height = 0;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    Display* dpy;
    GLXContext ctx;
    if (!r || !r->glx_display || !r->glx_context) return false;
    dpy = (Display*)r->glx_display;
    ctx = (GLXContext)r->glx_context;
    if (glXGetCurrentContext() == ctx &&
        glXGetCurrentDrawable() == (GLXDrawable)(uintptr_t)r->glx_window) {
        return true;
    }
    return glXMakeCurrent(dpy, (Window)(uintptr_t)r->glx_window, ctx) ? true : false;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    int w = 0, h = 0;
    if (!r || !r->surface) return;
    zcsr_surface_get_client_size(r->surface, &w, &h);
    if (w > 0 && h > 0) {
        r->width = w;
        r->height = h;
        if (s_glx_child_window) {
            XMoveResizeWindow((Display*)r->glx_display, s_glx_child_window, 0, 0, w, h);
        }
    }
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    Display* dpy;
    if (!r || !r->glx_display) return;
    dpy = (Display*)r->glx_display;
    glXSwapBuffers(dpy, (Window)(uintptr_t)r->glx_window);
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    Display* dpy;
    const char* exts;
    if (!r || !r->glx_display) return;
    dpy = (Display*)r->glx_display;
    exts = glXQueryExtensionsString(dpy, DefaultScreen(dpy));
    if (!exts) return;

    if (strstr(exts, "GLX_EXT_swap_control")) {
        PFN_glXSwapIntervalEXT set_ext = NULL;
        union { zcsr_gl_proc proc; PFN_glXSwapIntervalEXT fn; } u;
        u.proc = zcsr_gl_resolve("glXSwapIntervalEXT");
        set_ext = u.fn;
        if (set_ext) {
            set_ext(dpy, (GLXDrawable)(uintptr_t)r->glx_window, on ? 1 : 0);
            r->glx_swap_interval_set = on ? 1 : 0;
            return;
        }
    }
    if (strstr(exts, "GLX_MESA_swap_control")) {
        PFN_glXSwapIntervalMESA set_mesa = NULL;
        union { zcsr_gl_proc proc; PFN_glXSwapIntervalMESA fn; } u;
        u.proc = zcsr_gl_resolve("glXSwapIntervalMESA");
        set_mesa = u.fn;
        if (set_mesa) {
            set_mesa(on ? 1u : 0u);
            r->glx_swap_interval_set = on ? 1 : 0;
        }
    }
}

const char* zcsr_gl_platform_backend_name(void) {
    return "glx";
}