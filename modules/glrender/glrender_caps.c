#include "zcsr/platform_predicates.h"
/* glrender_caps.c — runtime GL capability gate and actual-context validation.
 *
 * Probed once while the context is current. Validation happens before GPU
 * identification and any renderer module init: it confirms the actual API
 * family, integer GL version, desktop core profile and GLSL version from the
 * current context. The RGBA16F check remains a real FBO completeness probe,
 * not a driver-string guess.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"

#include <string.h>

/* The vendored loader intentionally carries only the constants the renderer
 * already used. These are core GL 3.0/3.3 enums; numeric fallbacks keep the
 * capability probe independent of optional SDK headers. */
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821C
#endif
#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS 0x8CDF
#endif
#ifndef GL_MAX_DRAW_BUFFERS
#define GL_MAX_DRAW_BUFFERS 0x8824
#endif
#ifndef GL_SRGB8_ALPHA8
#define GL_SRGB8_ALPHA8 0x8C43
#endif
#ifndef GL_MAX_TEXTURE_SIZE
#define GL_MAX_TEXTURE_SIZE 0x0D33
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_EXTENSIONS
#define GL_EXTENSIONS 0x1F03
#endif
#ifndef GL_NUM_EXTENSIONS
#define GL_NUM_EXTENSIONS 0x821D
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK 0x9126
#endif
#ifndef GL_CONTEXT_CORE_PROFILE_BIT
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001
#endif
#ifndef GL_CONTEXT_COMPATIBILITY_PROFILE_BIT
#define GL_CONTEXT_COMPATIBILITY_PROFILE_BIT 0x00000002
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif

typedef const unsigned char* (GLAPIENTRY *zcsr_pfn_get_stringi)(GLenum, GLuint);

/* zcsr_gl_resolve() is implemented by the active platform leaf (WGL / EGL /
 * GLX / Cocoa / headless); see glrender_gl.h. This TU only consumes it. */

/* Actual-context state for the current renderer/context lifecycle. It is
 * populated only by zcsr_gl_validate_context() from real GL queries and
 * cleared by zcsr_gl_context_state_reset(); there is no platform-macro
 * fallback and no process-level capability cache. */
static bool s_context_gles = false;
static int  s_context_major = 0;
static int  s_context_minor = 0;
static bool s_context_validated = false;

/* Per-context module-local resolver slot for glGetStringi (not loaded by the
 * vendored GLAD floor). Re-resolved once for each renderer creation and
 * cleared with the context; never a macOS-specific entry source. */
static bool s_get_stringi_tried = false;
static bool s_get_stringi_valid = false;
static zcsr_pfn_get_stringi s_get_stringi = NULL;

void zcsr_gl_context_state_reset(void) {
    s_context_gles = false;
    s_context_major = 0;
    s_context_minor = 0;
    s_context_validated = false;
    s_get_stringi_tried = false;
    s_get_stringi_valid = false;
    s_get_stringi = NULL;
}

/* Family recognition only from GL_VERSION: "OpenGL ES " is GLES, anything else
 * is desktop GL. Parses only the leading major to refuse pre-3.0 contexts
 * before querying GL_MAJOR_VERSION, which is invalid on legacy profiles. */
static bool zcsr_gl_version_identify(const char* version, bool* out_gles,
                                     int* out_floor_major) {
    const char* p;
    int major = 0;
    bool gles = false;
    if (out_gles) *out_gles = false;
    if (out_floor_major) *out_floor_major = 0;
    if (!version) return false;
    p = version;
    if (strncmp(p, "OpenGL ES ", 10) == 0) {
        gles = true;
        p += 10;
    }
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') {
        major = major * 10 + (*p - '0');
        ++p;
        if (major > 100000) return false;
    }
    if (out_gles) *out_gles = gles;
    if (out_floor_major) *out_floor_major = major;
    return true;
}

/* Authoritative version reading: API family first, then integer GL_MAJOR_VERSION
 * and GL_MINOR_VERSION. The GL_VERSION string is never the major/minor source. */
static bool zcsr_gl_read_integer_version(bool* out_gles, int* out_major, int* out_minor) {
    const char* version = (const char*)glGetString(GL_VERSION);
    bool gles = false;
    int floor_major = 0;
    GLint major = 0;
    GLint minor = 0;
    if (!zcsr_gl_version_identify(version, &gles, &floor_major)) return false;
    if (floor_major < 3) return false;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || minor < 0 || major > 100 || minor > 100) return false;
    if (out_gles) *out_gles = gles;
    if (out_major) *out_major = (int)major;
    if (out_minor) *out_minor = (int)minor;
    return true;
}

/* Internal helper kept for the capability probe: family first + integer version
 * primary, no platform-macro fallback and no desktop fallback on parse failure. */
static bool zcsr_gl_parse_version(bool* out_gles, int* out_major, int* out_minor) {
    if (out_gles) *out_gles = false;
    if (out_major) *out_major = 0;
    if (out_minor) *out_minor = 0;
    return zcsr_gl_read_integer_version(out_gles, out_major, out_minor);
}

bool zcsr_gl_context_is_gles(void) {
    return s_context_validated ? s_context_gles : false;
}

/* Parse GL_SHADING_LANGUAGE_VERSION. Desktop values are "3.30", "4.10", ...;
 * GLES values are "OpenGL ES GLSL ES 3.00/3.10/3.20...". A one-digit minor
 * ("3.3") is normalized as 3.30 so it is not misread as 3.03. */
static bool zcsr_gl_parse_glsl_version(const char* text, bool gles,
                                       int* out_major, int* out_minor) {
    const char* p;
    int major = 0;
    int minor = 0;
    int minor_digits = 0;
    if (out_major) *out_major = 0;
    if (out_minor) *out_minor = 0;
    if (!text) return false;
    p = text;
    if (gles) {
        static const char prefix[] = "OpenGL ES GLSL ES ";
        if (strncmp(p, prefix, sizeof(prefix) - 1u) != 0) return false;
        p += sizeof(prefix) - 1u;
    } else {
        if (strstr(p, "OpenGL ES") != NULL) return false;
        while (*p == ' ' || *p == '\t') ++p;
    }
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') {
        major = major * 10 + (*p - '0');
        ++p;
        if (major > 100000) return false;
    }
    if (*p != '.') return false;
    ++p;
    if (*p < '0' || *p > '9') return false;
    while (*p >= '0' && *p <= '9') {
        minor = minor * 10 + (*p - '0');
        ++minor_digits;
        ++p;
        if (minor_digits > 4) return false;
    }
    if (minor_digits == 1) minor *= 10;
    if (out_major) *out_major = major;
    if (out_minor) *out_minor = minor;
    return true;
}

static bool zcsr_gl_validate_fail(zcsr_gl_renderer* r, const char* stage,
                                  const char* detail) {
    zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_CONTEXT_VALIDATION,
                          stage, detail, 0);
    return false;
}

bool zcsr_gl_validate_context(zcsr_gl_renderer* r) {
    const char* version;
    const char* glsl;
    bool actual_gles = false;
    int floor_major = 0;
    GLint major = 0, minor = 0;
    int glsl_major = 0, glsl_minor = 0;

    zcsr_gl_context_state_reset();
    zcsr_gl_gpu_timer_reset();
    if (!r) return false;

    r->context_validated = false;
    r->context_is_gles = false;
    r->context_version_major = 0;
    r->context_version_minor = 0;
    r->context_glsl_major = 0;
    r->context_glsl_minor = 0;
    r->context_core_profile = false;

    if (r->expected_version_major < 3 || r->expected_version_minor < 0) {
        return zcsr_gl_validate_fail(r, "context-validate-platform",
                                     "platform did not declare expected API/version");
    }

    version = (const char*)glGetString(GL_VERSION);
    if (!version || !zcsr_gl_version_identify(version, &actual_gles, &floor_major)) {
        return zcsr_gl_validate_fail(r, "context-validate-family",
                                     "GL_VERSION missing or unrecognized");
    }
    if (actual_gles != r->expected_api_gles) {
        return zcsr_gl_validate_fail(r, "context-validate-family",
                                     "actual API family differs from platform expectation");
    }
    if (floor_major < 3) {
        return zcsr_gl_validate_fail(r, "context-validate-version",
                                     "reported version is below the 3.0 floor");
    }

    /* The family is confirmed and >=3.0, so the integer queries are legal and
     * authoritative; failure is fatal, never assumed to succeed. */
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || minor < 0 || major > 100 || minor > 100) {
        return zcsr_gl_validate_fail(r, "context-validate-version",
                                     "GL_MAJOR_VERSION/GL_MINOR_VERSION query failed");
    }
    if (major < r->expected_version_major ||
        (major == r->expected_version_major && minor < r->expected_version_minor)) {
        return zcsr_gl_validate_fail(r, "context-validate-version",
                                     "actual GL version is below platform minimum");
    }

    if (actual_gles) {
        /* GLES has no desktop core-profile query; do not issue it. */
        r->context_core_profile = false;
        glsl = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
        if (!zcsr_gl_parse_glsl_version(glsl, true, &glsl_major, &glsl_minor)) {
            return zcsr_gl_validate_fail(r, "context-validate-glsl",
                                         "GLSL ES version string missing or malformed");
        }
        if (glsl_major < 3) {
            return zcsr_gl_validate_fail(r, "context-validate-glsl",
                                         "GLSL ES version is below 3.00");
        }
    } else {
        GLint profile = 0;
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK, &profile);
        if (!(profile & GL_CONTEXT_CORE_PROFILE_BIT) ||
            (profile & GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)) {
            return zcsr_gl_validate_fail(r, "context-validate-profile",
                                         "desktop core profile is required (compatibility refused)");
        }
        r->context_core_profile = true;
        glsl = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
        if (!zcsr_gl_parse_glsl_version(glsl, false, &glsl_major, &glsl_minor)) {
            return zcsr_gl_validate_fail(r, "context-validate-glsl",
                                         "desktop GLSL version string missing or malformed");
        }
        if (glsl_major < 3 || (glsl_major == 3 && glsl_minor < 30)) {
            return zcsr_gl_validate_fail(r, "context-validate-glsl",
                                         "desktop GLSL version is below 3.30");
        }
        /* One uniform resolver slot for this context (never a macOS special). */
        s_get_stringi_tried = true;
        s_get_stringi = (zcsr_pfn_get_stringi)zcsr_gl_resolve("glGetStringi");
        s_get_stringi_valid = (s_get_stringi != NULL);
        if (!s_get_stringi_valid) {
            return zcsr_gl_validate_fail(r, "context-validate-extensions",
                                         "glGetStringi entry unavailable in desktop core context");
        }
    }

    r->context_is_gles = actual_gles;
    r->context_version_major = (int)major;
    r->context_version_minor = (int)minor;
    r->context_glsl_major = glsl_major;
    r->context_glsl_minor = glsl_minor;
    r->context_validated = true;

    s_context_gles = actual_gles;
    s_context_major = (int)major;
    s_context_minor = (int)minor;
    s_context_validated = true;

    ZCSR_LOG_INFO("gl", "context validated: api=%s version=%d.%d profile=%s GLSL=%d.%02d",
                  actual_gles ? "OpenGL ES" : "OpenGL desktop",
                  (int)major, (int)minor,
                  actual_gles ? "es" : (r->context_core_profile ? "core" : "none"),
                  glsl_major, glsl_minor);
    return true;
}

bool zcsr_gl_has_extension(const char* name) {
    GLint ext_count = 0;
    GLint i;
    if (!name) return false;

    if (zcsr_gl_context_is_gles()) {
        /* GLES keeps the legacy GL_EXTENSIONS string query valid. */
        const char* exts = (const char*)glGetString(GL_EXTENSIONS);
        const char* p;
        size_t name_len;
        if (!exts) return false;
        name_len = strlen(name);
        p = exts;
        while (*p) {
            size_t n = 0;
            while (p[n] != '\0' && p[n] != ' ') ++n;
            if (n == name_len && strncmp(p, name, n) == 0) return true;
            p += n;
            while (*p == ' ') ++p;
        }
        return false;
    }

    /* Desktop core >= 3.2: glGetString(GL_EXTENSIONS) is an invalid enum and
     * raises GL_INVALID_ENUM; enumerate with the per-context glGetStringi slot. */
    if (!s_get_stringi_valid || !s_get_stringi) {
        if (!s_get_stringi_tried) {
            s_get_stringi_tried = true;
            s_get_stringi = (zcsr_pfn_get_stringi)zcsr_gl_resolve("glGetStringi");
            s_get_stringi_valid = (s_get_stringi != NULL);
        }
        if (!s_get_stringi_valid || !s_get_stringi) return false;
    }
    glGetIntegerv(GL_NUM_EXTENSIONS, &ext_count);
    for (i = 0; i < ext_count; ++i) {
        const char* e = (const char*)s_get_stringi(GL_EXTENSIONS, (GLuint)i);
        if (e && strcmp(e, name) == 0) return true;
    }
    return false;
}

/* Ruling 9 admission condition 1, API family first:
 * desktop GL >= 4.4 or GL_ARB_buffer_storage; GLES >= 3.1 AND
 * GL_EXT_buffer_storage advertised. A failed actual-version query is false,
 * never a desktop/GLES guess. */
bool zcsr_gl_has_buffer_storage(void) {
    bool gles = false;
    int major = 0, minor = 0;
    if (!zcsr_gl_parse_version(&gles, &major, &minor)) {
        return false;
    }
    if (gles) {
        return (major > 3 || (major == 3 && minor >= 1)) &&
               zcsr_gl_has_extension("GL_EXT_buffer_storage");
    }
    return (major > 4 || (major == 4 && minor >= 4)) ||
           zcsr_gl_has_extension("GL_ARB_buffer_storage");
}

static bool zcsr_gl_probe_color_format(GLenum internal_format, GLenum type) {
    GLuint tex = 0;
    GLuint fbo = 0;
    GLint previous_fbo = 0;
    GLenum status;
    bool ok = false;

    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous_fbo);
    glGenTextures(1, &tex);
    if (tex == 0) return false;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal_format, 1, 1, 0,
                 GL_RGBA, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glGenFramebuffers(1, &fbo);
    if (fbo != 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, tex, 0);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        ok = (status == GL_FRAMEBUFFER_COMPLETE);
        glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previous_fbo);
        glDeleteFramebuffers(1, &fbo);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &tex);
    return ok;
}

void zcsr_gl_detect_capabilities(zcsr_gl_renderer* r) {
    int major = 0;
    int minor = 0;
    bool gles = false;
    GLint max_attachments = 0;
    GLint max_draw_buffers = 0;

    if (r == NULL) return;
    r->caps_probed = false;
    r->cap_core_33 = false;
    r->cap_gles3 = false;
    r->cap_float_color = false;
    r->cap_srgb8_color = false;
    r->cap_max_color_attachments = 0;
    r->cap_max_draw_buffers = 0;
    r->cap_gpu_timer_report = false;
    r->cap_base_instance_report = false;
    r->cap_indirect_report = false;
    r->cap_max_texture_size_report = 0;
    r->cap_max_msaa_samples_report = 0;
    r->cap_max_anisotropy_report = 0.0f;
    r->cap_linear_workflow_report = false;

    /* The validated actual-context result is the primary source; the helper
     * independently uses the same family-first + integer-version chain. */
    if (r->context_validated) {
        gles = r->context_is_gles;
        major = r->context_version_major;
        minor = r->context_version_minor;
    } else if (!zcsr_gl_parse_version(&gles, &major, &minor)) {
        ZCSR_LOG_ERROR("glrender", "caps: actual context version query failed");
        return;
    }
    if (gles) {
        r->cap_gles3 = (major > 3 || (major == 3 && minor >= 0));
        r->cap_core_33 = false;
    } else {
        r->cap_core_33 = (major > 3 || (major == 3 && minor >= 3));
        r->cap_gles3 = false;
    }

    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &max_attachments);
    glGetIntegerv(GL_MAX_DRAW_BUFFERS, &max_draw_buffers);
    r->cap_max_color_attachments = (int)max_attachments;
    r->cap_max_draw_buffers = (int)max_draw_buffers;
    r->cap_float_color = zcsr_gl_probe_color_format(GL_RGBA16F, GL_HALF_FLOAT);
    r->cap_srgb8_color = zcsr_gl_probe_color_format(GL_SRGB8_ALPHA8, GL_UNSIGNED_BYTE);

    /* ---- F4 pure reporting probes (no path selection); per-renderer ---- */
    {
        GLint tex_size = 0;
        GLint msaa = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &tex_size);
        glGetIntegerv(GL_MAX_SAMPLES, &msaa);
        r->cap_max_texture_size_report = (int)tex_size;
        r->cap_max_msaa_samples_report = (int)msaa;
    }
    if (gles) {
        r->cap_gpu_timer_report = zcsr_gl_has_extension("GL_EXT_disjoint_timer_query");
        r->cap_base_instance_report = zcsr_gl_has_extension("GL_EXT_base_instance");
        r->cap_indirect_report = zcsr_gl_has_extension("GL_EXT_draw_indirect");
    } else {
        /* Desktop: GL_TIME_ELAPSED, base instance (4.2) and indirect draw (4.0)
         * are core above those versions; otherwise report the ARB extension. */
        r->cap_gpu_timer_report = r->cap_core_33;
        r->cap_base_instance_report = (major > 4 || (major == 4 && minor >= 2)) ||
                                      zcsr_gl_has_extension("GL_ARB_base_instance");
        r->cap_indirect_report = (major >= 4) ||
                                 zcsr_gl_has_extension("GL_ARB_draw_indirect");
    }
    if (zcsr_gl_has_extension("GL_EXT_texture_filter_anisotropic")) {
        GLfloat aniso = 0.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &aniso);
        r->cap_max_anisotropy_report = aniso;
    } else {
        r->cap_max_anisotropy_report = 0.0f;
    }
    /* Ruling 8 / C1: the linear RGBA16F frame + encode pass exists only in the
     * LINEAR_HDR color tier. DIRECT_SRGB writes the default framebuffer
     * directly, so reporting a linear workflow there would be a false capability.
     * Decided at compile time by the same ZCSR_COLOR_TIER macro as the shaders. */
#if ZCSR_COLOR_TIER == ZCSR_COLOR_OPT_DIRECT_SRGB
    r->cap_linear_workflow_report = false;
#else
    r->cap_linear_workflow_report = true;
#endif

    r->caps_probed = true;

    ZCSR_LOG_INFO("gl",
                  "caps: gl=%d.%d core33=%s gles3=%s float_color=%s "
                  "srgb8_color=%s mrt4=%s max_color_attachments=%d "
                  "max_draw_buffers=%d gpu_timer=%s base_instance=%s "
                  "indirect=%s tex_max=%d msaa_max=%d aniso_max=%.1f linear=%s",
                  major, minor,
                  r->cap_core_33 ? "yes" : "no",
                  r->cap_gles3 ? "yes" : "no",
                  r->cap_float_color ? "yes" : "no",
                  r->cap_srgb8_color ? "yes" : "no",
                  (max_attachments >= 4 && max_draw_buffers >= 4) ? "yes" : "no",
                  (int)max_attachments, (int)max_draw_buffers,
                  r->cap_gpu_timer_report ? "yes" : "no",
                  r->cap_base_instance_report ? "yes" : "no",
                  r->cap_indirect_report ? "yes" : "no",
                  r->cap_max_texture_size_report, r->cap_max_msaa_samples_report,
                  (double)r->cap_max_anisotropy_report,
                  r->cap_linear_workflow_report ? "yes" : "no");
}

bool zcsr_gl_query_capabilities(const zcsr_gl_renderer* r,
                                zcsr_gl_capabilities* out) {
    if (r == NULL || out == NULL || !r->caps_probed) return false;
    memset(out, 0, sizeof(*out));
    out->core_33 = r->cap_core_33;
    out->gles3 = r->cap_gles3;
    out->float_color_buffer = r->cap_float_color;
    out->srgb8_color_buffer = r->cap_srgb8_color;
    out->max_color_attachments = r->cap_max_color_attachments;
    out->max_draw_buffers = r->cap_max_draw_buffers;
    out->mrt4 = out->max_color_attachments >= 4 && out->max_draw_buffers >= 4;
    out->gpu_timer_available = r->cap_gpu_timer_report;
    out->instanced_base_instance = r->cap_base_instance_report;
    out->indirect_draw = r->cap_indirect_report;
    out->max_texture_size = r->cap_max_texture_size_report;
    out->max_msaa_samples = r->cap_max_msaa_samples_report;
    out->max_anisotropy = r->cap_max_anisotropy_report;
    out->linear_workflow = r->cap_linear_workflow_report;
    return true;
}