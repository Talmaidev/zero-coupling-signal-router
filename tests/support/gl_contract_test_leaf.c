/* Test-only platform leaf and GL function-pointer double.
 * See gl_contract_test_leaf.h. Compiled into test executables only. */

#if defined(_WIN32)
#  ifndef WINGDIAPI
#    define WINGDIAPI
#  endif
#endif

#include "gl_contract_test_leaf.h"
#include "glrender_internal.h"
#include "glrender_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_MAX_COLOR_ATTACHMENTS
#define GL_MAX_COLOR_ATTACHMENTS 0x8CDFu
#endif
#ifndef GL_MAX_DRAW_BUFFERS
#define GL_MAX_DRAW_BUFFERS 0x8824u
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57u
#endif
#ifndef GL_MAX_TEXTURE_SIZE
#define GL_MAX_TEXTURE_SIZE 0x0D33u
#endif
#ifndef GL_MAX_VIEWPORT_DIMS
#define GL_MAX_VIEWPORT_DIMS 0x0D3Au
#endif
#ifndef GL_MAX_TEXTURE_IMAGE_UNITS
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872u
#endif
#ifndef GL_MAX_VERTEX_ATTRIBS
#define GL_MAX_VERTEX_ATTRIBS 0x8869u
#endif
#ifndef GL_NUM_EXTENSIONS
#define GL_NUM_EXTENSIONS 0x821Du
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821Bu
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821Cu
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8Cu
#endif
#ifndef GL_CONTEXT_PROFILE_MASK
#define GL_CONTEXT_PROFILE_MASK 0x9126u
#endif
#ifndef GL_CONTEXT_CORE_PROFILE_BIT
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001u
#endif
#ifndef GL_CONTEXT_COMPATIBILITY_PROFILE_BIT
#define GL_CONTEXT_COMPATIBILITY_PROFILE_BIT 0x00000002u
#endif
#ifndef GL_COLOR_CLEAR_VALUE
#define GL_COLOR_CLEAR_VALUE 0x0C22u
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57u
#endif

#define TEST_GL_MAX_EVENTS 16384u
#define TEST_GL_MAX_ERRORS 64u
#define TEST_GL_MAX_MISSING 16u
#define TEST_GL_MAX_SYNCS 256u

typedef struct test_gl_sync_obj {
    unsigned id;
    bool deleted;
} test_gl_sync_obj;

static test_gl_event g_events[TEST_GL_MAX_EVENTS];
static size_t g_event_count;
static size_t g_event_dropped;
static size_t g_call_count;

static GLenum g_error_queue[TEST_GL_MAX_ERRORS];
static size_t g_error_head;
static size_t g_error_tail;

static char g_version_string[128] = "4.6.0 (ZCSR test double)";
static char g_extensions_string[512] =
    "GL_ARB_buffer_storage GL_EXT_buffer_storage GL_EXT_color_buffer_float "
    "GL_EXT_color_buffer_half_float GL_ARB_texture_filter_anisotropic";
static char g_renderer_string[128] = "ZCSR test-double renderer";
static char g_vendor_string[128] = "ZCSR test-double vendor";
static char g_glsl_string[128] = "4.60";
static GLint g_context_major = 4;
static GLint g_context_minor = 6;
static GLenum g_context_profile_mask = GL_CONTEXT_CORE_PROFILE_BIT;

static char g_missing_names[TEST_GL_MAX_MISSING][96];
static size_t g_missing_count;

static GLenum g_buffer_storage_error;
static bool g_map_range_null;
static GLenum g_map_range_error;
static bool g_fence_sync_null;
static GLenum g_client_wait_status = GL_ALREADY_SIGNALED;
static GLenum g_post_finish_error;
static bool g_finish_seen_for_error;
static GLsizeiptr g_buffer_data_fail_size;
static GLenum g_buffer_data_fail_error;
static GLenum g_framebuffer_status = GL_FRAMEBUFFER_COMPLETE;

static void* g_map_ptr;
static size_t g_map_size;
static test_gl_sync_obj g_sync_pool[TEST_GL_MAX_SYNCS];
static unsigned g_sync_next;

static unsigned g_next_vao = 1;
static unsigned g_next_buffer = 1;
static unsigned g_next_texture = 1;
static unsigned g_next_framebuffer = 1;
static unsigned g_next_renderbuffer = 1;
static unsigned g_next_program = 1;
static unsigned g_next_shader = 1;
static unsigned g_next_query = 1;
static unsigned g_next_uniform = 1;

static unsigned g_platform_init_calls;
static unsigned g_platform_destroy_calls;
static unsigned g_platform_make_current_calls;
static unsigned g_platform_swap_calls;
static unsigned g_platform_set_vsync_calls;
static bool g_platform_init_result = true;
static bool g_platform_make_current_result = true;

static void record_event(test_gl_event_kind kind, uint64_t a, uint64_t b,
                         uint64_t c, uint64_t d, const void* ptr) {
    ++g_call_count;
    if (g_event_count >= TEST_GL_MAX_EVENTS) {
        ++g_event_dropped;
        return;
    }
    g_events[g_event_count].kind = kind;
    g_events[g_event_count].a = a;
    g_events[g_event_count].b = b;
    g_events[g_event_count].c = c;
    g_events[g_event_count].d = d;
    g_events[g_event_count].ptr = ptr;
    ++g_event_count;
}

static void push_error(GLenum code) {
    if (code == GL_NO_ERROR) return;
    if ((g_error_tail + 1u) % TEST_GL_MAX_ERRORS == g_error_head) return;
    g_error_queue[g_error_tail] = code;
    g_error_tail = (g_error_tail + 1u) % TEST_GL_MAX_ERRORS;
}

static bool pop_error(GLenum* out) {
    if (g_error_head == g_error_tail) return false;
    *out = g_error_queue[g_error_head];
    g_error_head = (g_error_head + 1u) % TEST_GL_MAX_ERRORS;
    return true;
}

static size_t extension_token_count(void) {
    const char* p = g_extensions_string;
    size_t n = 0;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
        if (!*p) break;
        ++n;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') ++p;
    }
    return n;
}

static bool name_is_missing(const char* name) {
    size_t i;
    if (!name) return false;
    for (i = 0; i < g_missing_count; ++i) {
        if (strcmp(g_missing_names[i], name) == 0) return true;
    }
    return false;
}

void test_gl_reset(void) {
    if (g_map_ptr) {
        free(g_map_ptr);
        g_map_ptr = NULL;
        g_map_size = 0;
    }
    memset(g_events, 0, sizeof(g_events));
    g_event_count = 0;
    g_event_dropped = 0;
    g_call_count = 0;
    g_error_head = 0;
    g_error_tail = 0;
    strcpy(g_version_string, "4.6.0 (ZCSR test double)");
    strcpy(g_extensions_string,
           "GL_ARB_buffer_storage GL_EXT_buffer_storage GL_EXT_color_buffer_float "
           "GL_EXT_color_buffer_half_float GL_ARB_texture_filter_anisotropic");
    strcpy(g_renderer_string, "ZCSR test-double renderer");
    strcpy(g_vendor_string, "ZCSR test-double vendor");
    strcpy(g_glsl_string, "4.60");
    g_context_major = 4;
    g_context_minor = 6;
    g_context_profile_mask = GL_CONTEXT_CORE_PROFILE_BIT;
    memset(g_missing_names, 0, sizeof(g_missing_names));
    g_missing_count = 0;
    g_buffer_storage_error = 0;
    g_map_range_null = false;
    g_map_range_error = 0;
    g_fence_sync_null = false;
    g_client_wait_status = GL_ALREADY_SIGNALED;
    g_post_finish_error = 0;
    g_finish_seen_for_error = false;
    g_buffer_data_fail_size = 0;
    g_buffer_data_fail_error = 0;
    g_framebuffer_status = GL_FRAMEBUFFER_COMPLETE;
    memset(g_sync_pool, 0, sizeof(g_sync_pool));
    g_sync_next = 0;
    g_next_vao = 1;
    g_next_buffer = 1;
    g_next_texture = 1;
    g_next_framebuffer = 1;
    g_next_renderbuffer = 1;
    g_next_program = 1;
    g_next_shader = 1;
    g_next_query = 1;
    g_next_uniform = 1;
    g_platform_init_calls = 0;
    g_platform_destroy_calls = 0;
    g_platform_make_current_calls = 0;
    g_platform_swap_calls = 0;
    g_platform_set_vsync_calls = 0;
    g_platform_init_result = true;
    g_platform_make_current_result = true;
}

void test_gl_reset_events(void) {
    g_event_count = 0;
    g_event_dropped = 0;
    g_call_count = 0;
}

size_t test_gl_call_count(void) { return g_call_count; }
size_t test_gl_event_count(void) { return g_event_count; }
const test_gl_event* test_gl_event_at(size_t index) {
    if (index >= g_event_count) return NULL;
    return &g_events[index];
}

size_t test_gl_count_events(test_gl_event_kind kind) {
    size_t i, n = 0;
    for (i = 0; i < g_event_count; ++i) {
        if (g_events[i].kind == kind) ++n;
    }
    return n;
}

size_t test_gl_count_events_from(test_gl_event_kind kind, size_t start_index) {
    size_t i, n = 0;
    for (i = start_index; i < g_event_count; ++i) {
        if (g_events[i].kind == kind) ++n;
    }
    return n;
}

size_t test_gl_find_first(test_gl_event_kind kind, size_t start_index) {
    size_t i;
    for (i = start_index; i < g_event_count; ++i) {
        if (g_events[i].kind == kind) return i;
    }
    return SIZE_MAX;
}

size_t test_gl_find_last(test_gl_event_kind kind) {
    size_t i = g_event_count;
    while (i > 0) {
        --i;
        if (g_events[i].kind == kind) return i;
    }
    return SIZE_MAX;
}

static void parse_leading_version_numbers(const char* text, GLint* major, GLint* minor) {
    const char* p = text ? text : "";
    int mj = 0, mn = 0;
    while (*p && (*p < '0' || *p > '9')) ++p;
    while (*p >= '0' && *p <= '9') {
        mj = mj * 10 + (*p - '0');
        ++p;
    }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') {
            mn = mn * 10 + (*p - '0');
            ++p;
        }
    }
    if (major) *major = mj;
    if (minor) *minor = mn;
}

void test_gl_set_version_strings(const char* version, const char* extensions) {
    bool gles = false;
    if (version) {
        snprintf(g_version_string, sizeof(g_version_string), "%s", version);
        gles = strstr(version, "OpenGL ES") != NULL;
        parse_leading_version_numbers(version, &g_context_major, &g_context_minor);
    }
    if (extensions) {
        snprintf(g_extensions_string, sizeof(g_extensions_string), "%s", extensions);
    }
    if (gles) {
        snprintf(g_glsl_string, sizeof(g_glsl_string), "OpenGL ES GLSL ES %d.%02d",
                 (int)g_context_major, (int)g_context_minor * 10);
        g_context_profile_mask = 0;
    } else if (version) {
        snprintf(g_glsl_string, sizeof(g_glsl_string), "%d.%02d",
                 (int)g_context_major, (int)g_context_minor * 10);
        g_context_profile_mask = GL_CONTEXT_CORE_PROFILE_BIT;
    }
}

void test_gl_set_shader_version_string(const char* glsl_version) {
    if (glsl_version) {
        snprintf(g_glsl_string, sizeof(g_glsl_string), "%s", glsl_version);
    }
}

void test_gl_set_context_version(GLint major, GLint minor, GLenum profile_mask) {
    g_context_major = major;
    g_context_minor = minor;
    g_context_profile_mask = profile_mask;
}

void test_gl_set_renderer_string(const char* renderer) {
    if (renderer) snprintf(g_renderer_string, sizeof(g_renderer_string), "%s", renderer);
}

void test_gl_set_missing_proc(const char* name, bool missing) {
    size_t i;
    if (!name) return;
    for (i = 0; i < g_missing_count; ++i) {
        if (strcmp(g_missing_names[i], name) == 0) {
            if (!missing) {
                g_missing_names[i][0] = '\0';
            }
            return;
        }
    }
    if (missing && g_missing_count < TEST_GL_MAX_MISSING) {
        snprintf(g_missing_names[g_missing_count], sizeof(g_missing_names[0]), "%s", name);
        ++g_missing_count;
    }
}

void test_gl_queue_error(GLenum code) { push_error(code); }
void test_gl_clear_errors(void) { g_error_head = g_error_tail = 0; }
void test_gl_set_buffer_storage_error(GLenum error_code) { g_buffer_storage_error = error_code; }
void test_gl_set_map_range_null(bool return_null, GLenum error_code) {
    g_map_range_null = return_null;
    g_map_range_error = error_code;
}
void test_gl_set_fence_sync_null(bool return_null) { g_fence_sync_null = return_null; }
void test_gl_set_client_wait_status(GLenum status) { g_client_wait_status = status; }
void test_gl_set_post_finish_error(GLenum error_code) { g_post_finish_error = error_code; }
void test_gl_set_buffer_data_error_by_size(GLsizeiptr size, GLenum error_code) {
    g_buffer_data_fail_size = size;
    g_buffer_data_fail_error = error_code;
}
void test_gl_set_framebuffer_status(GLenum status) { g_framebuffer_status = status; }

unsigned test_platform_init_calls(void) { return g_platform_init_calls; }
unsigned test_platform_destroy_calls(void) { return g_platform_destroy_calls; }
unsigned test_platform_make_current_calls(void) { return g_platform_make_current_calls; }
unsigned test_platform_swap_calls(void) { return g_platform_swap_calls; }
unsigned test_platform_set_vsync_calls(void) { return g_platform_set_vsync_calls; }
void test_platform_reset_counts(void) {
    g_platform_init_calls = 0;
    g_platform_destroy_calls = 0;
    g_platform_make_current_calls = 0;
    g_platform_swap_calls = 0;
    g_platform_set_vsync_calls = 0;
}
void test_platform_set_init_result(bool result) { g_platform_init_result = result; }
void test_platform_set_make_current_result(bool result) { g_platform_make_current_result = result; }

/* ---- fake GL implementations (GL2+ entries resolved through glad or the module resolver) ---- */

static void GLAPIENTRY fake_gen_vertex_arrays(GLsizei n, GLuint* arrays) {
    GLsizei i;
    record_event(TEST_GL_EV_GEN_VERTEX_ARRAY, (uint64_t)n, 0, 0, 0, arrays);
    if (!arrays) return;
    for (i = 0; i < n; ++i) arrays[i] = g_next_vao++;
}
static void GLAPIENTRY fake_bind_vertex_array(GLuint array) {
    record_event(TEST_GL_EV_BIND_VERTEX_ARRAY, array, 0, 0, 0, NULL);
}
static void GLAPIENTRY fake_delete_vertex_arrays(GLsizei n, const GLuint* arrays) {
    record_event(TEST_GL_EV_DELETE_VERTEX_ARRAY, (uint64_t)n, arrays && n ? arrays[0] : 0, 0, 0, arrays);
}
static void GLAPIENTRY fake_gen_buffers(GLsizei n, GLuint* buffers) {
    GLsizei i;
    record_event(TEST_GL_EV_GEN_BUFFER, (uint64_t)n, 0, 0, 0, buffers);
    if (!buffers) return;
    for (i = 0; i < n; ++i) buffers[i] = g_next_buffer++;
}
static void GLAPIENTRY fake_bind_buffer(GLenum target, GLuint buffer) {
    record_event(TEST_GL_EV_BIND_BUFFER, target, buffer, 0, 0, NULL);
}
static void GLAPIENTRY fake_buffer_data(GLenum target, GLsizeiptr size, const void* data, GLenum usage) {
    record_event(TEST_GL_EV_BUFFER_DATA, target, (uint64_t)(size > 0 ? (uint64_t)size : 0),
                 usage, g_buffer_data_fail_size == size ? 1u : 0u, data);
    if (g_buffer_data_fail_error != 0 && g_buffer_data_fail_size == size) {
        push_error(g_buffer_data_fail_error);
    }
}
static void GLAPIENTRY fake_buffer_sub_data(GLenum target, GLintptr offset, GLsizeiptr size, const void* data) {
    record_event(TEST_GL_EV_BUFFER_SUBDATA, target, (uint64_t)offset,
                 (uint64_t)(size > 0 ? (uint64_t)size : 0), 0, data);
}
static void GLAPIENTRY fake_delete_buffers(GLsizei n, const GLuint* buffers) {
    record_event(TEST_GL_EV_DELETE_BUFFER, (uint64_t)n, buffers && n ? buffers[0] : 0, 0, 0, buffers);
}
static GLuint GLAPIENTRY fake_create_shader(GLenum type) {
    record_event(TEST_GL_EV_OTHER, 0x1000u + type, 0, 0, 0, NULL);
    return g_next_shader++;
}
static void GLAPIENTRY fake_shader_source(GLuint shader, GLsizei count, const char* const* string,
                                          const GLint* length) {
    (void)shader; (void)count; (void)string; (void)length;
    record_event(TEST_GL_EV_OTHER, 0x1100u, shader, 0, 0, NULL);
}
static void GLAPIENTRY fake_compile_shader(GLuint shader) {
    record_event(TEST_GL_EV_OTHER, 0x1200u, shader, 0, 0, NULL);
}
static void GLAPIENTRY fake_get_shader_iv(GLuint shader, GLenum pname, GLint* params) {
    record_event(TEST_GL_EV_OTHER, 0x1300u, shader, pname, 0, NULL);
    if (params) *params = 1;
}
static void GLAPIENTRY fake_get_shader_info_log(GLuint shader, GLsizei bufSize, GLsizei* length, char* infoLog) {
    record_event(TEST_GL_EV_OTHER, 0x1400u, shader, 0, 0, NULL);
    if (length) *length = 0;
    if (infoLog && bufSize > 0) infoLog[0] = '\0';
}
static void GLAPIENTRY fake_delete_shader(GLuint shader) {
    record_event(TEST_GL_EV_OTHER, 0x1500u, shader, 0, 0, NULL);
}
static GLuint GLAPIENTRY fake_create_program(void) {
    record_event(TEST_GL_EV_OTHER, 0x1600u, 0, 0, 0, NULL);
    return g_next_program++;
}
static void GLAPIENTRY fake_attach_shader(GLuint program, GLuint shader) {
    record_event(TEST_GL_EV_OTHER, 0x1700u, program, shader, 0, NULL);
}
static void GLAPIENTRY fake_link_program(GLuint program) {
    record_event(TEST_GL_EV_OTHER, 0x1800u, program, 0, 0, NULL);
}
static void GLAPIENTRY fake_get_program_iv(GLuint program, GLenum pname, GLint* params) {
    record_event(TEST_GL_EV_OTHER, 0x1900u, program, pname, 0, NULL);
    if (params) *params = 1;
}
static void GLAPIENTRY fake_get_program_info_log(GLuint program, GLsizei bufSize, GLsizei* length, char* infoLog) {
    record_event(TEST_GL_EV_OTHER, 0x1A00u, program, 0, 0, NULL);
    if (length) *length = 0;
    if (infoLog && bufSize > 0) infoLog[0] = '\0';
}
static void GLAPIENTRY fake_delete_program(GLuint program) {
    record_event(TEST_GL_EV_DELETE_PROGRAM, program, 0, 0, 0, NULL);
}
static void GLAPIENTRY fake_use_program(GLuint program) {
    record_event(TEST_GL_EV_USE_PROGRAM, program, 0, 0, 0, NULL);
}
static GLint GLAPIENTRY fake_get_uniform_location(GLuint program, const char* name) {
    record_event(TEST_GL_EV_OTHER, 0x1B00u, program, 0, 0, name);
    return (GLint)g_next_uniform++;
}
static void GLAPIENTRY fake_uniform_1i(GLint location, GLint v0) {
    record_event(TEST_GL_EV_UNIFORM1I, (uint64_t)(int64_t)location, (uint64_t)(int64_t)v0, 0, 0, NULL);
}
static void GLAPIENTRY fake_uniform_2f(GLint location, GLfloat v0, GLfloat v1) {
    uint64_t a = 0, b = 0;
    memcpy(&a, &v0, sizeof(v0));
    memcpy(&b, &v1, sizeof(v1));
    record_event(TEST_GL_EV_UNIFORM2F, (uint64_t)(int64_t)location, a, b, 0, NULL);
}
static void GLAPIENTRY fake_enable_vertex_attrib_array(GLuint index) {
    record_event(TEST_GL_EV_OTHER, 0x1C00u, index, 0, 0, NULL);
}
static void GLAPIENTRY fake_vertex_attrib_pointer(GLuint index, GLint size, GLenum type,
                                                  GLboolean normalized, GLsizei stride, const void* pointer) {
    record_event(TEST_GL_EV_OTHER, 0x1D00u, index, (uint64_t)size, type, pointer);
    (void)normalized; (void)stride;
}
static void GLAPIENTRY fake_active_texture(GLenum texture) {
    record_event(TEST_GL_EV_ACTIVE_TEXTURE, texture, 0, 0, 0, NULL);
}
static void GLAPIENTRY fake_gen_framebuffers(GLsizei n, GLuint* framebuffers) {
    GLsizei i;
    record_event(TEST_GL_EV_GEN_FRAMEBUFFER, (uint64_t)n, 0, 0, 0, framebuffers);
    if (!framebuffers) return;
    for (i = 0; i < n; ++i) framebuffers[i] = g_next_framebuffer++;
}
static void GLAPIENTRY fake_bind_framebuffer(GLenum target, GLuint framebuffer) {
    record_event(TEST_GL_EV_OTHER, 0x1E00u, target, framebuffer, 0, NULL);
}
static void GLAPIENTRY fake_framebuffer_texture_2d(GLenum target, GLenum attachment,
                                                   GLenum textarget, GLuint texture, GLint level) {
    record_event(TEST_GL_EV_OTHER, 0x1F00u, target, attachment, texture, NULL);
    (void)textarget; (void)level;
}
static GLenum GLAPIENTRY fake_check_framebuffer_status(GLenum target) {
    record_event(TEST_GL_EV_OTHER, 0x2000u, target, g_framebuffer_status, 0, NULL);
    return g_framebuffer_status;
}
static void GLAPIENTRY fake_delete_framebuffers(GLsizei n, const GLuint* framebuffers) {
    record_event(TEST_GL_EV_DELETE_FRAMEBUFFER, (uint64_t)n, framebuffers && n ? framebuffers[0] : 0,
                 0, 0, framebuffers);
}
static void GLAPIENTRY fake_vertex_attrib_divisor(GLuint index, GLuint divisor) {
    record_event(TEST_GL_EV_OTHER, 0x2100u, index, divisor, 0, NULL);
}
static void GLAPIENTRY fake_draw_elements_instanced(GLenum mode, GLsizei count, GLenum type,
                                                    const void* indices, GLsizei instancecount) {
    record_event(TEST_GL_EV_DRAW_INSTANCED, mode, (uint64_t)count, (uint64_t)instancecount, 0, indices);
    (void)type;
}
static void GLAPIENTRY fake_draw_arrays_instanced(GLenum mode, GLint first, GLsizei count,
                                                  GLsizei instancecount) {
    record_event(TEST_GL_EV_DRAW_INSTANCED, mode, (uint64_t)first, (uint64_t)count,
                 (uint64_t)instancecount, NULL);
}
static void GLAPIENTRY fake_uniform_1f(GLint location, GLfloat v0) {
    record_event(TEST_GL_EV_OTHER, 0x2200u, (uint64_t)(int64_t)location, 0, 0, NULL);
    (void)v0;
}
static void GLAPIENTRY fake_uniform_3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2) {
    record_event(TEST_GL_EV_OTHER, 0x2300u, (uint64_t)(int64_t)location, 0, 0, NULL);
    (void)v0; (void)v1; (void)v2;
}
static void GLAPIENTRY fake_uniform_4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
    record_event(TEST_GL_EV_OTHER, 0x2400u, (uint64_t)(int64_t)location, 0, 0, NULL);
    (void)v0; (void)v1; (void)v2; (void)v3;
}
static void GLAPIENTRY fake_uniform_4fv(GLint location, GLsizei count, const GLfloat* value) {
    record_event(TEST_GL_EV_OTHER, 0x2500u, (uint64_t)(int64_t)location, (uint64_t)count, 0, value);
}
static void GLAPIENTRY fake_blend_equation(GLenum mode) {
    record_event(TEST_GL_EV_OTHER, 0x2600u, mode, 0, 0, NULL);
}
static void GLAPIENTRY fake_blend_func_separate(GLenum sR, GLenum dR, GLenum sA, GLenum dA) {
    record_event(TEST_GL_EV_OTHER, 0x2700u, sR, dR, sA, NULL);
    (void)dA;
}
static void GLAPIENTRY fake_blend_equation_separate(GLenum modeRGB, GLenum modeAlpha) {
    record_event(TEST_GL_EV_OTHER, 0x2800u, modeRGB, modeAlpha, 0, NULL);
}
static void GLAPIENTRY fake_draw_buffers(GLsizei n, const GLenum* bufs) {
    record_event(TEST_GL_EV_OTHER, 0x2900u, (uint64_t)n, bufs && n ? bufs[0] : 0, 0, bufs);
}
static void GLAPIENTRY fake_clear_buffer_fv(GLenum buffer, GLint drawbuffer, const GLfloat* value) {
    record_event(TEST_GL_EV_OTHER, 0x2A00u, buffer, (uint64_t)(int64_t)drawbuffer, 0, value);
}
static void GLAPIENTRY fake_gen_renderbuffers(GLsizei n, GLuint* renderbuffers) {
    GLsizei i;
    record_event(TEST_GL_EV_OTHER, 0x2B00u, (uint64_t)n, 0, 0, renderbuffers);
    if (!renderbuffers) return;
    for (i = 0; i < n; ++i) renderbuffers[i] = g_next_renderbuffer++;
}
static void GLAPIENTRY fake_bind_renderbuffer(GLenum target, GLuint renderbuffer) {
    record_event(TEST_GL_EV_OTHER, 0x2C00u, target, renderbuffer, 0, NULL);
}
static void GLAPIENTRY fake_renderbuffer_storage_multisample(GLenum target, GLsizei samples,
                                                             GLenum internalformat, GLsizei width,
                                                             GLsizei height) {
    record_event(TEST_GL_EV_OTHER, 0x2D00u, (uint64_t)samples, internalformat,
                 (uint64_t)width, NULL);
    (void)target; (void)height;
}
static void GLAPIENTRY fake_framebuffer_renderbuffer(GLenum target, GLenum attachment,
                                                     GLenum renderbuffertarget, GLuint renderbuffer) {
    record_event(TEST_GL_EV_OTHER, 0x2E00u, target, attachment, renderbuffer, NULL);
    (void)renderbuffertarget;
}
static void GLAPIENTRY fake_blit_framebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1,
                                             GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                                             GLbitfield mask, GLenum filter) {
    record_event(TEST_GL_EV_OTHER, 0x2F00u, (uint64_t)mask, filter, 0, NULL);
    (void)sx0; (void)sy0; (void)sx1; (void)sy1; (void)dx0; (void)dy0; (void)dx1; (void)dy1;
}
static void GLAPIENTRY fake_delete_renderbuffers(GLsizei n, const GLuint* renderbuffers) {
    record_event(TEST_GL_EV_OTHER, 0x3000u, (uint64_t)n,
                 renderbuffers && n ? renderbuffers[0] : 0, 0, renderbuffers);
}
static void GLAPIENTRY fake_generate_mipmap(GLenum target) {
    record_event(TEST_GL_EV_OTHER, 0x3100u, target, 0, 0, NULL);
}
static void GLAPIENTRY fake_gen_queries(GLsizei n, GLuint* ids) {
    GLsizei i;
    record_event(TEST_GL_EV_OTHER, 0x3200u, (uint64_t)n, 0, 0, ids);
    if (!ids) return;
    for (i = 0; i < n; ++i) ids[i] = g_next_query++;
}
static void GLAPIENTRY fake_delete_queries(GLsizei n, const GLuint* ids) {
    record_event(TEST_GL_EV_OTHER, 0x3300u, (uint64_t)n, ids && n ? ids[0] : 0, 0, ids);
}
static void GLAPIENTRY fake_begin_query(GLenum target, GLuint id) {
    record_event(TEST_GL_EV_OTHER, 0x3400u, target, id, 0, NULL);
}
static void GLAPIENTRY fake_end_query(GLenum target) {
    record_event(TEST_GL_EV_OTHER, 0x3500u, target, 0, 0, NULL);
}
static void GLAPIENTRY fake_get_query_object_iv(GLuint id, GLenum pname, GLint* params) {
    record_event(TEST_GL_EV_OTHER, 0x3600u, id, pname, 0, NULL);
    if (params) *params = 0;
}
static void GLAPIENTRY fake_get_query_object_ui64v(GLuint id, GLenum pname, unsigned long long* params) {
    record_event(TEST_GL_EV_OTHER, 0x3700u, id, pname, 0, NULL);
    if (params) *params = 0;
}

/* Contract-bridged entry points, resolved through zcsr_gl_resolve / glrender slots. */

static void* GLAPIENTRY fake_map_buffer_range(GLenum target, GLintptr offset,
                                              GLsizeiptr length, GLbitfield access) {
    record_event(TEST_GL_EV_MAP_BUFFER_RANGE, target, (uint64_t)offset,
                 (uint64_t)(length > 0 ? (uint64_t)length : 0), access, NULL);
    if (g_map_range_null || g_map_range_error != 0) {
        if (g_map_range_error != 0) push_error(g_map_range_error);
        return NULL;
    }
    if (g_map_ptr) free(g_map_ptr);
    g_map_size = (size_t)(length > 0 ? length : 1);
    g_map_ptr = malloc(g_map_size);
    if (!g_map_ptr) return NULL;
    memset(g_map_ptr, 0, g_map_size);
    return g_map_ptr;
}

static void GLAPIENTRY fake_buffer_storage(GLenum target, GLsizeiptr size,
                                           const void* data, GLbitfield flags) {
    record_event(TEST_GL_EV_BUFFER_STORAGE, target,
                 (uint64_t)(size > 0 ? (uint64_t)size : 0), flags, 0, data);
    if (g_buffer_storage_error != 0) push_error(g_buffer_storage_error);
}

static GLboolean GLAPIENTRY fake_unmap_buffer(GLenum target) {
    record_event(TEST_GL_EV_UNMAP_BUFFER, target, 0, 0, 0, NULL);
    if (g_map_ptr) {
        free(g_map_ptr);
        g_map_ptr = NULL;
        g_map_size = 0;
    }
    return GL_TRUE;
}

static GLsync GLAPIENTRY fake_fence_sync(GLenum condition, GLbitfield flags) {
    test_gl_sync_obj* obj = NULL;
    size_t ev;
    record_event(TEST_GL_EV_FENCE_SYNC, condition, flags, 0, 0, NULL);
    if (g_fence_sync_null) return NULL;
    obj = &g_sync_pool[g_sync_next++ % TEST_GL_MAX_SYNCS];
    memset(obj, 0, sizeof(*obj));
    obj->id = g_sync_next;
    obj->deleted = false;
    ev = g_event_count;
    if (ev > 0 && g_events[ev - 1u].kind == TEST_GL_EV_FENCE_SYNC) {
        g_events[ev - 1u].ptr = (const void*)obj;
    }
    return (GLsync)(void*)obj;
}

static GLenum GLAPIENTRY fake_client_wait_sync(GLsync sync, GLbitfield flags, GLuint64 timeout) {
    GLenum status = g_client_wait_status;
    record_event(TEST_GL_EV_CLIENT_WAIT_SYNC, (uint64_t)(uintptr_t)sync,
                 (uint64_t)flags, (uint64_t)timeout, (uint64_t)status, (const void*)sync);
    return status;
}

static void GLAPIENTRY fake_delete_sync(GLsync sync) {
    test_gl_sync_obj* obj = (test_gl_sync_obj*)(void*)sync;
    if (obj) obj->deleted = true;
    record_event(TEST_GL_EV_DELETE_SYNC, (uint64_t)(uintptr_t)sync, 0, 0, 0, (const void*)sync);
}

static void GLAPIENTRY fake_vertex_attrib_i_pointer(GLuint index, GLint size, GLenum type,
                                                    GLsizei stride, const void* pointer) {
    record_event(TEST_GL_EV_OTHER, 0x3800u, index, (uint64_t)size, type, pointer);
    (void)stride;
}

static void GLAPIENTRY fake_uniform_matrix4fv(GLint location, GLsizei count,
                                              GLboolean transpose, const GLfloat* value) {
    record_event(TEST_GL_EV_OTHER, 0x3900u, (uint64_t)(int64_t)location,
                 (uint64_t)count, (uint64_t)transpose, 0);
    (void)value;
}

static const GLubyte* fake_get_string_i(GLenum name, GLuint index) {
    static char token[96];
    size_t pos = 0;
    size_t idx = 0;
    const char* p = g_extensions_string;
    record_event(TEST_GL_EV_OTHER, 0x3A00u, name, index, 0, NULL);
    if (name != GL_EXTENSIONS) return NULL;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
        if (!*p) break;
        pos = 0;
        while (*p && *p != ' ' && *p != '\t' && *p != '\n' && pos + 1 < sizeof(token)) {
            token[pos++] = *p++;
        }
        token[pos] = '\0';
        while (*p && *p != ' ' && *p != '\t' && *p != '\n') ++p;
        if (idx == index) return (const GLubyte*)token;
        ++idx;
    }
    return NULL;
}

typedef void (GLAPIENTRY *test_gl_generic_proc)(void);

static test_gl_generic_proc lookup_proc(const char* name) {
    if (!name) return NULL;
    if (name_is_missing(name)) return NULL;
    if (strcmp(name, "glGenVertexArrays") == 0) return (test_gl_generic_proc)fake_gen_vertex_arrays;
    if (strcmp(name, "glBindVertexArray") == 0) return (test_gl_generic_proc)fake_bind_vertex_array;
    if (strcmp(name, "glDeleteVertexArrays") == 0) return (test_gl_generic_proc)fake_delete_vertex_arrays;
    if (strcmp(name, "glGenBuffers") == 0) return (test_gl_generic_proc)fake_gen_buffers;
    if (strcmp(name, "glBindBuffer") == 0) return (test_gl_generic_proc)fake_bind_buffer;
    if (strcmp(name, "glBufferData") == 0) return (test_gl_generic_proc)fake_buffer_data;
    if (strcmp(name, "glBufferSubData") == 0) return (test_gl_generic_proc)fake_buffer_sub_data;
    if (strcmp(name, "glDeleteBuffers") == 0) return (test_gl_generic_proc)fake_delete_buffers;
    if (strcmp(name, "glCreateShader") == 0) return (test_gl_generic_proc)fake_create_shader;
    if (strcmp(name, "glShaderSource") == 0) return (test_gl_generic_proc)fake_shader_source;
    if (strcmp(name, "glCompileShader") == 0) return (test_gl_generic_proc)fake_compile_shader;
    if (strcmp(name, "glGetShaderiv") == 0) return (test_gl_generic_proc)fake_get_shader_iv;
    if (strcmp(name, "glGetShaderInfoLog") == 0) return (test_gl_generic_proc)fake_get_shader_info_log;
    if (strcmp(name, "glDeleteShader") == 0) return (test_gl_generic_proc)fake_delete_shader;
    if (strcmp(name, "glCreateProgram") == 0) return (test_gl_generic_proc)fake_create_program;
    if (strcmp(name, "glAttachShader") == 0) return (test_gl_generic_proc)fake_attach_shader;
    if (strcmp(name, "glLinkProgram") == 0) return (test_gl_generic_proc)fake_link_program;
    if (strcmp(name, "glGetProgramiv") == 0) return (test_gl_generic_proc)fake_get_program_iv;
    if (strcmp(name, "glGetProgramInfoLog") == 0) return (test_gl_generic_proc)fake_get_program_info_log;
    if (strcmp(name, "glDeleteProgram") == 0) return (test_gl_generic_proc)fake_delete_program;
    if (strcmp(name, "glUseProgram") == 0) return (test_gl_generic_proc)fake_use_program;
    if (strcmp(name, "glGetUniformLocation") == 0) return (test_gl_generic_proc)fake_get_uniform_location;
    if (strcmp(name, "glUniform1i") == 0) return (test_gl_generic_proc)fake_uniform_1i;
    if (strcmp(name, "glUniform2f") == 0) return (test_gl_generic_proc)fake_uniform_2f;
    if (strcmp(name, "glEnableVertexAttribArray") == 0) return (test_gl_generic_proc)fake_enable_vertex_attrib_array;
    if (strcmp(name, "glVertexAttribPointer") == 0) return (test_gl_generic_proc)fake_vertex_attrib_pointer;
    if (strcmp(name, "glActiveTexture") == 0) return (test_gl_generic_proc)fake_active_texture;
    if (strcmp(name, "glGenFramebuffers") == 0) return (test_gl_generic_proc)fake_gen_framebuffers;
    if (strcmp(name, "glBindFramebuffer") == 0) return (test_gl_generic_proc)fake_bind_framebuffer;
    if (strcmp(name, "glFramebufferTexture2D") == 0) return (test_gl_generic_proc)fake_framebuffer_texture_2d;
    if (strcmp(name, "glCheckFramebufferStatus") == 0) return (test_gl_generic_proc)fake_check_framebuffer_status;
    if (strcmp(name, "glDeleteFramebuffers") == 0) return (test_gl_generic_proc)fake_delete_framebuffers;
    if (strcmp(name, "glVertexAttribDivisor") == 0) return (test_gl_generic_proc)fake_vertex_attrib_divisor;
    if (strcmp(name, "glDrawElementsInstanced") == 0) return (test_gl_generic_proc)fake_draw_elements_instanced;
    if (strcmp(name, "glDrawArraysInstanced") == 0) return (test_gl_generic_proc)fake_draw_arrays_instanced;
    if (strcmp(name, "glUniform1f") == 0) return (test_gl_generic_proc)fake_uniform_1f;
    if (strcmp(name, "glUniform3f") == 0) return (test_gl_generic_proc)fake_uniform_3f;
    if (strcmp(name, "glUniform4f") == 0) return (test_gl_generic_proc)fake_uniform_4f;
    if (strcmp(name, "glUniform4fv") == 0) return (test_gl_generic_proc)fake_uniform_4fv;
    if (strcmp(name, "glBlendEquation") == 0) return (test_gl_generic_proc)fake_blend_equation;
    if (strcmp(name, "glBlendFuncSeparate") == 0) return (test_gl_generic_proc)fake_blend_func_separate;
    if (strcmp(name, "glBlendEquationSeparate") == 0) return (test_gl_generic_proc)fake_blend_equation_separate;
    if (strcmp(name, "glDrawBuffers") == 0) return (test_gl_generic_proc)fake_draw_buffers;
    if (strcmp(name, "glClearBufferfv") == 0) return (test_gl_generic_proc)fake_clear_buffer_fv;
    if (strcmp(name, "glGenRenderbuffers") == 0) return (test_gl_generic_proc)fake_gen_renderbuffers;
    if (strcmp(name, "glBindRenderbuffer") == 0) return (test_gl_generic_proc)fake_bind_renderbuffer;
    if (strcmp(name, "glRenderbufferStorageMultisample") == 0) return (test_gl_generic_proc)fake_renderbuffer_storage_multisample;
    if (strcmp(name, "glFramebufferRenderbuffer") == 0) return (test_gl_generic_proc)fake_framebuffer_renderbuffer;
    if (strcmp(name, "glBlitFramebuffer") == 0) return (test_gl_generic_proc)fake_blit_framebuffer;
    if (strcmp(name, "glDeleteRenderbuffers") == 0) return (test_gl_generic_proc)fake_delete_renderbuffers;
    if (strcmp(name, "glGenerateMipmap") == 0) return (test_gl_generic_proc)fake_generate_mipmap;
    if (strcmp(name, "glGenQueries") == 0) return (test_gl_generic_proc)fake_gen_queries;
    if (strcmp(name, "glDeleteQueries") == 0) return (test_gl_generic_proc)fake_delete_queries;
    if (strcmp(name, "glBeginQuery") == 0) return (test_gl_generic_proc)fake_begin_query;
    if (strcmp(name, "glEndQuery") == 0) return (test_gl_generic_proc)fake_end_query;
    if (strcmp(name, "glGetQueryObjectiv") == 0) return (test_gl_generic_proc)fake_get_query_object_iv;
    if (strcmp(name, "glGetQueryObjectui64v") == 0) return (test_gl_generic_proc)fake_get_query_object_ui64v;
    if (strcmp(name, "glBufferStorage") == 0 || strcmp(name, "glBufferStorageEXT") == 0)
        return (test_gl_generic_proc)fake_buffer_storage;
    if (strcmp(name, "glMapBufferRange") == 0) return (test_gl_generic_proc)fake_map_buffer_range;
    if (strcmp(name, "glUnmapBuffer") == 0) return (test_gl_generic_proc)fake_unmap_buffer;
    if (strcmp(name, "glFenceSync") == 0) return (test_gl_generic_proc)fake_fence_sync;
    if (strcmp(name, "glClientWaitSync") == 0) return (test_gl_generic_proc)fake_client_wait_sync;
    if (strcmp(name, "glDeleteSync") == 0) return (test_gl_generic_proc)fake_delete_sync;
    if (strcmp(name, "glVertexAttribIPointer") == 0) return (test_gl_generic_proc)fake_vertex_attrib_i_pointer;
    if (strcmp(name, "glUniformMatrix4fv") == 0) return (test_gl_generic_proc)fake_uniform_matrix4fv;
    if (strcmp(name, "glGetStringi") == 0) return (test_gl_generic_proc)fake_get_string_i;
    if (strcmp(name, "glFlushMappedBufferRange") == 0) return NULL; /* not part of this contract */
    return NULL;
}

static GLADgenericproc fake_glad_loader(const char* name) {
    test_gl_generic_proc p = lookup_proc(name);
    return p ? (GLADgenericproc)p : NULL;
}

void (GLAPIENTRY *zcsr_gl_resolve(const char* name))(void) {
    return (void (GLAPIENTRY *)(void))lookup_proc(name);
}

/* ---- platform leaf (replaces the real leaf in the test executable) ---- */

bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface) {
    (void)surface;
    ++g_platform_init_calls;
    /* The test double stands in for the Desktop OpenGL leaves (WGL/GLX/
     * Wayland-EGL/Cocoa): 3.3 Core is requested. The fake GL identity below
     * defaults to 4.6 core / GLSL 4.60 and can be overridden per test. */
    zcsr_gl_platform_expect(r, false, 3, 3, true);
    if (!g_platform_init_result) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
                              "test-double platform_init",
                              "injected platform init failure", 0);
        return false;
    }
    if (!gladLoadGLLoader(fake_glad_loader)) {
        zcsr_gl_platform_fail(r, ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
                              "test-double glad load",
                              "gladLoadGLLoader failed", 0);
        return false;
    }
    if (r) {
        r->width = 640;
        r->height = 360;
    }
    return true;
}

void zcsr_gl_platform_destroy(zcsr_gl_renderer* r) {
    (void)r;
    ++g_platform_destroy_calls;
}

bool zcsr_gl_make_current(zcsr_gl_renderer* r) {
    (void)r;
    ++g_platform_make_current_calls;
    return g_platform_make_current_result;
}

void zcsr_gl_update_size(zcsr_gl_renderer* r) {
    if (r) {
        if (r->width <= 0) r->width = 640;
        if (r->height <= 0) r->height = 360;
    }
}

void zcsr_gl_swap(zcsr_gl_renderer* r) {
    (void)r;
    ++g_platform_swap_calls;
}

void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on) {
    (void)r; (void)on;
    ++g_platform_set_vsync_calls;
}

const char* zcsr_gl_platform_backend_name(void) {
    return "test-double";
}

/* ---- direct GL 1.1 entry points referenced by glrender TUs ---- */

const GLubyte* GLAPIENTRY glGetString(GLenum name) {
    record_event(TEST_GL_EV_GET_STRING, name, 0, 0, 0, NULL);
    switch (name) {
    case GL_VENDOR: return (const GLubyte*)g_vendor_string;
    case GL_RENDERER: return (const GLubyte*)g_renderer_string;
    case GL_VERSION: return (const GLubyte*)g_version_string;
    case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte*)g_glsl_string;
    case GL_EXTENSIONS: return (const GLubyte*)g_extensions_string;
    default: return NULL;
    }
}

GLenum GLAPIENTRY glGetError(void) {
    GLenum e = GL_NO_ERROR;
    if (!pop_error(&e)) {
        if (g_post_finish_error != 0 && g_finish_seen_for_error) {
            e = g_post_finish_error;
            g_post_finish_error = 0;
            g_finish_seen_for_error = false;
        } else {
            e = GL_NO_ERROR;
        }
    }
    record_event(TEST_GL_EV_GET_ERROR, e, 0, 0, 0, NULL);
    return e;
}

void GLAPIENTRY glGetIntegerv(GLenum pname, GLint* data) {
    record_event(TEST_GL_EV_GET_INTEGERV, pname, 0, 0, 0, data);
    if (!data) return;
    data[0] = 0;
    switch (pname) {
    case GL_MAX_COLOR_ATTACHMENTS: data[0] = 8; break;
    case GL_MAX_DRAW_BUFFERS: data[0] = 8; break;
    case GL_MAX_SAMPLES: data[0] = 4; break;
    case GL_MAX_TEXTURE_SIZE: data[0] = 8192; break;
    case GL_MAX_VIEWPORT_DIMS: data[0] = 8192; data[1] = 8192; break;
    case GL_MAX_TEXTURE_IMAGE_UNITS: data[0] = 16; break;
    case GL_MAX_VERTEX_ATTRIBS: data[0] = 16; break;
    case GL_NUM_EXTENSIONS: data[0] = (GLint)extension_token_count(); break;
    case GL_MAJOR_VERSION: data[0] = g_context_major; break;
    case GL_MINOR_VERSION: data[0] = g_context_minor; break;
    case GL_CONTEXT_PROFILE_MASK: data[0] = (GLint)g_context_profile_mask; break;
    case GL_CURRENT_PROGRAM: data[0] = 0; break;
    case GL_VERTEX_ARRAY_BINDING: data[0] = 0; break;
    case GL_ARRAY_BUFFER_BINDING: data[0] = 0; break;
    case GL_DRAW_FRAMEBUFFER_BINDING: data[0] = 0; break;
    case GL_ACTIVE_TEXTURE: data[0] = GL_TEXTURE0; break;
    default: break;
    }
}

void GLAPIENTRY glGetFloatv(GLenum pname, GLfloat* data) {
    record_event(TEST_GL_EV_OTHER, 0x4000u, pname, 0, 0, data);
    if (!data) return;
    if (pname == GL_COLOR_CLEAR_VALUE) {
        data[0] = 0.0f; data[1] = 0.0f; data[2] = 0.0f; data[3] = 1.0f;
    } else {
        data[0] = 0.0f;
    }
}

GLboolean GLAPIENTRY glIsEnabled(GLenum cap) {
    record_event(TEST_GL_EV_OTHER, 0x4100u, cap, 0, 0, 0);
    return GL_FALSE;
}

void GLAPIENTRY glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    record_event(TEST_GL_EV_VIEWPORT, (uint64_t)(int64_t)x, (uint64_t)(int64_t)y,
                 (uint64_t)(int64_t)width, (uint64_t)(int64_t)height, NULL);
}
void GLAPIENTRY glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    record_event(TEST_GL_EV_OTHER, 0x4200u, 0, 0, 0, NULL);
    (void)r; (void)g; (void)b; (void)a;
}
void GLAPIENTRY glClear(GLbitfield mask) {
    record_event(TEST_GL_EV_OTHER, 0x4300u, mask, 0, 0, NULL);
}
void GLAPIENTRY glEnable(GLenum cap) {
    record_event(TEST_GL_EV_OTHER, 0x4400u, cap, 0, 0, NULL);
}
void GLAPIENTRY glDisable(GLenum cap) {
    record_event(TEST_GL_EV_OTHER, 0x4500u, cap, 0, 0, NULL);
}
void GLAPIENTRY glBlendFunc(GLenum sfactor, GLenum dfactor) {
    record_event(TEST_GL_EV_OTHER, 0x4600u, sfactor, dfactor, 0, NULL);
}
void GLAPIENTRY glDepthFunc(GLenum func) {
    record_event(TEST_GL_EV_OTHER, 0x4700u, func, 0, 0, NULL);
}
void GLAPIENTRY glDepthMask(GLboolean flag) {
    record_event(TEST_GL_EV_OTHER, 0x4800u, flag, 0, 0, NULL);
}
void GLAPIENTRY glCullFace(GLenum mode) {
    record_event(TEST_GL_EV_OTHER, 0x4900u, mode, 0, 0, NULL);
}
void GLAPIENTRY glFrontFace(GLenum mode) {
    record_event(TEST_GL_EV_OTHER, 0x4A00u, mode, 0, 0, NULL);
}
void GLAPIENTRY glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    record_event(TEST_GL_EV_OTHER, 0x4B00u, (uint64_t)(int64_t)x, (uint64_t)(int64_t)y,
                 (uint64_t)(int64_t)w, NULL);
    (void)h;
}
void GLAPIENTRY glPixelStorei(GLenum pname, GLint param) {
    record_event(TEST_GL_EV_OTHER, 0x4C00u, pname, (uint64_t)(int64_t)param, 0, NULL);
}
void GLAPIENTRY glReadBuffer(GLenum mode) {
    record_event(TEST_GL_EV_OTHER, 0x4D00u, mode, 0, 0, NULL);
}
void GLAPIENTRY glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h,
                             GLenum format, GLenum type, void* pixels) {
    record_event(TEST_GL_EV_OTHER, 0x4E00u, (uint64_t)w, (uint64_t)h, format, pixels);
    (void)x; (void)y; (void)type;
}
void GLAPIENTRY glGenTextures(GLsizei n, GLuint* textures) {
    GLsizei i;
    record_event(TEST_GL_EV_GEN_TEXTURE, (uint64_t)n, 0, 0, 0, textures);
    if (!textures) return;
    for (i = 0; i < n; ++i) textures[i] = g_next_texture++;
}
void GLAPIENTRY glDeleteTextures(GLsizei n, const GLuint* textures) {
    record_event(TEST_GL_EV_DELETE_TEXTURE, (uint64_t)n, textures && n ? textures[0] : 0,
                 0, 0, textures);
}
void GLAPIENTRY glBindTexture(GLenum target, GLuint texture) {
    record_event(TEST_GL_EV_BIND_TEXTURE, target, texture, 0, 0, NULL);
}
void GLAPIENTRY glTexImage2D(GLenum target, GLint level, GLint internalformat,
                             GLsizei width, GLsizei height, GLint border,
                             GLenum format, GLenum type, const void* pixels) {
    record_event(TEST_GL_EV_OTHER, 0x4F00u, target, (uint64_t)internalformat,
                 (uint64_t)width, pixels);
    (void)level; (void)border; (void)format; (void)type; (void)height;
}
void GLAPIENTRY glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                                GLsizei width, GLsizei height, GLenum format,
                                GLenum type, const void* pixels) {
    record_event(TEST_GL_EV_OTHER, 0x5000u, target, (uint64_t)width, (uint64_t)height, pixels);
    (void)level; (void)xoffset; (void)yoffset; (void)format; (void)type;
}
void GLAPIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param) {
    record_event(TEST_GL_EV_OTHER, 0x5100u, target, pname, (uint64_t)(int64_t)param, NULL);
}
void GLAPIENTRY glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    record_event(TEST_GL_EV_DRAW, mode, (uint64_t)first, (uint64_t)count, 0, NULL);
}
void GLAPIENTRY glDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) {
    record_event(TEST_GL_EV_DRAW, mode, (uint64_t)count, 0, 0, indices);
    (void)type;
}
void GLAPIENTRY glFinish(void) {
    record_event(TEST_GL_EV_FINISH, 0, 0, 0, 0, NULL);
    g_finish_seen_for_error = true;
}
void GLAPIENTRY glDepthRange(GLdouble near_z, GLdouble far_z) {
    uint64_t a = 0, b = 0;
    memcpy(&a, &near_z, sizeof(near_z));
    memcpy(&b, &far_z, sizeof(far_z));
    record_event(TEST_GL_EV_OTHER, 0x5200u, a, b, 0, NULL);
}
void GLAPIENTRY glClearDepth(GLdouble depth) {
    uint64_t a = 0;
    memcpy(&a, &depth, sizeof(depth));
    record_event(TEST_GL_EV_OTHER, 0x5300u, a, 0, 0, NULL);
}

const GLubyte* GLAPIENTRY glGetStringi(GLenum name, GLuint index) {
    return fake_get_string_i(name, index);
}

void GLAPIENTRY glUniformMatrix4fv(GLint location, GLsizei count,
                                   GLboolean transpose, const GLfloat* value) {
    fake_uniform_matrix4fv(location, count, transpose, value);
}

void GLAPIENTRY glVertexAttribIPointer(GLuint index, GLint size, GLenum type,
                                       GLsizei stride, const void* pointer) {
    fake_vertex_attrib_i_pointer(index, size, type, stride, pointer);
}

#if defined(_WIN32) && defined(_M_X64)
/* MSVC/GL header declares GL 1.1 functions dllimport; production TUs therefore
 * reference these import-pointer symbols. Point them at the test doubles. */
#define ZCSR_FAKE_WIN64_IMPORT(name, fn) \
    void (GLAPIENTRY *__imp_##name)(void) = (void (GLAPIENTRY *)(void))(fn)
ZCSR_FAKE_WIN64_IMPORT(glGetString, glGetString);
ZCSR_FAKE_WIN64_IMPORT(glGetError, glGetError);
ZCSR_FAKE_WIN64_IMPORT(glGetIntegerv, glGetIntegerv);
ZCSR_FAKE_WIN64_IMPORT(glGetFloatv, glGetFloatv);
ZCSR_FAKE_WIN64_IMPORT(glIsEnabled, glIsEnabled);
ZCSR_FAKE_WIN64_IMPORT(glViewport, glViewport);
ZCSR_FAKE_WIN64_IMPORT(glClearColor, glClearColor);
ZCSR_FAKE_WIN64_IMPORT(glClear, glClear);
ZCSR_FAKE_WIN64_IMPORT(glEnable, glEnable);
ZCSR_FAKE_WIN64_IMPORT(glDisable, glDisable);
ZCSR_FAKE_WIN64_IMPORT(glBlendFunc, glBlendFunc);
ZCSR_FAKE_WIN64_IMPORT(glDepthFunc, glDepthFunc);
ZCSR_FAKE_WIN64_IMPORT(glDepthMask, glDepthMask);
ZCSR_FAKE_WIN64_IMPORT(glCullFace, glCullFace);
ZCSR_FAKE_WIN64_IMPORT(glFrontFace, glFrontFace);
ZCSR_FAKE_WIN64_IMPORT(glScissor, glScissor);
ZCSR_FAKE_WIN64_IMPORT(glPixelStorei, glPixelStorei);
ZCSR_FAKE_WIN64_IMPORT(glReadBuffer, glReadBuffer);
ZCSR_FAKE_WIN64_IMPORT(glReadPixels, glReadPixels);
ZCSR_FAKE_WIN64_IMPORT(glGenTextures, glGenTextures);
ZCSR_FAKE_WIN64_IMPORT(glDeleteTextures, glDeleteTextures);
ZCSR_FAKE_WIN64_IMPORT(glBindTexture, glBindTexture);
ZCSR_FAKE_WIN64_IMPORT(glTexImage2D, glTexImage2D);
ZCSR_FAKE_WIN64_IMPORT(glTexSubImage2D, glTexSubImage2D);
ZCSR_FAKE_WIN64_IMPORT(glTexParameteri, glTexParameteri);
ZCSR_FAKE_WIN64_IMPORT(glDrawArrays, glDrawArrays);
ZCSR_FAKE_WIN64_IMPORT(glDrawElements, glDrawElements);
ZCSR_FAKE_WIN64_IMPORT(glFinish, glFinish);
ZCSR_FAKE_WIN64_IMPORT(glDepthRange, glDepthRange);
ZCSR_FAKE_WIN64_IMPORT(glClearDepth, glClearDepth);
#undef ZCSR_FAKE_WIN64_IMPORT
#endif