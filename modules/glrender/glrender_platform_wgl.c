/* glrender_platform_wgl.c — Windows / WGL backend (Desktop OpenGL 3.3 Core).
 *
 * Platform leaf: this translation unit owns the Win32 / WGL headers and the
 * concrete HWND / HDC / HGLRC handles. The shared contract in glrender_internal.h
 * stores those handles as opaque void* slots; this file casts back to the typed
 * WGL handles on store/load. CMake compiles this leaf only for the Windows target.
 */

#include "glrender_internal.h"
#include "glrender_gl.h"

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string.h>

/* WGL extension entry points (the Windows SDK ships no wglext.h): typed locally. */
typedef HGLRC (WINAPI *zcsr_wgl_create_context_attribs_fn)(HDC, HGLRC, const int*);
typedef BOOL (WINAPI *zcsr_wgl_swap_interval_fn)(int);
typedef const char* (WINAPI *zcsr_wgl_get_extensions_fn)(HDC);

#define ZCSR_WGL_CONTEXT_MAJOR_VERSION_ARB   0x2091
#define ZCSR_WGL_CONTEXT_MINOR_VERSION_ARB   0x2092
#define ZCSR_WGL_CONTEXT_PROFILE_MASK_ARB    0x9126
#define ZCSR_WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001

static GLADgenericproc zcsr_wgl_load(const char* name) {
    union { zcsr_gl_proc proc; GLADgenericproc generic; } u;
    u.proc = zcsr_gl_resolve(name);
    return u.generic;
}

/* Platform proc-address resolver for the WGL backend. Rejects the documented
 * sentinel returns of wglGetProcAddress and falls back to the client library. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    PROC p;
    HMODULE gl_module;
    if (!name) return NULL;
    p = wglGetProcAddress(name);
    if (p != NULL && p != (PROC)1 && p != (PROC)2 && p != (PROC)3 && p != (PROC)-1) {
        return (zcsr_gl_proc)p;
    }
    gl_module = GetModuleHandleA("opengl32.dll");
    if (!gl_module) return NULL;
    p = GetProcAddress(gl_module, name);
    if (p == NULL || p == (PROC)1 || p == (PROC)2 || p == (PROC)3 || p == (PROC)-1) {
        return NULL;
    }
    return (zcsr_gl_proc)p;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    if (!r || !r->hdc || !r->ctx) return false;
    HDC hdc = (HDC)r->hdc;
    HGLRC ctx = (HGLRC)r->ctx;
    /* wglMakeCurrent is a driver round-trip; calling it per draw batch dominated
     * the 65-batch submit. If this context/drawable is already current, the
     * GL entry points are valid and the call is a no-op. */
    if (wglGetCurrentContext() == ctx && wglGetCurrentDC() == hdc) return true;
    return wglMakeCurrent(hdc, ctx) == TRUE;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    RECT rect;
    HWND hwnd;
    if (!r || !r->hwnd) return;
    hwnd = (HWND)r->hwnd;
    if (GetClientRect(hwnd, &rect)) {
        r->width = (rect.right - rect.left) > 0 ? (rect.right - rect.left) : 1;
        r->height = (rect.bottom - rect.top) > 0 ? (rect.bottom - rect.top) : 1;
    }
}

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    HWND hwnd;
    HDC hdc;
    PIXELFORMATDESCRIPTOR pfd;
    PIXELFORMATDESCRIPTOR chosen;
    int pf;
    HGLRC tmp;
    HGLRC ctx;
    DWORD last_error;
    zcsr_wgl_get_extensions_fn get_extensions;
    zcsr_wgl_create_context_attribs_fn create33;
    const char* extensions;
    int attribs[] = {
        ZCSR_WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
        ZCSR_WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        ZCSR_WGL_CONTEXT_PROFILE_MASK_ARB, ZCSR_WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0
    };
    if (!r) return false;
    zcsr_gl_platform_expect(r, false, 3, 3, true);
    if (!surface) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wgl-surface", "surface is NULL", 0);
        return false;
    }
    hwnd = (HWND)zcsr_surface_native_handle(surface);
    if (!hwnd) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wgl-window", "native HWND is NULL", 0);
        return false;
    }
    r->hwnd = hwnd;
    hdc = GetDC(hwnd);
    if (!hdc) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "wgl-getdc", "GetDC failed", (long)last_error);
        return false;
    }
    r->hdc = hdc;

    ZeroMemory(&pfd, sizeof(pfd));
    pfd.nSize = sizeof(PIXELFORMATDESCRIPTOR);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    /* The default framebuffer is only the final full-screen encode target,
     * drawn with depth/stencil testing disabled; depth/stencil 0 is
     * intentional. A future normal pass that depth-tests the default
     * framebuffer must update this request. */
    pfd.cDepthBits = 0;
    pfd.cStencilBits = 0;
    pfd.cAlphaBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    pf = ChoosePixelFormat(hdc, &pfd);
    if (!pf) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "wgl-choose-pixel-format", "ChoosePixelFormat failed",
                              (long)last_error);
        return false;
    }
    /* Validate the chosen format in place before the single SetPixelFormat.
     * Never replace the pixel format on an already-configured window DC. */
    ZeroMemory(&chosen, sizeof(chosen));
    chosen.nSize = sizeof(PIXELFORMATDESCRIPTOR);
    if (!DescribePixelFormat(hdc, pf, sizeof(chosen), &chosen)) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "wgl-describe-pixel-format", "DescribePixelFormat failed",
                              (long)last_error);
        return false;
    }
    if ((chosen.dwFlags & (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER)) !=
            (PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER) ||
        chosen.cColorBits < 32 || chosen.cAlphaBits < 8) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "wgl-verify-pixel-format",
                              "pixel format flags or RGBA bit widths do not match request",
                              (long)pf);
        return false;
    }
    if (!SetPixelFormat(hdc, pf, &chosen)) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "wgl-set-pixel-format", "SetPixelFormat failed",
                              (long)last_error);
        return false;
    }

    /* A temporary legacy context is used only to resolve and inspect the WGL
     * extension strings/entries; it is released before the final 3.3 Core
     * context is created. Entries are resolved on every creation attempt. */
    tmp = wglCreateContext(hdc);
    if (!tmp) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_BOOTSTRAP_CONTEXT,
                              "wgl-bootstrap-create", "wglCreateContext failed",
                              (long)last_error);
        return false;
    }
    if (!wglMakeCurrent(hdc, tmp)) {
        last_error = GetLastError();
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_BOOTSTRAP_CONTEXT,
                              "wgl-bootstrap-current", "wglMakeCurrent(bootstrap) failed",
                              (long)last_error);
        return false;
    }
    get_extensions = (zcsr_wgl_get_extensions_fn)
        zcsr_gl_resolve("wglGetExtensionsStringARB");
    if (!get_extensions) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "wgl-extensions-string",
                              "wglGetExtensionsStringARB unavailable", 0);
        return false;
    }
    extensions = get_extensions(hdc);
    if (!extensions ||
        !strstr(extensions, "WGL_ARB_create_context")) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "wgl-extension-check",
                              "WGL_ARB_create_context missing", 0);
        return false;
    }
    if (!strstr(extensions, "WGL_ARB_create_context_profile")) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "wgl-extension-check",
                              "WGL_ARB_create_context_profile missing", 0);
        return false;
    }
    create33 = (zcsr_wgl_create_context_attribs_fn)
        zcsr_gl_resolve("wglCreateContextAttribsARB");
    if (!create33) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
                              "wgl-create-context-attribs",
                              "wglCreateContextAttribsARB entry unavailable", 0);
        return false;
    }
    ctx = create33(hdc, NULL, attribs);
    if (!ctx) {
        last_error = GetLastError();
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(tmp);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "wgl-create-3.3-core",
                              "WGL_ARB_create_context rejected OpenGL 3.3 Core request",
                              (long)last_error);
        return false;
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(tmp);
    if (!wglMakeCurrent(hdc, ctx)) {
        last_error = GetLastError();
        wglDeleteContext(ctx);
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT,
                              "wgl-make-current", "wglMakeCurrent(final) failed",
                              (long)last_error);
        return false;
    }
    r->ctx = ctx;

    if (!gladLoadGLLoader(zcsr_wgl_load)) {
        last_error = GetLastError();
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "wgl-glad-load", "gladLoadGLLoader failed",
                              (long)last_error);
        return false;
    }

    zcsr_gl_update_size(r);
    return true;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    if (!r) return;
    if (r->ctx) {
        HGLRC ctx = (HGLRC)r->ctx;
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(ctx);
        r->ctx = NULL;
    }
    if (r->hdc && r->hwnd) {
        ReleaseDC((HWND)r->hwnd, (HDC)r->hdc);
        r->hdc = NULL;
    }
    r->hwnd = NULL;
    r->width = 0;
    r->height = 0;
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    if (r && r->hdc) SwapBuffers((HDC)r->hdc);
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    zcsr_wgl_swap_interval_fn set_interval;
    if (!r) return;
    set_interval = (zcsr_wgl_swap_interval_fn)zcsr_gl_resolve("wglSwapIntervalEXT");
    if (set_interval) set_interval(on ? 1 : 0);
}

const char* zcsr_gl_platform_backend_name(void) {
    return "wgl";
}