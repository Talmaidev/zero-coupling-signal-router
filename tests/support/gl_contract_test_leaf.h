#ifndef ZCSR_TESTS_SUPPORT_GL_CONTRACT_TEST_LEAF_H
#define ZCSR_TESTS_SUPPORT_GL_CONTRACT_TEST_LEAF_H

/* Test-only platform leaf / GL function-pointer double for the frozen
 * docs/GL_BACKEND_CONTRACT.md acceptance matrix.
 *
 * This support code is compiled ONLY into a test executable. It replaces the
 * platform leaf at link time and supplies fake GL implementations through the
 * platform resolver / glad loader; production code gains no public fault
 * switch and no second global GL function table.
 *
 * The fake GL is intentionally dumb about rendering: it returns success for
 * shader/program/FBO probes and records the calls the contract cares about
 * (buffer storage, mapped ranges, sync objects, viewport/program/uniform/
 * texture/VAO cache state, buffer uploads and draw counts).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "glad/glad.h"

#ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117u
#endif
#ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#define GL_SYNC_FLUSH_COMMANDS_BIT 0x0001u
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED 0x911Au
#endif
#ifndef GL_TIMEOUT_EXPIRED
#define GL_TIMEOUT_EXPIRED 0x911Bu
#endif
#ifndef GL_CONDITION_SATISFIED
#define GL_CONDITION_SATISFIED 0x911Cu
#endif
#ifndef GL_WAIT_FAILED
#define GL_WAIT_FAILED 0x911Du
#endif
#ifndef GL_TIMEOUT_IGNORED
#define GL_TIMEOUT_IGNORED 0xFFFFFFFFFFFFFFFFull
#endif
#ifndef ZCSR_GL_CONTEXT_LOST
#define ZCSR_GL_CONTEXT_LOST 0x0507u
#endif

typedef enum test_gl_event_kind {
    TEST_GL_EV_OTHER = 0,
    TEST_GL_EV_GET_ERROR,
    TEST_GL_EV_GET_STRING,
    TEST_GL_EV_GET_INTEGERV,
    TEST_GL_EV_VIEWPORT,
    TEST_GL_EV_USE_PROGRAM,
    TEST_GL_EV_UNIFORM1I,
    TEST_GL_EV_UNIFORM2F,
    TEST_GL_EV_ACTIVE_TEXTURE,
    TEST_GL_EV_BIND_TEXTURE,
    TEST_GL_EV_BIND_VERTEX_ARRAY,
    TEST_GL_EV_BIND_BUFFER,
    TEST_GL_EV_BUFFER_DATA,
    TEST_GL_EV_BUFFER_SUBDATA,
    TEST_GL_EV_BUFFER_STORAGE,
    TEST_GL_EV_MAP_BUFFER_RANGE,
    TEST_GL_EV_UNMAP_BUFFER,
    TEST_GL_EV_FENCE_SYNC,
    TEST_GL_EV_CLIENT_WAIT_SYNC,
    TEST_GL_EV_DELETE_SYNC,
    TEST_GL_EV_FINISH,
    TEST_GL_EV_DRAW_INSTANCED,
    TEST_GL_EV_DRAW,
    TEST_GL_EV_GEN_BUFFER,
    TEST_GL_EV_GEN_VERTEX_ARRAY,
    TEST_GL_EV_GEN_TEXTURE,
    TEST_GL_EV_GEN_FRAMEBUFFER,
    TEST_GL_EV_DELETE_BUFFER,
    TEST_GL_EV_DELETE_VERTEX_ARRAY,
    TEST_GL_EV_DELETE_TEXTURE,
    TEST_GL_EV_DELETE_FRAMEBUFFER,
    TEST_GL_EV_DELETE_PROGRAM
} test_gl_event_kind;

typedef struct test_gl_event {
    test_gl_event_kind kind;
    uint64_t a;
    uint64_t b;
    uint64_t c;
    uint64_t d;
    const void* ptr;
} test_gl_event;

/* Reset all fake GL state, injected faults, event log and platform counters. */
void test_gl_reset(void);

/* Clear only the GL call/event log (keep current injected configuration and
 * platform call counters). Use after renderer creation to observe steady state. */
void test_gl_reset_events(void);

size_t test_gl_call_count(void);
size_t test_gl_event_count(void);
const test_gl_event* test_gl_event_at(size_t index);
size_t test_gl_count_events(test_gl_event_kind kind);
size_t test_gl_count_events_from(test_gl_event_kind kind, size_t start_index);
size_t test_gl_find_first(test_gl_event_kind kind, size_t start_index);
size_t test_gl_find_last(test_gl_event_kind kind);

/* Capability / resolver controls. */
void test_gl_set_version_strings(const char* version, const char* extensions);
void test_gl_set_renderer_string(const char* renderer);
void test_gl_set_missing_proc(const char* name, bool missing);
/* Actual-context validation controls (task-2/deployment contract). The fake
 * leaf simulates a Desktop OpenGL 3.3 Core request. */
void test_gl_set_shader_version_string(const char* glsl_version);
void test_gl_set_context_version(GLint major, GLint minor, GLenum profile_mask);

/* Error and fault injection. */
void test_gl_queue_error(GLenum code);
void test_gl_clear_errors(void);
void test_gl_set_buffer_storage_error(GLenum error_code);
void test_gl_set_map_range_null(bool return_null, GLenum error_code);
void test_gl_set_fence_sync_null(bool return_null);
void test_gl_set_client_wait_status(GLenum status);
void test_gl_set_post_finish_error(GLenum error_code);
void test_gl_set_buffer_data_error_by_size(GLsizeiptr size, GLenum error_code);
void test_gl_set_framebuffer_status(GLenum status);

/* Test-only platform leaf counters/results. */
unsigned test_platform_init_calls(void);
unsigned test_platform_destroy_calls(void);
unsigned test_platform_make_current_calls(void);
unsigned test_platform_swap_calls(void);
unsigned test_platform_set_vsync_calls(void);
void test_platform_reset_counts(void);
void test_platform_set_init_result(bool result);
void test_platform_set_make_current_result(bool result);

#endif /* ZCSR_TESTS_SUPPORT_GL_CONTRACT_TEST_LEAF_H */