/* macOS / NSOpenGL backend for the GL 3.3 renderer.
 *
 * Compiled ONLY on APPLE (the zcsr_module() CMake function globs *.m there and enables -fobjc-arc).
 * It defines nothing but the platform hooks declared in glrender_internal.h; every platform-
 * independent GL routine (program, VAO/VBO, texture pool, batching, text) stays in glrender.c.
 *
 * The NSOpenGLContext is an Objective-C object that must survive inside the plain-C renderer
 * struct. Under ARC it is handed into the void* slot with __bridge_retained (retained) and handed
 * back with __bridge_transfer on destroy (released). No -release/-retain calls (ARC forbids them).
 */
#import <Cocoa/Cocoa.h>
#import <OpenGL/OpenGL.h>
#include <dlfcn.h>

#include "glrender_internal.h"
#include "glrender_gl.h"

/* Single macOS resolver: POSIX permits the dlsym object/function conversion
 * inside this leaf. The loader callback and module bridge both call it. */
zcsr_gl_proc zcsr_gl_resolve(const char* name) {
    union { void* p; zcsr_gl_proc proc; } u;
    if (!name) return NULL;
    u.p = dlsym(RTLD_DEFAULT, name);
    return u.proc;
}

static GLADgenericproc zcsr_cgl_load(const char* name) {
    union { zcsr_gl_proc proc; GLADgenericproc generic; } u;
    u.proc = zcsr_gl_resolve(name);
    return u.generic;
}

static NSOpenGLContext* zcsr_gl_ctx(zcsr_gl_renderer* r) {
    return (r && r->ctx) ? (__bridge NSOpenGLContext*)r->ctx : nil;
}

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    NSWindow* win;
    NSView* view;
    NSOpenGLPixelFormat* pix;
    NSOpenGLContext* ctx;
    NSOpenGLPixelFormatAttribute attrs[] = {
        NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersion4_1Core,
        NSOpenGLPFAColorSize, 32,
        NSOpenGLPFAAlphaSize, 8,
        NSOpenGLPFADoubleBuffer,
        NSOpenGLPFAAccelerated,
        /* Default framebuffer is only the final full-screen encode target,
         * drawn with depth/stencil testing disabled; depth/stencil 0 is
         * intentional. A future normal pass that depth-tests the default
         * framebuffer must update this request. */
        NSOpenGLPFADepthSize, 0,
        NSOpenGLPFAStencilSize, 0,
        0
    };
    if (!r) return false;
    zcsr_gl_platform_expect(r, false, 4, 1, true);
    r->ctx = NULL;
    if (!surface) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "cocoa-surface", "surface is NULL", 0);
        return false;
    }
    win = (__bridge NSWindow*)zcsr_surface_native_handle(surface);
    if (!win) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "cocoa-window", "NSWindow is NULL", 0);
        return false;
    }
    view = [win contentView];
    if (!view) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "cocoa-view", "NSWindow contentView is nil", 0);
        return false;
    }

    pix = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
    if (!pix) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONFIG,
                              "cocoa-pixel-format",
                              "NSOpenGLProfileVersion4_1Core pixel format unavailable", 0);
        return false;
    }
    ctx = [[NSOpenGLContext alloc] initWithFormat:pix shareContext:nil];
    pix = nil; /* explicit ARC drop of the temporary pixel format */
    if (!ctx) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
                              "cocoa-create-4.1-core",
                              "NSOpenGLContext 4.1 Core creation failed", 0);
        return false;
    }
    [ctx setView:view];
    [ctx makeCurrentContext];

    if (!gladLoadGLLoader(zcsr_cgl_load)) {
        [NSOpenGLContext clearCurrentContext];
        [ctx setView:nil];
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "cocoa-glad-load", "gladLoadGLLoader failed", 0);
        return false;
    }

    r->ctx = (__bridge_retained void*)ctx;
    zcsr_gl_update_size(r);
    return true;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    NSOpenGLContext* ctx;
    if (!r) return;
    /* Always clear the current context, including partial-init failure paths. */
    [NSOpenGLContext clearCurrentContext];
    ctx = zcsr_gl_ctx(r);
    if (ctx) {
        [ctx setView:nil];
    }
    if (r->ctx) {
        ctx = (__bridge_transfer NSOpenGLContext*)r->ctx; /* ARC releases at scope end */
        r->ctx = NULL;
        (void)ctx;
    }
    r->width = 0;
    r->height = 0;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    NSOpenGLContext* ctx = zcsr_gl_ctx(r);
    if (!ctx) return false;
    /* makeCurrentContext is a round-trip; skip it when already current. */
    if ([NSOpenGLContext currentContext] == ctx) return true;
    [ctx makeCurrentContext];
    return true;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    NSWindow* win;
    NSView* view;
    NSRect bounds;
    NSRect backing;
    int old_w;
    int old_h;
    if (!r || !r->surface) return;
    win = (__bridge NSWindow*)zcsr_surface_native_handle(r->surface);
    view = [win contentView];
    if (!view) return;
    bounds = [view bounds];
    /* OpenGL drawables are in backing pixels, not points. On a Retina display
     * using bounds directly would render at half resolution and make
     * glReadPixels disagree with the viewport. */
    backing = [view convertRectToBacking:bounds];
    old_w = r->width;
    old_h = r->height;
    r->width = backing.size.width > 0 ? (int)backing.size.width : 1;
    r->height = backing.size.height > 0 ? (int)backing.size.height : 1;
    if (r->width != old_w || r->height != old_h) {
        NSOpenGLContext* ctx = zcsr_gl_ctx(r);
        if (ctx) [ctx update];
    }
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    [zcsr_gl_ctx(r) flushBuffer];
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    NSOpenGLContext* ctx = zcsr_gl_ctx(r);
    GLint interval;
    if (!ctx) return;
    interval = on ? 1 : 0;
    [ctx setValues:&interval forParameter:NSOpenGLCPSwapInterval];
}

const char* zcsr_gl_platform_backend_name(void) {
    return "cgl";
}