/* glrender.c — public API entry points and lifecycle coordination only.
 *
 * Rendering implementation lives in:
 *   glrender_core.c      — shader/program/VAO-VBO-FBO/white-tex/texture CRUD/clear/set_target
 *   glrender_sprite.c    — vertex queue/quad push/draw recording/flush/batch
 *   glrender_instanced.c — instanced program/init/destroy/draw/radix sort/state sort
 *   glrender_light2d_ext.c — Light2D contract impl (MRT G-buffer, state stack, radial/deferred)
 *   glrender_text.c      — 8x8 bitmap font text (ASCII 32-126)
 *   glrender_platform_*.c — Linux GLX / Android EGL / Windows WGL backends
 *   glrender_cocoa.m     — macOS NSOpenGL backend (unchanged)
 *
 * This file owns zcsr_gl_create/destroy (orchestrate platform → core → instanced → light2d
 * init order) and the trivial present/vsync forwarders. Every other public API is implemented
 * directly in the corresponding sub-file above.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"
#include "zcsr/platform_predicates.h"

#include <string.h> /* memset: zero the renderer buffer */

/* MSVC's C headers do not define C11 max_align_t; provide the equivalent
 * fundamental-alignment type for the compile-time check below. */
#if ZCSR_COMPILER_IS_MSVC && !defined(__cplusplus)
typedef union {
    void* p;
    long double ld;
    long long ll;
} max_align_t;
#endif

/* The contract publishes ZCSR_GL_RENDERER_BYTES so hosts stop guessing. If the
 * struct ever outgrows it, fail the build here instead of returning NULL in the
 * field with only "no renderer" to show for it. */
_Static_assert(sizeof(struct zcsr_gl_renderer) <= ZCSR_GL_RENDERER_BYTES,
               "zcsr_gl_renderer outgrew ZCSR_GL_RENDERER_BYTES; update the contract size");
_Static_assert(_Alignof(struct zcsr_gl_renderer) <= _Alignof(max_align_t),
               "renderer alignment exceeds malloc alignment");

size_t zcsr_gl_renderer_bytes_required(void) {
    return sizeof(struct zcsr_gl_renderer);
}

bool zcsr_gl_renderer_failed(const zcsr_gl_renderer* r) {
    return r ? r->render_failed : false;
}

/* ===========================================================================================
 * Lifecycle: platform_init → actual-context validation → capability gate →
 * core_init → instanced_init → l2d_init → frame_init (reverse on failure/destroy)
 * =========================================================================================== */

static const char* zcsr_gl_failure_kind_name(zcsr_gl_platform_failure kind) {
    switch (kind) {
    case ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT: return "display/window-init";
    case ZCSR_GL_PLATFORM_FAIL_CONFIG: return "config/pixel-format";
    case ZCSR_GL_PLATFORM_FAIL_BOOTSTRAP_CONTEXT: return "bootstrap-context";
    case ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT: return "create-context-extension";
    case ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST: return "context-request-rejected";
    case ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT: return "make-current";
    case ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD: return "glad-load";
    case ZCSR_GL_PLATFORM_FAIL_CONTEXT_VALIDATION: return "context-validation";
    case ZCSR_GL_PLATFORM_FAIL_CAPABILITY: return "capability-gate";
    case ZCSR_GL_PLATFORM_FAIL_MODULE_INIT: return "module-init";
    case ZCSR_GL_PLATFORM_FAIL_NONE:
    default: return "unspecified";
    }
}

static void zcsr_gl_log_create_failure(const zcsr_gl_renderer* r,
                                       const char* fallback_stage,
                                       const char* fallback_detail) {
    const char* stage = (r && r->platform_failure_stage)
                            ? r->platform_failure_stage : fallback_stage;
    const char* detail = (r && r->platform_failure_detail)
                             ? r->platform_failure_detail : fallback_detail;
    const char* api = (r && r->expected_api_gles) ? "OpenGL ES" : "OpenGL desktop";
    const char* profile = (r && r->expected_core_profile && !r->expected_api_gles)
                              ? " core" : "";
    zcsr_gl_platform_failure kind = r ? r->platform_failure
                                      : ZCSR_GL_PLATFORM_FAIL_NONE;
    long code = r ? r->platform_failure_code : 0;
    int major = r ? r->expected_version_major : 0;
    int minor = r ? r->expected_version_minor : 0;
    ZCSR_LOG_ERROR("glrender",
        "create failed: backend=%s expected_api=%s requested=%d.%d%s "
        "stage=%s kind=%s detail=%s platform_error=%ld",
        zcsr_gl_platform_backend_name(), api, major, minor, profile,
        stage, zcsr_gl_failure_kind_name(kind), detail, code);
}

zcsr_gl_renderer* zcsr_gl_create(zcsr_surface* surface, void* buffer, size_t bytes) {
    zcsr_gl_renderer* r;
    if (!surface || !buffer || bytes < sizeof(zcsr_gl_renderer)) return 0;
    r = (zcsr_gl_renderer*)buffer;
    memset(r, 0, sizeof(*r));
    r->surface = surface;
    if (!zcsr_gl_platform_init(r, surface)) {
        if (r->platform_failure == ZCSR_GL_PLATFORM_FAIL_NONE) {
            zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                                  "platform-init", "platform init failed", 0);
        }
        zcsr_gl_log_create_failure(r, "platform-init", "platform init failed");
        /* platform_destroy is partial-state safe and idempotent: it releases
         * every handle the leaf recorded and leaves no current context. */
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    /* Final context is current and the base GLAD loader succeeded. Validate
     * the actual API family/version/profile/GLSL before GPU or capability
     * probing and before any renderer module initialization. */
    if (!zcsr_gl_validate_context(r)) {
        zcsr_gl_log_create_failure(r, "context-validation", "actual context validation failed");
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    /* Context is current now: classify GL_VENDOR/GL_RENDERER at runtime. This
     * never selects a vendor path and never fails creation; it makes the actual
     * Mesa driver visible on Intel/AMD iGPU machines. */
    zcsr_gl_detect_gpu(r);
    zcsr_gl_detect_capabilities(r);
    if (!(r->context_is_gles ? r->cap_gles3 : r->cap_core_33)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CAPABILITY,
                              "capability-version", "validated version did not satisfy capability gate", 0);
        zcsr_gl_log_create_failure(r, "capability-version", "capability gate failed");
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    if (!r->cap_float_color) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CAPABILITY,
                              "capability-float-color", "RGBA16F color-renderable FBO probe failed", 0);
        zcsr_gl_log_create_failure(r, "capability-float-color", "RGBA16F unavailable");
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    if (!zcsr_gl_core_init(r)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MODULE_INIT,
                              "core-init", "sprite program/VAO/FBO init failed", 0);
        zcsr_gl_log_create_failure(r, "core-init", "core init failed");
        /* Fail-closed: the renderer-owned context is unshared; destroying it
         * reclaims every partial object without any module GL cleanup calls. */
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    if (!zcsr_gl_instanced_init(r)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MODULE_INIT,
                              "instanced-init", "instanced program/VAO/VBO init failed", 0);
        zcsr_gl_log_create_failure(r, "instanced-init", "instanced init failed");
        /* Creation-phase errors (including terminal OOM/context loss) make no
         * further GL calls and take no module GL destroy path. */
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    if (!zcsr_gl_l2d_init(r)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MODULE_INIT,
                              "light2d-init", "light2d programs/MRT init failed", 0);
        zcsr_gl_log_create_failure(r, "light2d-init", "light2d init failed");
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    /* The unified linear frame is the only Path A/B output. It requires an
     * RGBA16F color attachment; creation fails loudly if the device cannot
     * provide one instead of silently falling back to display-domain writes. */
    if (!zcsr_gl_frame_init(r)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_MODULE_INIT,
                              "frame-init", "linear RGBA16F frame init failed", 0);
        zcsr_gl_log_create_failure(r, "frame-init", "linear frame init failed");
        zcsr_gl_platform_destroy(r);
        memset(r, 0, sizeof(*r));
        return 0;
    }
    return r;
}

bool zcsr_render_backend_available(zcsr_render_backend backend) {
    return backend == ZCSR_RENDER_BACKEND_GPU;
}

zcsr_gl_renderer* zcsr_gl_create_with_backend(zcsr_surface* surface, void* buffer,
                                               size_t bytes, zcsr_render_backend backend) {
    if (backend == ZCSR_RENDER_BACKEND_CPU) {
        ZCSR_LOG_ERROR("glrender", "CPU backend is reserved but not built; only the GPU runtime is available");
        return 0;
    }
    if (backend != ZCSR_RENDER_BACKEND_GPU) {
        ZCSR_LOG_ERROR("glrender", "unknown renderer backend %d", (int)backend);
        return 0;
    }
    return zcsr_gl_create(surface, buffer, bytes);
}

void zcsr_gl_destroy(zcsr_gl_renderer* r) {
    bool gl_cleanup;
    if (!r) return;
    gl_cleanup = zcsr_gl_make_current(r) && !r->render_failed;
    if (gl_cleanup) {
        zcsr_gl_error_report rep = zcsr_gl_drain_errors("teardown preflight");
        if (rep.any) {
            gl_cleanup = false;
        } else if (r->inst_persist_ready) {
            glFinish();
            rep = zcsr_gl_drain_errors("teardown after glFinish");
            if (rep.any) {
                gl_cleanup = false;
            } else {
                zcsr_gl_ring_teardown_gl(r);
            }
        }
    }
    if (gl_cleanup) {
        zcsr_gl_3d_destroy(r);
        zcsr_gl_frame_destroy(r);
        zcsr_gl_l2d_destroy(r);
        zcsr_gl_gpu_timer_destroy(r);
        zcsr_gl_instanced_destroy(r);
        zcsr_gl_core_destroy(r);
    }
    zcsr_gl_platform_destroy(r);
    zcsr_gl_context_state_reset();
    zcsr_gl_gpu_timer_reset();
    memset(r, 0, sizeof(*r));
}

/* ===========================================================================================
 * Trivial forwarders
 * =========================================================================================== */

void zcsr_gl_set_vsync(zcsr_gl_renderer* r, bool on) {
    if (!r) return;
    zcsr_gl_platform_set_vsync(r, on);
}

void zcsr_gl_present(zcsr_gl_renderer* r) {
    if (!r) return;
    if (!zcsr_gl_make_current(r)) return;
    if (r->target == 0) {
        if (!zcsr_gl_frame_encode(r)) {
            ZCSR_LOG_ERROR("glrender", "present: linear frame encode failed");
            return;
        }
    }
    zcsr_gl_swap(r);
    zcsr_gl_inst_advance_frame(r);
}

bool zcsr_gl_read_rgba(zcsr_gl_renderer* r, void* rgba, size_t bytes,
                       int* out_w, int* out_h) {
    size_t need;
    if (!r || !rgba || r->width <= 0 || r->height <= 0) return false;
    need = (size_t)r->width * (size_t)r->height * 4u;
    if (bytes < need) {
        ZCSR_LOG_ERROR("glrender", "read_rgba: short buffer need=%zu bytes=%zu", need, bytes);
        return false;
    }
    if (!zcsr_gl_make_current(r)) {
        ZCSR_LOG_ERROR("glrender", "read_rgba: make_current failed");
        return false;
    }
    if (r->target == 0) {
        if (!zcsr_gl_frame_encode(r)) {
            ZCSR_LOG_ERROR("glrender",
                           "read_rgba: frame encode failed (frame_tex=%u prog=%u lut=%u %dx%d)",
                           r->frame_tex, r->frame_prog, r->l2d_color_lut_tex,
                           r->width, r->height);
            return false;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    } else {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, r->fbo);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, r->target, 0);
        if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            return false;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    while (glGetError() != GL_NO_ERROR) {}
    glReadPixels(0, 0, r->width, r->height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    {
        GLenum err = glGetError();
        if (err != GL_NO_ERROR) {
            ZCSR_LOG_ERROR("glrender", "read_rgba glReadPixels failed (GL error 0x%04x)",
                           (unsigned)err);
            return false;
        }
    }
    if (out_w) *out_w = r->width;
    if (out_h) *out_h = r->height;
    zcsr_gl_inst_advance_frame(r);
    return true;
}
