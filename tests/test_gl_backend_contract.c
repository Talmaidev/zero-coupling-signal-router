/* test_gl_backend_contract.c — behavioral contract tests for the frozen
 * docs/GL_BACKEND_CONTRACT.md, run against a test-only platform leaf and fake
 * GL function-pointer double (tests/support/gl_contract_test_leaf.c).
 *
 * Scope: matrix rows that can be exercised without a real GLES/desktop GL 3.3
 * context (rows 2-16, 17-22 selected, 23-25 via public entry, 28, 30-32, 36,
 * 39-45, 46-56, 58-61). Rows requiring a real GPU, a non-Windows platform, or
 * direct invocation of a translation-unit-static helper are marked in the
 * comments and reported as unverified/static-only by the test report.
 *
 * Matrix rows touched and how:
 *   1     partial model: wrap/fence ordering with fake sync statuses; real GPU
 *         tearing/overwrite behaviour is unverified (no GL device)
 *   2-16  ring fence, diagnostic read, timeout/wait-failed/unexpected status
 *   17-22 frame boundary, failed leave, latched boundary, diagnostic across frame
 *   23    static-only (compile-time stride ceiling; direct helper injection needed)
 *   24-25 frame_off > slot_cap, invalid slot/wraps cursor -> latch + no write
 *   26    static-only (in-range/out-of-range leave slot requires direct helper)
 *   27    static-only (enter target differs requires direct helper)
 *   28    latched plain submit returns 0, no write
 *   30-32 desktop admission matrix (no-ARB / 3.3+ARB / 4.4 no string)
 *   33-35, 37, 38 platform-dependent (macOS/GLES/Android/EGL): unverified here;
 *         source/leaf checks are in check_gl_backend_contract.cmake, including
 *         the deployment-contract baselines, five-platform context validation/
 *         failure classification/current cleanup, EGL/GLX/WGL/Cocoa tokens and
 *         default-framebuffer depth audit
 *   36    missing condition 2-7 entries -> degrade, not creation failure
 *   39-45 creation error drains, OOM, CONTEXT_LOST, 16-code exhaustion,
 *         stale pre-drain errors, degrade/plain resource failure
 *   46-50 six-domain cache, resize, invalidation, active texture ordering
 *   51    create/destroy/create re-resolution (fake resolver called every create)
 *   52-54 teardown barrier, make_current failure, destroy after latch
 *   55    fresh/reused renderer zero initialization
 *   56    zcsr_gl_renderer_failed true/false/false, read-only latch
 *   57    compile-time ABI checks (plus static source checks)
 *   58    renderer bytes_required vs sizeof(struct zcsr_gl_renderer)
 *   59    creation 0x0507/exhaustion and teardown preflight/post-glFinish errors
 *   60    plain GL_DYNAMIC_DRAW ring boundary (FULL/POS_UV only)
 *   61    inst_orphan on degraded and persistent rings
 *
 * Private header note: this test includes glrender_internal.h and
 * glrender_gl.h (module-private) to inspect the target-state renderer fields
 * named by the contract and to drive cursor/fence state deterministically.
 * Existing repository tests that need module internals include the private
 * implementation header directly; production headers are not modified.
 */

#include "zcsr/gl_render.h"
#include "zcsr/render_tier.h"
#include "zcsr/log.h"
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "support/gl_contract_test_leaf.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef ZCSR_GL_CONTEXT_LOST
#define ZCSR_GL_CONTEXT_LOST 0x0507u
#endif
#ifndef ZCSR_GL_ERROR_DRAIN_MAX
#define ZCSR_GL_ERROR_DRAIN_MAX 16u
#endif
#ifndef GL_CONTEXT_CORE_PROFILE_BIT
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001u
#endif
#ifndef GL_CONTEXT_COMPATIBILITY_PROFILE_BIT
#define GL_CONTEXT_COMPATIBILITY_PROFILE_BIT 0x00000002u
#endif

/* Internal module helper used only to observe the active ring slot count. */
extern size_t zcsr_inst_slot_count(const zcsr_gl_renderer* r);

#if defined(_MSC_VER) && !defined(__cplusplus)
typedef union {
    void* p;
    long double ld;
    long long ll;
} max_align_t;
#endif

_Static_assert(sizeof(struct zcsr_gl_renderer) <= ZCSR_GL_RENDERER_BYTES,
               "renderer struct exceeds ZCSR_GL_RENDERER_BYTES");
_Static_assert(_Alignof(struct zcsr_gl_renderer) <= _Alignof(max_align_t),
               "renderer alignment exceeds malloc alignment");
_Static_assert(sizeof(zcsr_gl_instance_plain) == 40u,
               "plain record must remain 10 floats = 40 bytes");
_Static_assert(sizeof(zcsr_instance_pos_uv) == 32u,
               "POS_UV record must remain 32 bytes");
_Static_assert(sizeof(zcsr_instance_compact) == 36u,
               "COMPACT record must remain 36 bytes");
_Static_assert(sizeof(zcsr_gl_instance) == 168u,
               "FULL record must remain 168 bytes");

/* Compile-time ABI checks for §5 (matrix #57). The function-pointer types are
 * spelled out here so a width/calling-convention drift stops compilation. */
_Static_assert(sizeof(GLintptr) == sizeof(void*),
               "GLintptr must match pointer width");
_Static_assert(sizeof(GLsizeiptr) == sizeof(void*),
               "GLsizeiptr must match pointer width");
_Static_assert(sizeof(GLboolean) == 1u,
               "glUnmapBuffer returns GLboolean (unsigned char)");

static int g_failures;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        ++g_failures; \
    } \
} while (0)

#define CHECK_MSG(cond, ...) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n"); \
        ++g_failures; \
    } \
} while (0)

static union {
    max_align_t align;
    unsigned char bytes[ZCSR_GL_RENDERER_BYTES];
} g_renderer_buf;

static unsigned char g_surface_stub[64];
static unsigned char g_rgba_white[4] = { 255, 255, 255, 255 };

static const char* const k_ext_arb =
    "GL_ARB_buffer_storage GL_EXT_color_buffer_float";
static const char* const k_ext_none = "";

static zcsr_gl_renderer* create_renderer_ex(const char* version,
                                            const char* extensions,
                                            size_t bytes) {
    test_gl_reset();
    if (version) test_gl_set_version_strings(version, extensions);
    return zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                          g_renderer_buf.bytes, bytes);
}

static zcsr_gl_renderer* create_persistent(void) {
    return create_renderer_ex("4.6.0 (ZCSR test double)", k_ext_arb,
                              ZCSR_GL_RENDERER_BYTES);
}

static zcsr_gl_renderer* create_degraded(void) {
    return create_renderer_ex("3.3.0 (ZCSR test double)", k_ext_none,
                              ZCSR_GL_RENDERER_BYTES);
}

static zcsr_gl_texture make_texture(zcsr_gl_renderer* r) {
    zcsr_gl_texture t = zcsr_gl_texture_create(r, g_rgba_white, 1, 1);
    CHECK_MSG(t != 0, "texture create failed");
    return t;
}

#if defined(ZCSR_INSTANCE_LAYOUT) && ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT
static zcsr_instance_compact make_compact_record(zcsr_gl_texture tex) {
    zcsr_instance_compact rec;
    memset(&rec, 0, sizeof(rec));
    rec.cx = 10.0f; rec.cy = 10.0f; rec.w = 4.0f; rec.h = 4.0f;
    rec.u0 = 0.0f; rec.v0 = 0.0f; rec.u1 = 1.0f; rec.v1 = 1.0f;
    rec.pack = ((uint32_t)255u << ZCSR_COMPACT_PACK_ALPHA_SHIFT);
    (void)tex;
    return rec;
}
#endif

static zcsr_gl_instance make_full_record(zcsr_gl_texture tex) {
    zcsr_gl_instance rec;
    memset(&rec, 0, sizeof(rec));
    rec.cx = 10.0f; rec.cy = 10.0f; rec.w = 4.0f; rec.h = 4.0f;
    rec.u0 = 0.0f; rec.v0 = 0.0f; rec.u1 = 1.0f; rec.v1 = 1.0f;
    rec.r = rec.g = rec.b = rec.a = 1.0f;
    rec.mode = (float)ZCSR_MOD_MULTIPLY;
    rec.tex = (uint32_t)tex;
    return rec;
}

/* Drive the active instanced entry for whatever layout this test binary was
 * built with. The generic/COMPACT paths share the ring and cache contract. */
static size_t draw_any_instances(zcsr_gl_renderer* r, zcsr_gl_texture tex,
                                 size_t count) {
#if defined(ZCSR_INSTANCE_LAYOUT) && ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT
    zcsr_instance_compact rec = make_compact_record(tex);
    return zcsr_gl_draw_instances_compact(r, tex, &rec, count);
#else
    zcsr_gl_instance rec = make_full_record(tex);
    return zcsr_gl_draw_instances_visible(r, tex, &rec, count);
#endif
}

static size_t tier_stride(void) {
#if defined(ZCSR_INSTANCE_LAYOUT) && ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT
    return ZCSR_INSTANCE_STRIDE_COMPACT;
#elif defined(ZCSR_INSTANCE_LAYOUT) && ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_POS_UV
    return ZCSR_INSTANCE_STRIDE_POS_UV;
#else
    return ZCSR_INSTANCE_STRIDE_FULL;
#endif
}

static size_t instanced_slot_cap(void) {
    return (size_t)ZCSR_GL_MAX_INSTANCES * tier_stride();
}

static size_t instanced_ring_bytes(unsigned slots) {
    return (size_t)slots * instanced_slot_cap();
}

static int last_event_is_get_error(void) {
    size_t i = test_gl_find_last(TEST_GL_EV_GET_ERROR);
    return i != SIZE_MAX && i + 1u == test_gl_event_count();
}

static void check_no_gl_after_last_drain(size_t last_get_error_index) {
    size_t i;
    for (i = last_get_error_index + 1u; i < test_gl_event_count(); ++i) {
        CHECK_MSG(0, "unexpected GL call after terminal drain at event %zu (kind=%d)",
                  i, (int)test_gl_event_at(i)->kind);
    }
}

/* ------------------------------------------------------------------------- */
/* Creation, pre-drain, terminal errors (rows 39-45, 59)                     */
/* ------------------------------------------------------------------------- */

static void test_create_buffer_storage_oom(void) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_buffer_storage_error(GL_OUT_OF_MEMORY);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 1u);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) {
            CHECK(test_gl_event_at(last)->a == GL_OUT_OF_MEMORY);
            check_no_gl_after_last_drain(last);
        }
    }
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_BUFFER) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_PROGRAM) == 0u);
}

static void test_create_map_null_oom(void) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_map_range_null(true, GL_OUT_OF_MEMORY);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_MAP_BUFFER_RANGE) == 1u);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) {
            CHECK(test_gl_event_at(last)->a == GL_OUT_OF_MEMORY);
            check_no_gl_after_last_drain(last);
        }
    }
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_BUFFER) == 0u);
}

static void test_create_map_null_no_error(void) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_map_range_null(true, 0);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_MAP_BUFFER_RANGE) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_BUFFER) == 0u);
}

static void test_create_storage_invalid_operation(void) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_buffer_storage_error(GL_INVALID_OPERATION);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    /* Never masked as a successful degrade with a fresh ring. Production may
     * pre-drain more than once during create (validation and instanced init);
     * every pre-storage drain ends with GL_NO_ERROR. glBufferStorage then
     * raises GL_INVALID_OPERATION; its drain consumes that error and finishes
     * with a following glGetError returning GL_NO_ERROR. No GL call is
     * permitted after the final drain. */
    {
        size_t first = test_gl_find_first(TEST_GL_EV_GET_ERROR, 0);
        size_t storage_err = SIZE_MAX;
        size_t drained = SIZE_MAX;
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(first != SIZE_MAX);
        if (first != SIZE_MAX) {
            CHECK(test_gl_event_at(first)->a == GL_NO_ERROR);
            for (size_t i = first; i < test_gl_event_count(); ++i) {
                const test_gl_event* ev = test_gl_event_at(i);
                if (ev->kind == TEST_GL_EV_GET_ERROR &&
                    ev->a == GL_INVALID_OPERATION) {
                    storage_err = i;
                    break;
                }
                if (ev->kind == TEST_GL_EV_GET_ERROR) {
                    CHECK(ev->a == GL_NO_ERROR);
                }
            }
            CHECK(storage_err != SIZE_MAX);
            CHECK(test_gl_find_first(TEST_GL_EV_BUFFER_STORAGE, 0) < storage_err);
        }
        if (storage_err != SIZE_MAX) {
            drained = test_gl_find_first(TEST_GL_EV_GET_ERROR, storage_err + 1u);
            CHECK(drained != SIZE_MAX);
        }
        if (drained != SIZE_MAX) {
            CHECK(test_gl_event_at(drained)->a == GL_NO_ERROR);
            CHECK(last == drained);
            check_no_gl_after_last_drain(last);
        }
    }
}

static void test_create_stale_nonterminal_error_cleared(void) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_queue_error(GL_INVALID_ENUM);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_instance_persistent_ready(r) == true);
        CHECK(zcsr_gl_renderer_failed(r) == false);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 1u);
        zcsr_gl_destroy(r);
    }
    CHECK(test_platform_destroy_calls() >= 1u);
}

static void test_create_stale_terminal_error(const GLenum code) {
    zcsr_gl_renderer* r;
    size_t get_errors = 0;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_queue_error(code);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    get_errors = test_gl_count_events(TEST_GL_EV_GET_ERROR);
    CHECK_MSG(get_errors == 1u, "pre-drain terminal should stop at one code (got %zu)", get_errors);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) {
            CHECK(test_gl_event_at(last)->a == code);
            check_no_gl_after_last_drain(last);
        }
    }
    CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_MAP_BUFFER_RANGE) == 0u);
}

static void test_create_drain_exhausted(void) {
    zcsr_gl_renderer* r;
    size_t i, errors = 0;
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    for (i = 0; i < ZCSR_GL_ERROR_DRAIN_MAX + 4u; ++i) {
        test_gl_queue_error(GL_INVALID_ENUM);
    }
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    errors = test_gl_count_events(TEST_GL_EV_GET_ERROR);
    CHECK_MSG(errors == ZCSR_GL_ERROR_DRAIN_MAX,
              "drain must stop at %u calls (got %zu)", ZCSR_GL_ERROR_DRAIN_MAX, errors);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) check_no_gl_after_last_drain(last);
    }
    CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 0u);
}

static void test_create_degrade_and_plain_resource_failure(void) {
    zcsr_gl_renderer* r;
    /* degraded GL_DYNAMIC_DRAW ring allocation failure */
    test_gl_reset();
    test_gl_set_version_strings("3.3.0", k_ext_none);
    test_gl_set_buffer_data_error_by_size((GLsizeiptr)instanced_ring_bytes(ZCSR_GL_INSTANCE_SLOTS),
                                          GL_OUT_OF_MEMORY);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) {
            CHECK(test_gl_event_at(last)->a == GL_OUT_OF_MEMORY);
            check_no_gl_after_last_drain(last);
        }
    }

#if ZCSR_LAYOUT_HAS_PLAIN
    /* plain GL_DYNAMIC_DRAW ring allocation failure */
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_buffer_data_error_by_size(
        (GLsizeiptr)((size_t)ZCSR_GL_INSTANCE_SLOTS * (size_t)ZCSR_GL_MAX_INSTANCES *
                     sizeof(zcsr_gl_instance_plain)),
        GL_OUT_OF_MEMORY);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
    {
        size_t last = test_gl_find_last(TEST_GL_EV_GET_ERROR);
        CHECK(last != SIZE_MAX);
        if (last != SIZE_MAX) {
            CHECK(test_gl_event_at(last)->a == GL_OUT_OF_MEMORY);
            check_no_gl_after_last_drain(last);
        }
    }
#endif
}

/* ------------------------------------------------------------------------- */
/* Admission (rows 30-32, 36; platform rows 33-35/37/38 unverified here)     */
/* ------------------------------------------------------------------------- */

static void test_admission_matrix(void) {
    zcsr_gl_renderer* r;
    uint64_t storage_flags = 0, map_flags = 0;
    size_t i;

    /* row 30: desktop 3.3 without ARB -> DynamicDraw fallback */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_instance_persistent_ready(r) == false);
        CHECK(zcsr_inst_slot_count(r) == ZCSR_GL_INSTANCE_SLOTS);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 0u);
        zcsr_gl_destroy(r);
    }

    /* row 31: desktop 3.3 with ARB string -> persistent admitted */
    test_gl_reset();
    test_gl_set_version_strings("3.3.0", k_ext_arb);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_instance_persistent_ready(r) == true);
        CHECK(zcsr_inst_slot_count(r) == ZCSR_INST_PERSISTENT_SLOTS);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 1u);
        {
            size_t si = test_gl_find_first(TEST_GL_EV_BUFFER_STORAGE, 0);
            size_t mi = test_gl_find_first(TEST_GL_EV_MAP_BUFFER_RANGE, 0);
            CHECK(si != SIZE_MAX && mi != SIZE_MAX);
            if (si != SIZE_MAX && mi != SIZE_MAX) {
                const test_gl_event* se = test_gl_event_at(si);
                const test_gl_event* me = test_gl_event_at(mi);
                storage_flags = se->c;
                map_flags = me->d;
                CHECK(se->a == GL_ARRAY_BUFFER);
                CHECK(me->a == GL_ARRAY_BUFFER);
            }
        }
        /* §8.1.1 legal flag sets (numeric values are shared desktop/ES) */
        CHECK((storage_flags & 0x100u) != 0u); /* DYNAMIC_STORAGE_BIT */
        CHECK((storage_flags & 0x2u) != 0u);   /* MAP_WRITE_BIT */
        CHECK((storage_flags & 0x40u) != 0u);  /* MAP_PERSISTENT_BIT */
        CHECK((storage_flags & 0x80u) != 0u);  /* MAP_COHERENT_BIT */
        CHECK((map_flags & 0x2u) != 0u);
        CHECK((map_flags & 0x40u) != 0u);
        CHECK((map_flags & 0x80u) != 0u);
        CHECK((map_flags & 0x100u) == 0u);     /* storage-only bit not in map */
        CHECK((map_flags & 0x10u) == 0u);      /* FLUSH_EXPLICIT not requested */
        zcsr_gl_destroy(r);
    }

    /* row 32: desktop 4.4 core, ARB string absent -> persistent admitted */
    test_gl_reset();
    test_gl_set_version_strings("4.4.0 Core Profile", k_ext_none);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_instance_persistent_ready(r) == true);
        CHECK(zcsr_inst_slot_count(r) == ZCSR_INST_PERSISTENT_SLOTS);
        zcsr_gl_destroy(r);
    }

    /* row 36: any missing condition 2-7 entry degrades, does not fail creation */
    {
        static const char* const names[] = {
            "glBufferStorage", "glMapBufferRange", "glUnmapBuffer",
            "glFenceSync", "glClientWaitSync", "glDeleteSync"
        };
        for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
            test_gl_reset();
            test_gl_set_version_strings("4.6.0", k_ext_arb);
            test_gl_set_missing_proc(names[i], true);
            r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                               g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
            CHECK_MSG(r != NULL, "missing %s must degrade, not fail creation", names[i]);
            if (r) {
                CHECK_MSG(zcsr_gl_instance_persistent_ready(r) == false,
                          "missing %s must leave persistent_ready false", names[i]);
                CHECK(zcsr_inst_slot_count(r) == ZCSR_GL_INSTANCE_SLOTS);
                zcsr_gl_destroy(r);
            }
            CHECK(test_platform_destroy_calls() == 1u);
        }
    }

#if defined(ZCSR_INSTANCE_LAYOUT) && ZCSR_INSTANCE_LAYOUT == ZCSR_LAYOUT_COMPACT
    /* row 29: COMPACT without glVertexAttribIPointer fails init */
    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    test_gl_set_missing_proc("glVertexAttribIPointer", true);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    CHECK(test_platform_destroy_calls() == 1u);
#endif
}

/* ------------------------------------------------------------------------- */
/* Ring cursor, wrap budget, frame boundary (rows 5-7, 17-20, 24-25)         */
/* ------------------------------------------------------------------------- */

static void test_invalid_cursor_latches(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t slot_cap = instanced_slot_cap();

    /* inst_slot >= slots */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        r->inst_slot = (unsigned)ZCSR_GL_INSTANCE_SLOTS;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 0u);
        zcsr_gl_destroy(r);
    }

    /* inst_wraps >= slots */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        r->inst_wraps = (unsigned)ZCSR_GL_INSTANCE_SLOTS;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        zcsr_gl_destroy(r);
    }

    /* inst_frame_off > slot_cap */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        r->inst_frame_off = slot_cap + 1u;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        zcsr_gl_destroy(r);
    }

    /* already latched: advance_frame makes no GL call and leaves cursor */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        r->render_failed = true;
        r->inst_slot = 3u;
        r->inst_frame_off = 123u;
        r->inst_wraps = 2u;
        test_gl_reset_events();
        zcsr_gl_inst_advance_frame(r);
        CHECK(test_gl_call_count() == 0u);
        CHECK(r->inst_slot == 3u);
        CHECK(r->inst_frame_off == 123u);
        CHECK(r->inst_wraps == 2u);
        zcsr_gl_destroy(r);
    }
}

static void test_wrap_budget_and_same_frame_rotation(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t slot_cap = instanced_slot_cap();
    size_t stride = tier_stride();

    /* row 7: wrap budget exhausted -> refused, no latch, no change */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        r->inst_slot = 0u;
        r->inst_wraps = (unsigned)(ZCSR_GL_INSTANCE_SLOTS - 1u);
        r->inst_frame_off = slot_cap;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == false);
        CHECK(r->inst_slot == 0u);
        CHECK(r->inst_wraps == (unsigned)(ZCSR_GL_INSTANCE_SLOTS - 1u));
        CHECK(r->inst_frame_off == slot_cap);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 0u);

        /* one wrap left: rotates, resets offset, writes at slot 1 */
        r->inst_wraps = (unsigned)(ZCSR_GL_INSTANCE_SLOTS - 2u);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(zcsr_gl_renderer_failed(r) == false);
        CHECK(r->inst_slot == 1u);
        CHECK(r->inst_wraps == (unsigned)(ZCSR_GL_INSTANCE_SLOTS - 1u));
        CHECK(r->inst_frame_off == stride);
        {
            size_t si = test_gl_find_first(TEST_GL_EV_BUFFER_SUBDATA, 0);
            CHECK(si != SIZE_MAX);
            if (si != SIZE_MAX) {
                const test_gl_event* e = test_gl_event_at(si);
                CHECK(e->b == (uint64_t)(slot_cap));
                CHECK(e->c == (uint64_t)stride);
            }
        }
        zcsr_gl_destroy(r);
    }

    /* row 6: end of slot requires wrap before offset crosses slot_cap */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        r->inst_slot = 0u;
        r->inst_wraps = 0u;
        r->inst_frame_off = slot_cap - stride / 2u;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_slot == 1u);
        CHECK(r->inst_wraps == 1u);
        CHECK(r->inst_frame_off == stride);
        CHECK(r->inst_slot_fence[0] != NULL);
        zcsr_gl_destroy(r);
    }

    /* row 5: same-frame wrap: leave before switch, enter/write after */
    r = create_persistent();
    if (r) {
        uint64_t writes_before;
        tex = make_texture(r);
        writes_before = (uint64_t)zcsr_gl_instance_map_writes(r);
        r->inst_slot = 0u;
        r->inst_wraps = 0u;
        r->inst_frame_off = slot_cap;
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_slot == 1u);
        CHECK(r->inst_wraps == 1u);
        CHECK(r->inst_frame_off == stride);
        CHECK(r->inst_slot_fence[0] != NULL);
        CHECK((uint64_t)zcsr_gl_instance_map_writes(r) == writes_before + 1u);
        {
            size_t fence = test_gl_find_first(TEST_GL_EV_FENCE_SYNC, 0);
            size_t draw = test_gl_find_first(TEST_GL_EV_DRAW_INSTANCED, 0);
            CHECK(fence != SIZE_MAX && draw != SIZE_MAX);
            if (fence != SIZE_MAX && draw != SIZE_MAX) CHECK(fence < draw);
        }
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 0u);
        zcsr_gl_destroy(r);
    }
}

static void test_frame_boundary_leave(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();

    /* rows 17-18: normal frame boundary leaves a fence, rotates, resets */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_slot == 0u && r->inst_frame_off == stride);
        test_gl_reset_events();
        zcsr_gl_inst_advance_frame(r);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
        CHECK(r->inst_slot == 1u);
        CHECK(r->inst_frame_off == 0u);
        CHECK(r->inst_wraps == 0u);
        CHECK(r->inst_slot_fence[0] != NULL);
        CHECK(zcsr_gl_renderer_failed(r) == false);
        zcsr_gl_destroy(r);
    }

    /* row 19: failed leave at boundary latches, cursor unchanged */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        (void)tex;
        r->inst_slot = 0u;
        r->inst_frame_off = stride;
        r->inst_wraps = 1u;
        test_gl_set_fence_sync_null(true);
        test_gl_reset_events();
        zcsr_gl_inst_advance_frame(r);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(r->inst_slot == 0u);
        CHECK(r->inst_frame_off == stride);
        CHECK(r->inst_wraps == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
        test_gl_set_fence_sync_null(false);
        zcsr_gl_destroy(r);
    }
}

/* ------------------------------------------------------------------------- */
/* Fences, diagnostic reads, timeout/failed wait (rows 2-4, 11-16, 21-22)    */
/* ------------------------------------------------------------------------- */

static void test_diagnostic_read_cursor_and_timeout(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();
    size_t upload_bytes_before;
    size_t upload_calls_before;
    size_t map_writes_before;

    /* rows 3, 11, 2: diagnostic draw from non-zero slot does not move cursor */
    r = create_persistent();
    CHECK(r != NULL);
    if (!r) return;
    tex = make_texture(r);
    r->inst_slot = 1u;
    r->inst_frame_off = 2u * stride;
    r->inst_wraps = 0u;
    upload_bytes_before = zcsr_gl_instance_upload_bytes(r);
    upload_calls_before = zcsr_gl_instance_upload_calls(r);
    map_writes_before = zcsr_gl_instance_map_writes(r);
    zcsr_gl_set_instance_upload(r, false);
    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(r->inst_slot == 1u);
    CHECK(r->inst_frame_off == 2u * stride);
    CHECK(r->inst_wraps == 0u);
    CHECK(r->inst_diag_drew == true);
    CHECK(zcsr_gl_instance_upload_bytes(r) == upload_bytes_before);
    CHECK(zcsr_gl_instance_upload_calls(r) == upload_calls_before);
    CHECK(zcsr_gl_instance_map_writes(r) == map_writes_before);
    CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) >= 1u);

    /* writing another slot does not consume inst_diag_drew */
    zcsr_gl_set_instance_upload(r, true);
    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(r->inst_diag_drew == true);

    /* row 2 / 13: first write to slot 0 records a fence, waits; timeout keeps it */
    r->inst_slot = 0u;
    r->inst_frame_off = 0u;
    r->inst_wraps = 0u;
    map_writes_before = zcsr_gl_instance_map_writes(r);
    test_gl_set_client_wait_status(GL_TIMEOUT_EXPIRED);
    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 0u);
    CHECK(zcsr_gl_renderer_failed(r) == false);
    CHECK(r->inst_diag_drew == false); /* cleared after fence is recorded */
    CHECK(r->inst_slot_fence[0] != NULL);
    CHECK(r->inst_frame_off == 0u);
    CHECK(zcsr_gl_instance_map_writes(r) == map_writes_before);
    CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 0u);
    {
        size_t wi = test_gl_find_first(TEST_GL_EV_CLIENT_WAIT_SYNC, 0);
        if (wi != SIZE_MAX) {
            const test_gl_event* e = test_gl_event_at(wi);
            CHECK(e->b == GL_SYNC_FLUSH_COMMANDS_BIT);
            CHECK(e->c == GL_TIMEOUT_IGNORED);
            CHECK(e->d == GL_TIMEOUT_EXPIRED);
        }
    }

    /* retry waits on same fence; satisfied deletes it and writes */
    test_gl_set_client_wait_status(GL_CONDITION_SATISFIED);
    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(r->inst_slot_fence[0] == NULL);
    CHECK(r->inst_frame_off == stride);
    CHECK(zcsr_gl_instance_map_writes(r) == map_writes_before + 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 1u);
    zcsr_gl_destroy(r);
}

static void test_fence_and_wait_failures_latch(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();

    /* row 12: glFenceSync returns NULL while diagnostic read is pending */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        zcsr_gl_set_instance_upload(r, false);
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_diag_drew == true);
        zcsr_gl_set_instance_upload(r, true);
        test_gl_set_fence_sync_null(true);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(r->inst_diag_drew == true); /* fence creation failed before clear */
        CHECK(r->inst_slot_fence[0] == NULL);
        CHECK(r->inst_frame_off == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 0u);
        test_gl_set_fence_sync_null(false);
        zcsr_gl_destroy(r);
    }

    /* row 14: glClientWaitSync returns GL_WAIT_FAILED -> latch, fence kept */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        r->inst_slot = 0u;
        r->inst_frame_off = stride;
        zcsr_gl_inst_advance_frame(r); /* fence[0] */
        zcsr_gl_inst_advance_frame(r); /* fence[1] */
        zcsr_gl_inst_advance_frame(r); /* fence[2], back to slot 0 */
        CHECK(r->inst_slot_fence[0] != NULL);
        CHECK(r->inst_slot == 0u && r->inst_frame_off == 0u);
        test_gl_set_client_wait_status(GL_WAIT_FAILED);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(r->inst_slot_fence[0] != NULL);
        CHECK(r->inst_frame_off == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 0u);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 0u);
        zcsr_gl_destroy(r);
    }

    /* row 16: unrecognized wait status -> latch, fence kept */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        r->inst_slot = 0u;
        r->inst_frame_off = stride;
        zcsr_gl_inst_advance_frame(r);
        zcsr_gl_inst_advance_frame(r);
        zcsr_gl_inst_advance_frame(r);
        CHECK(r->inst_slot_fence[0] != NULL);
        test_gl_set_client_wait_status((GLenum)0x1234u);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(r->inst_slot_fence[0] != NULL);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 0u);
        zcsr_gl_destroy(r);
    }
}

static void test_diagnostic_across_frame_and_slot0_active(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();
    uint64_t map_writes;

    /* row 21: flag survives frame boundary; later slot-0 write fences/waits */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        zcsr_gl_set_instance_upload(r, false);
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_diag_drew == true);
        zcsr_gl_inst_advance_frame(r);
        CHECK(r->inst_diag_drew == true);
        CHECK(r->inst_slot == 1u);
        zcsr_gl_set_instance_upload(r, true);
        r->inst_slot = 0u;
        r->inst_frame_off = 0u;
        r->inst_wraps = 0u;
        test_gl_set_client_wait_status(GL_ALREADY_SIGNALED);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_diag_drew == false);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 1u);
        CHECK(r->inst_slot_fence[0] == NULL);
        zcsr_gl_destroy(r);
    }

    /* row 22: diagnostic draw while slot 0 is Active same frame */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        map_writes = (uint64_t)zcsr_gl_instance_map_writes(r);
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_slot == 0u && r->inst_frame_off == stride);
        zcsr_gl_set_instance_upload(r, false);
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_slot == 0u);
        CHECK(r->inst_frame_off == stride);
        CHECK(r->inst_diag_drew == true);
        zcsr_gl_set_instance_upload(r, true);
        test_gl_set_client_wait_status(GL_CONDITION_SATISFIED);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_diag_drew == false);
        CHECK(r->inst_frame_off == 2u * stride);
        CHECK((uint64_t)zcsr_gl_instance_map_writes(r) == map_writes + 2u);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 1u);
        zcsr_gl_destroy(r);
    }
}

static void test_upload_toggle_degraded_inert(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t before;

    /* row 4: degraded backend toggle is inert; upload proceeds, no diag state */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        before = zcsr_gl_instance_upload_bytes(r);
        zcsr_gl_set_instance_upload(r, false);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(r->inst_diag_drew == false);
        CHECK(zcsr_gl_instance_upload_bytes(r) > before);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 1u);
        zcsr_gl_set_instance_upload(r, true);
        zcsr_gl_destroy(r);
    }
}

/* ------------------------------------------------------------------------- */
/* State cache (rows 46-50)                                                  */
/* ------------------------------------------------------------------------- */

static void test_state_cache_domains(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
#if ZCSR_LAYOUT_HAS_PLAIN
    zcsr_gl_texture tex2;
#endif

    r = create_degraded();
    CHECK(r != NULL);
    if (!r) return;
    tex = make_texture(r);

    /* initial draw populates cache; second identical draw is a cache hit for
     * program/viewport/u_view/samplers/texture; VAO is unbound by end_state */
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(r->st_vp_valid == true);
    CHECK(r->st_program_valid == true);
    CHECK(r->st_uview_valid == true);
    CHECK(r->st_vao_valid == true);
    CHECK(r->st_cache_vao == 0u); /* end_state unbinds VAO 0 and records it */
    CHECK(r->st_tex0_valid == true);

    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_VIEWPORT) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_USE_PROGRAM) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM2F) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM1I) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_BIND_TEXTURE) == 0u);
    /* row 50: active texture is established even on a texture-cache hit */
    CHECK(test_gl_count_events(TEST_GL_EV_ACTIVE_TEXTURE) >= 1u);
    {
        size_t active = test_gl_find_first(TEST_GL_EV_ACTIVE_TEXTURE, 0);
        size_t bind = test_gl_find_first(TEST_GL_EV_BIND_TEXTURE, 0);
        if (bind != SIZE_MAX) {
            CHECK(active != SIZE_MAX && active < bind);
        }
    }

    /* row 47: program unchanged, drawable resized -> viewport + u_view only */
    test_gl_reset_events();
    r->width = 800;
    r->height = 600;
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_VIEWPORT) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM2F) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM1I) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_USE_PROGRAM) == 0u);
    {
        size_t vi = test_gl_find_first(TEST_GL_EV_VIEWPORT, 0);
        if (vi != SIZE_MAX) {
            const test_gl_event* e = test_gl_event_at(vi);
            CHECK(e->a == 0u && e->b == 0u);
            CHECK(e->c == 800u && e->d == 600u);
        }
    }

    /* row 48/49: external state change + explicit invalidation rebuilds all */
    zcsr_gl_state_cache_invalidate(r);
    CHECK(r->st_vp_valid == false);
    CHECK(r->st_program_valid == false);
    CHECK(r->st_uview_valid == false);
    CHECK(r->st_vao_valid == false);
    CHECK(r->st_tex0_valid == false);
    CHECK(r->st_tex1_valid == false);
    test_gl_reset_events();
    CHECK(draw_any_instances(r, tex, 1u) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_VIEWPORT) == 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_USE_PROGRAM) >= 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM2F) >= 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM1I) >= 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_BIND_TEXTURE) >= 1u);
    CHECK(test_gl_count_events(TEST_GL_EV_BIND_VERTEX_ARRAY) >= 1u);

    /* row 49: texture deletion invalidates texture cache domains */
    zcsr_gl_texture_destroy(r, tex);
    CHECK(r->st_tex0_valid == false);
    CHECK(r->st_tex1_valid == false);

#if ZCSR_LAYOUT_HAS_PLAIN
    /* row 46: program A -> B -> A re-uploads fixed uniforms on each switch */
    tex = make_texture(r);
    tex2 = make_texture(r);
    (void)tex2;
    {
        static zcsr_gl_instance_plain prec;
        memset(&prec, 0, sizeof(prec));
        prec.cx = 10.0f; prec.cy = 10.0f; prec.w = 4.0f; prec.h = 4.0f;
        prec.u0 = 0.0f; prec.v0 = 0.0f; prec.u1 = 1.0f; prec.v1 = 1.0f;
        prec.a = 1.0f;

        CHECK(zcsr_gl_draw_instances_plain(r, tex, &prec, 1u) == 1u);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_USE_PROGRAM) >= 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM2F) >= 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM1I) >= 1u);
        test_gl_reset_events();
        CHECK(zcsr_gl_draw_instances_plain(r, tex, &prec, 1u) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_USE_PROGRAM) >= 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM2F) >= 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNIFORM1I) >= 1u);
    }
#endif

    zcsr_gl_destroy(r);
}

/* ------------------------------------------------------------------------- */
/* Plain ring (row 60, row 28) and inst_orphan (row 61)                      */
/* ------------------------------------------------------------------------- */

#if ZCSR_LAYOUT_HAS_PLAIN
static zcsr_gl_instance_plain g_plain_records[ZCSR_GL_MAX_INSTANCES + 8u];

static void init_plain_records(size_t count) {
    size_t i;
    for (i = 0; i < count && i < sizeof(g_plain_records) / sizeof(g_plain_records[0]); ++i) {
        memset(&g_plain_records[i], 0, sizeof(g_plain_records[i]));
        g_plain_records[i].cx = 1.0f; g_plain_records[i].cy = 1.0f;
        g_plain_records[i].w = 1.0f; g_plain_records[i].h = 1.0f;
        g_plain_records[i].u0 = 0.0f; g_plain_records[i].v0 = 0.0f;
        g_plain_records[i].u1 = 1.0f; g_plain_records[i].v1 = 1.0f;
        g_plain_records[i].a = 1.0f;
    }
}

static void test_plain_ring_boundary(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t plain_cap = (size_t)ZCSR_GL_MAX_INSTANCES * sizeof(zcsr_gl_instance_plain);

    /* row 60: two same-frame plain uploads exceeding one slot wrap/reset */
    r = create_degraded();
    CHECK(r != NULL);
    if (!r) return;
    tex = make_texture(r);
    init_plain_records(8u);
    CHECK(r->plain_slot == 0u && r->plain_frame_off == 0u);
    /* first call fills slot 0 exactly (chunked at MAX, though count=MAX here) */
    test_gl_reset_events();
    CHECK(zcsr_gl_draw_instances_plain(r, tex, g_plain_records,
                                       (size_t)ZCSR_GL_MAX_INSTANCES) ==
          (size_t)ZCSR_GL_MAX_INSTANCES);
    CHECK(r->plain_slot == 0u);
    CHECK(r->plain_frame_off == plain_cap);
    CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_FINISH) == 0u);
    CHECK(r->inst_diag_drew == false);
    CHECK(r->inst_slot == 0u && r->inst_frame_off == 0u && r->inst_wraps == 0u);
    {
        size_t di = test_gl_find_first(TEST_GL_EV_DRAW_INSTANCED, 0);
        CHECK(di != SIZE_MAX);
        if (di != SIZE_MAX) {
            CHECK(test_gl_event_at(di)->a == GL_TRIANGLE_STRIP);
            CHECK(test_gl_event_at(di)->c == 4u);
            CHECK(test_gl_event_at(di)->d == (uint64_t)ZCSR_GL_MAX_INSTANCES);
        }
    }
    /* second same-frame upload wraps to slot 1 with offset reset (2*40) */
    test_gl_reset_events();
    CHECK(zcsr_gl_draw_instances_plain(r, tex, g_plain_records, 2u) == 2u);
    CHECK(r->plain_slot == 1u);
    CHECK(r->plain_frame_off == 2u * sizeof(zcsr_gl_instance_plain));
    CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 0u);
    {
        size_t bi = test_gl_find_first(TEST_GL_EV_BUFFER_SUBDATA, 0);
        CHECK(bi != SIZE_MAX);
        if (bi != SIZE_MAX) {
            const test_gl_event* e = test_gl_event_at(bi);
            CHECK(e->a == GL_ARRAY_BUFFER);
            CHECK(e->b == (uint64_t)plain_cap); /* slot 1 base */
            CHECK(e->c == (uint64_t)(2u * sizeof(zcsr_gl_instance_plain)));
        }
    }
    CHECK(r->inst_slot == 0u && r->inst_frame_off == 0u && r->inst_wraps == 0u);
    CHECK(r->inst_diag_drew == false);
    zcsr_gl_destroy(r);

    /* row 60: batch larger than ZCSR_GL_MAX_INSTANCES splits into <=MAX chunks */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        init_plain_records((size_t)ZCSR_GL_MAX_INSTANCES + 1u);
        test_gl_reset_events();
        CHECK(zcsr_gl_draw_instances_plain(r, tex, g_plain_records,
                                           (size_t)ZCSR_GL_MAX_INSTANCES + 1u) ==
              (size_t)ZCSR_GL_MAX_INSTANCES + 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 2u);
        {
            size_t first = test_gl_find_first(TEST_GL_EV_DRAW_INSTANCED, 0);
            size_t second = first == SIZE_MAX ? SIZE_MAX :
                            test_gl_find_first(TEST_GL_EV_DRAW_INSTANCED, first + 1u);
            CHECK(first != SIZE_MAX && second != SIZE_MAX);
            if (first != SIZE_MAX && second != SIZE_MAX) {
                uint64_t c1 = test_gl_event_at(first)->d;
                uint64_t c2 = test_gl_event_at(second)->d;
                CHECK(c1 <= (uint64_t)ZCSR_GL_MAX_INSTANCES);
                CHECK(c2 <= (uint64_t)ZCSR_GL_MAX_INSTANCES);
                CHECK(c1 + c2 == (uint64_t)ZCSR_GL_MAX_INSTANCES + 1u);
            }
        }
        CHECK(r->plain_slot == 1u);
        CHECK(r->plain_frame_off == sizeof(zcsr_gl_instance_plain));
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_FINISH) == 0u);
        CHECK(r->inst_diag_drew == false);
        zcsr_gl_destroy(r);
    }

    /* row 28: latched renderer makes plain submit return 0 with no write */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        r->render_failed = true;
        test_gl_reset_events();
        CHECK(zcsr_gl_draw_instances_plain(r, tex, g_plain_records, 1u) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_SUBDATA) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DRAW_INSTANCED) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_FENCE_SYNC) == 0u);
        zcsr_gl_destroy(r);
    }
}
#endif /* ZCSR_LAYOUT_HAS_PLAIN */

static void test_inst_orphan(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();

    /* row 61: degraded DynamicDraw ring issues glBufferData(..., NULL, STREAM_DRAW)
     * over all slots before each upload */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        zcsr_gl_set_instance_orphan(r, true);
        CHECK(r->inst_orphan == true);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        {
            size_t bi = test_gl_find_first(TEST_GL_EV_BUFFER_DATA, 0);
            CHECK(bi != SIZE_MAX);
            if (bi != SIZE_MAX) {
                const test_gl_event* e = test_gl_event_at(bi);
                CHECK(e->a == GL_ARRAY_BUFFER);
                CHECK(e->b == (uint64_t)instanced_ring_bytes(ZCSR_GL_INSTANCE_SLOTS));
                CHECK(e->c == GL_STREAM_DRAW);
                CHECK(e->ptr == NULL);
            }
        }
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_DATA) == 1u);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_DATA) == 1u);
        zcsr_gl_set_instance_orphan(r, false);
        CHECK(r->inst_orphan == false);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_DATA) == 0u);
        zcsr_gl_destroy(r);
    }

    /* row 61: persistent ring ignores orphan toggle; immutable storage never
     * reallocated */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        CHECK(zcsr_gl_instance_persistent_ready(r) == true);
        zcsr_gl_set_instance_orphan(r, true);
        CHECK(r->inst_orphan == true);
        test_gl_reset_events();
        CHECK(draw_any_instances(r, tex, 1u) == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_DATA) == 0u);
        CHECK(zcsr_gl_instance_map_writes(r) >= 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 0u);
        zcsr_gl_destroy(r);
    }
}

/* ------------------------------------------------------------------------- */
/* Teardown, teardown errors, predicate, fresh renderer (rows 52-56, 59)     */
/* ------------------------------------------------------------------------- */

static void test_teardown_paths(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t stride = tier_stride();

    /* row 52: destroy while current slot has no fence -> teardown barrier */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        tex = make_texture(r);
        (void)tex;
        CHECK(r->inst_slot == 0u);
        CHECK(r->inst_slot_fence[0] == NULL);
        test_gl_reset_events();
        zcsr_gl_destroy(r);
        {
            size_t fi = test_gl_find_first(TEST_GL_EV_FINISH, 0);
            size_t ui = test_gl_find_first(TEST_GL_EV_UNMAP_BUFFER, 0);
            CHECK(fi != SIZE_MAX);
            CHECK(ui != SIZE_MAX);
            if (fi != SIZE_MAX && ui != SIZE_MAX) CHECK(fi < ui);
        }
        CHECK(test_platform_destroy_calls() == 1u);
    }

    /* teardown persistent with fences: finish -> deleteSync -> unmap */
    r = create_persistent();
    if (r) {
        tex = make_texture(r);
        (void)tex;
        r->inst_slot = 0u;
        r->inst_frame_off = stride;
        zcsr_gl_inst_advance_frame(r);
        CHECK(r->inst_slot_fence[0] != NULL);
        test_gl_reset_events();
        zcsr_gl_destroy(r);
        {
            size_t fi = test_gl_find_first(TEST_GL_EV_FINISH, 0);
            size_t di = test_gl_find_first(TEST_GL_EV_DELETE_SYNC, 0);
            size_t ui = test_gl_find_first(TEST_GL_EV_UNMAP_BUFFER, 0);
            CHECK(fi != SIZE_MAX && di != SIZE_MAX && ui != SIZE_MAX);
            if (fi != SIZE_MAX && di != SIZE_MAX && ui != SIZE_MAX) {
                CHECK(fi < di);
                CHECK(di < ui);
            }
        }
        CHECK(test_platform_destroy_calls() == 1u);
    }

    /* degraded normal teardown never calls glFinish or unmap */
    r = create_degraded();
    if (r) {
        tex = make_texture(r);
        (void)tex;
        test_gl_reset_events();
        zcsr_gl_destroy(r);
        CHECK(test_gl_count_events(TEST_GL_EV_FINISH) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNMAP_BUFFER) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_BUFFER) >= 1u);
        CHECK(test_platform_destroy_calls() == 1u);
    }

    /* row 53: make_current fails then destroy -> zero GL calls */
    r = create_persistent();
    if (r) {
        test_platform_set_make_current_result(false);
        test_gl_reset_events();
        zcsr_gl_destroy(r);
        CHECK(test_gl_call_count() == 0u);
        CHECK(test_platform_destroy_calls() == 1u);
        test_platform_set_make_current_result(true);
    }

    /* row 54: destroy after render_failed -> no GL cleanup relied upon */
    r = create_persistent();
    if (r) {
        CHECK(r->inst_slot == 0u);
        test_gl_set_fence_sync_null(true);
        r->inst_frame_off = stride;
        zcsr_gl_inst_advance_frame(r); /* latches via glFenceSync NULL */
        CHECK(zcsr_gl_renderer_failed(r) == true);
        test_gl_set_fence_sync_null(false);
        test_gl_reset_events();
        zcsr_gl_destroy(r);
        CHECK(test_gl_call_count() == 0u);
        CHECK(test_platform_destroy_calls() == 1u);
    }
}

static void test_teardown_drain_errors(void) {
    zcsr_gl_renderer* r;

    /* row 59 teardown: preflight drain error skips all remaining GL cleanup */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        test_gl_reset_events();
        test_gl_queue_error(GL_INVALID_ENUM);
        zcsr_gl_destroy(r);
        CHECK(test_platform_destroy_calls() == 1u);
        CHECK(test_gl_count_events(TEST_GL_EV_FINISH) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_CLIENT_WAIT_SYNC) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_UNMAP_BUFFER) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_BUFFER) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_PROGRAM) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_TEXTURE) == 0u);
        CHECK(test_gl_count_events(TEST_GL_EV_DELETE_VERTEX_ARRAY) == 0u);
    }

    /* row 59 teardown: error after persistent glFinish skips fence delete,
     * unmap and module GL destroy; platform_destroy still runs */
    r = create_persistent();
    if (r) {
        test_gl_reset_events();
        test_gl_set_post_finish_error(GL_INVALID_ENUM);
        zcsr_gl_destroy(r);
        CHECK(test_platform_destroy_calls() == 1u);
        {
            size_t fi = test_gl_find_first(TEST_GL_EV_FINISH, 0);
            CHECK(fi != SIZE_MAX);
            if (fi != SIZE_MAX) {
                CHECK(test_gl_count_events_from(TEST_GL_EV_DELETE_SYNC, fi + 1u) == 0u);
                CHECK(test_gl_count_events_from(TEST_GL_EV_UNMAP_BUFFER, fi + 1u) == 0u);
                CHECK(test_gl_count_events_from(TEST_GL_EV_DELETE_BUFFER, fi + 1u) == 0u);
                CHECK(test_gl_count_events_from(TEST_GL_EV_DELETE_PROGRAM, fi + 1u) == 0u);
                CHECK(test_gl_count_events_from(TEST_GL_EV_DELETE_TEXTURE, fi + 1u) == 0u);
                CHECK(test_gl_count_events(TEST_GL_EV_DELETE_SYNC) == 0u);
                CHECK(test_gl_count_events(TEST_GL_EV_UNMAP_BUFFER) == 0u);
            }
        }
    }
}

static void test_renderer_failed_predicate_and_fresh_state(void) {
    zcsr_gl_renderer* r;
    zcsr_gl_texture tex;
    size_t i;

    /* row 56: NULL -> false; read-only call makes no GL call */
    CHECK(zcsr_gl_renderer_failed(NULL) == false);
    test_gl_reset_events();
    CHECK(zcsr_gl_renderer_failed(NULL) == false);
    CHECK(test_gl_call_count() == 0u);

    /* unlatched -> false */
    r = create_degraded();
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_renderer_failed(r) == false);
        tex = make_texture(r);
        /* latch through a contract check */
        r->inst_frame_off = instanced_slot_cap() + 1u;
        CHECK(draw_any_instances(r, tex, 1u) == 0u);
        CHECK(zcsr_gl_renderer_failed(r) == true);
        test_gl_reset_events();
        CHECK(zcsr_gl_renderer_failed(r) == true);
        CHECK(test_gl_call_count() == 0u);
        CHECK(r->render_failed == true); /* predicate did not clear latch */
        zcsr_gl_destroy(r);
    }

    /* row 55: new renderer over dirty caller storage starts clean */
    memset(g_renderer_buf.bytes, 0xA5, sizeof(g_renderer_buf.bytes));
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_renderer_failed(r) == false);
        CHECK(r->render_failed == false);
        CHECK(r->inst_skip_upload == false);
        CHECK(r->inst_diag_drew == false);
        CHECK(r->inst_persist_map != NULL);
        CHECK(r->inst_slot == 0u);
        CHECK(r->inst_frame_off == 0u);
        CHECK(r->inst_wraps == 0u);
        CHECK(r->plain_slot == 0u);
        CHECK(r->plain_frame_off == 0u);
        for (i = 0; i < (size_t)ZCSR_INST_PERSISTENT_SLOTS; ++i) {
            CHECK(r->inst_slot_fence[i] == NULL);
        }
        CHECK(r->st_vp_valid == false);
        CHECK(r->st_program_valid == false);
        CHECK(r->st_uview_valid == false);
        CHECK(r->st_vao_valid == false);
        CHECK(r->st_tex0_valid == false);
        CHECK(r->st_tex1_valid == false);
        zcsr_gl_destroy(r);
    }

    /* row 51: create -> destroy -> create re-resolves backend slots */
    r = create_persistent();
    CHECK(r != NULL);
    if (r) {
        zcsr_gl_destroy(r);
        CHECK(test_platform_init_calls() >= 1u);
        CHECK(test_platform_destroy_calls() >= 1u);
        r = create_persistent();
        CHECK(r != NULL);
        if (r) {
            CHECK(zcsr_gl_instance_persistent_ready(r) == true);
            zcsr_gl_destroy(r);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Renderer size / undersized buffer checks (row 58)                         */
/* ------------------------------------------------------------------------- */

static void test_renderer_bytes_contract(void) {
    zcsr_gl_renderer* r;
    size_t required = zcsr_gl_renderer_bytes_required();
    CHECK(required == sizeof(struct zcsr_gl_renderer));
    CHECK(required <= ZCSR_GL_RENDERER_BYTES);
    CHECK(ZCSR_GL_RENDERER_BYTES >= (8u * 1024u * 1024u));

    test_gl_reset();
    CHECK(zcsr_gl_create(NULL, g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES) == NULL);
    CHECK(zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub, NULL,
                         ZCSR_GL_RENDERER_BYTES) == NULL);
    CHECK(zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                         g_renderer_buf.bytes, required - 1u) == NULL);
    CHECK(test_platform_init_calls() == 0u);

    test_gl_reset();
    test_gl_set_version_strings("4.6.0", k_ext_arb);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, required);
    CHECK(r != NULL);
    if (r) zcsr_gl_destroy(r);
}

/* ------------------------------------------------------------------------- */
/* Unified actual-context validation (deployment contract §2.1/§10.3)       */
/* Target-state tests: these will pass once the production validation helper */
/* is wired into zcsr_gl_create; the fake leaf requests Desktop GL 3.3 Core. */
/* ------------------------------------------------------------------------- */

static void expect_actual_context_rejected(const char* version_string,
                                           GLint major, GLint minor,
                                           GLenum profile_mask,
                                           const char* glsl_string) {
    zcsr_gl_renderer* r;
    test_gl_reset();
    test_gl_set_version_strings(version_string, k_ext_arb);
    test_gl_set_context_version(major, minor, profile_mask);
    test_gl_set_shader_version_string(glsl_string);
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r == NULL);
    if (r) zcsr_gl_destroy(r);
    CHECK(test_platform_destroy_calls() == 1u);
    /* Validation must reject before any renderer module initializes. */
    CHECK(test_gl_count_events(TEST_GL_EV_DELETE_PROGRAM) == 0u);
    CHECK(test_gl_count_events(TEST_GL_EV_BUFFER_STORAGE) == 0u);
}

static void test_actual_context_validation(void) {
    zcsr_gl_renderer* r;

    /* Wrong API family despite a desktop-looking request. */
    expect_actual_context_rejected("OpenGL ES 3.0", 3, 0, 0,
                                   "OpenGL ES GLSL ES 3.00");

    /* Desktop family but below the 3.3 floor (string and GL_MAJOR/MINOR). */
    expect_actual_context_rejected("3.2.0", 3, 2, GL_CONTEXT_CORE_PROFILE_BIT, "3.30");
    expect_actual_context_rejected("4.6.0", 3, 2, GL_CONTEXT_CORE_PROFILE_BIT, "3.30");

    /* Missing/wrong profile: compatibility or no profile bits. */
    expect_actual_context_rejected("4.6.0 (Compatibility Profile)", 4, 6,
                                   GL_CONTEXT_COMPATIBILITY_PROFILE_BIT, "4.60");
    expect_actual_context_rejected("4.6.0", 4, 6, 0, "4.60");

    /* Core profile accepted but GLSL below 330 / wrong GLSL ES family. */
    expect_actual_context_rejected("4.6.0", 4, 6, GL_CONTEXT_CORE_PROFILE_BIT, "3.20");
    expect_actual_context_rejected("4.6.0", 4, 6, GL_CONTEXT_CORE_PROFILE_BIT,
                                   "OpenGL ES GLSL ES 3.00");

    /* The 3.3 Core floor is accepted when all actual-context evidence agrees. */
    test_gl_reset();
    test_gl_set_version_strings("3.3.0", k_ext_arb);
    test_gl_set_context_version(3, 3, GL_CONTEXT_CORE_PROFILE_BIT);
    test_gl_set_shader_version_string("3.30");
    r = zcsr_gl_create((zcsr_surface*)(void*)g_surface_stub,
                       g_renderer_buf.bytes, ZCSR_GL_RENDERER_BYTES);
    CHECK(r != NULL);
    if (r) {
        CHECK(zcsr_gl_instance_persistent_ready(r) == true);
        zcsr_gl_destroy(r);
    }
}

int main(void) {
    zcsr_log_config cfg;
    zcsr_log_config_init(&cfg);
    cfg.level = ZCSR_LOG_LEVEL_TRACE;
    cfg.install_stderr_sink = false;
    cfg.enable_crash_ring = false;
    (void)zcsr_log_init(&cfg);

    test_renderer_bytes_contract();
    test_actual_context_validation();
    test_create_buffer_storage_oom();
    test_create_map_null_oom();
    test_create_map_null_no_error();
    test_create_storage_invalid_operation();
    test_create_stale_nonterminal_error_cleared();
    test_create_stale_terminal_error(GL_OUT_OF_MEMORY);
    test_create_stale_terminal_error(ZCSR_GL_CONTEXT_LOST);
    test_create_drain_exhausted();
    test_create_degrade_and_plain_resource_failure();
    test_admission_matrix();
    test_invalid_cursor_latches();
    test_wrap_budget_and_same_frame_rotation();
    test_frame_boundary_leave();
    test_diagnostic_read_cursor_and_timeout();
    test_fence_and_wait_failures_latch();
    test_diagnostic_across_frame_and_slot0_active();
    test_upload_toggle_degraded_inert();
    test_state_cache_domains();
#if ZCSR_LAYOUT_HAS_PLAIN
    test_plain_ring_boundary();
#endif
    test_inst_orphan();
    test_teardown_paths();
    test_teardown_drain_errors();
    test_renderer_failed_predicate_and_fresh_state();

    zcsr_log_shutdown();

    if (g_failures != 0) {
        printf("FAIL: gl backend contract %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("PASS: gl backend contract fake-leaf tests\n");
    return 0;
}