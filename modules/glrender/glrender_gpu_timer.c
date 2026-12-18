#include "zcsr/platform_predicates.h"
/* glrender_gpu_timer.c — optional GPU elapsed-time query.
 *
 * Desktop OpenGL 3.3 exposes GL_TIME_ELAPSED in core. GLES3 does not; Android
 * uses GL_EXT_disjoint_timer_query through eglGetProcAddress. When the driver
 * lacks the extension, begin() returns false instead of pretending to measure.
 * Query objects are owned by the renderer's caller-provided buffer; no heap. */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/diagnostics.h"

#if ZCSR_PLATFORM_IS_ANDROID
#include <string.h>

#define ZCSR_GL_TIME_ELAPSED_EXT 0x88BF
#define ZCSR_GL_QUERY_RESULT_EXT 0x8866
#define ZCSR_GL_QUERY_RESULT_AVAILABLE_EXT 0x8867

typedef void (*zcsr_pfn_gen_queries)(GLsizei, GLuint*);
typedef void (*zcsr_pfn_begin_query)(GLenum, GLuint);
typedef void (*zcsr_pfn_end_query)(GLenum);
typedef void (*zcsr_pfn_get_query_uiv)(GLuint, GLenum, GLuint*);
typedef void (*zcsr_pfn_get_query_ui64v)(GLuint, GLenum, unsigned long long*);
typedef void (*zcsr_pfn_delete_queries)(GLsizei, GLuint*);

static struct {
    bool checked;
    bool supported;
    zcsr_pfn_gen_queries gen;
    zcsr_pfn_begin_query begin;
    zcsr_pfn_end_query end;
    zcsr_pfn_get_query_uiv available;
    zcsr_pfn_get_query_ui64v result;
    zcsr_pfn_delete_queries del;
} s_timer_ext;

void zcsr_gl_gpu_timer_reset(void) {
    /* Module-local optional entry slots belong to one renderer/context
     * lifetime; each creation re-probes and re-resolves them. */
    memset(&s_timer_ext, 0, sizeof(s_timer_ext));
}

static void zcsr_gl_gpu_timer_load(void) {
    const char* ext;
    if (s_timer_ext.checked) return;
    s_timer_ext.checked = true;
    ext = glGetString(GL_EXTENSIONS);
    if (!ext || !strstr(ext, "GL_EXT_disjoint_timer_query")) {
        ZCSR_LOG_INFO("glrender",
            "GL_EXT_disjoint_timer_query not advertised; GPU timer disabled");
        return;
    }
    s_timer_ext.gen = (zcsr_pfn_gen_queries)zcsr_gl_resolve("glGenQueriesEXT");
    s_timer_ext.begin = (zcsr_pfn_begin_query)zcsr_gl_resolve("glBeginQueryEXT");
    s_timer_ext.end = (zcsr_pfn_end_query)zcsr_gl_resolve("glEndQueryEXT");
    s_timer_ext.available =
        (zcsr_pfn_get_query_uiv)zcsr_gl_resolve("glGetQueryObjectuivEXT");
    s_timer_ext.result =
        (zcsr_pfn_get_query_ui64v)zcsr_gl_resolve("glGetQueryObjectui64vEXT");
    s_timer_ext.del = (zcsr_pfn_delete_queries)zcsr_gl_resolve("glDeleteQueriesEXT");
    s_timer_ext.supported =
        s_timer_ext.gen && s_timer_ext.begin && s_timer_ext.end &&
        s_timer_ext.available && s_timer_ext.result && s_timer_ext.del;
    ZCSR_LOG_INFO("glrender",
        "GL_EXT_disjoint_timer_query %s",
        s_timer_ext.supported ? "available" : "not exposed by driver");
}

static bool zcsr_gl_gpu_timer_ensure(zcsr_gl_renderer* r) {
    if (!r) return false;
    if (r->gpu_timer_queries[0] != 0 && r->gpu_timer_queries[1] != 0) return true;
    if (!s_timer_ext.supported) return false;
    s_timer_ext.gen(2, r->gpu_timer_queries);
    return r->gpu_timer_queries[0] != 0 && r->gpu_timer_queries[1] != 0;
}

bool zcsr_gl_gpu_timer_begin(zcsr_gl_renderer* r) {
    if (!r || r->gpu_timer_active) return false;
    if (!zcsr_gl_make_current(r)) return false;
    zcsr_gl_gpu_timer_load();
    if (!zcsr_gl_gpu_timer_ensure(r)) return false;
    s_timer_ext.begin(ZCSR_GL_TIME_ELAPSED_EXT,
                      r->gpu_timer_queries[r->gpu_timer_write]);
    r->gpu_timer_active = true;
    return true;
}

bool zcsr_gl_gpu_timer_end(zcsr_gl_renderer* r) {
    if (!r || !r->gpu_timer_active) return false;
    s_timer_ext.end(ZCSR_GL_TIME_ELAPSED_EXT);
    r->gpu_timer_active = false;
    r->gpu_timer_read = r->gpu_timer_write;
    r->gpu_timer_write ^= 1;
    r->gpu_timer_pending = true;
    return true;
}

bool zcsr_gl_gpu_timer_last_ms(zcsr_gl_renderer* r, float* out_ms) {
    GLuint available = 0;
    unsigned long long ns = 0;
    if (!r || !out_ms || !r->gpu_timer_pending) return false;
    if (!zcsr_gl_make_current(r)) return false;
    zcsr_gl_gpu_timer_load();
    if (!s_timer_ext.supported) return false;
    s_timer_ext.available(r->gpu_timer_queries[r->gpu_timer_read],
                          ZCSR_GL_QUERY_RESULT_AVAILABLE_EXT, &available);
    if (!available) return false;
    s_timer_ext.result(r->gpu_timer_queries[r->gpu_timer_read],
                       ZCSR_GL_QUERY_RESULT_EXT, &ns);
    r->gpu_timer_pending = false;
    *out_ms = (float)ns / 1000000.0f;
    return true;
}

void zcsr_gl_gpu_timer_destroy(zcsr_gl_renderer* r) {
    if (!r) return;
    if (r->gpu_timer_queries[0] != 0 || r->gpu_timer_queries[1] != 0) {
        /* GLES3 core has no glDeleteQueries symbol; the query objects were
         * created through the EXT entry, so release them through the matching
         * glDeleteQueriesEXT entry loaded in s_timer_ext. */
        if (s_timer_ext.supported && s_timer_ext.del)
            s_timer_ext.del(2, r->gpu_timer_queries);
        r->gpu_timer_queries[0] = 0;
        r->gpu_timer_queries[1] = 0;
    }
    r->gpu_timer_active = false;
    r->gpu_timer_pending = false;
    r->gpu_timer_write = 0;
    r->gpu_timer_read = 0;
}
#else
void zcsr_gl_gpu_timer_reset(void) {
    /* Desktop GL query entries are loader-bound and per-context state lives in
     * the renderer; no module-local optional cache exists on this path. */
}

static bool zcsr_gl_gpu_timer_ensure(zcsr_gl_renderer* r) {
    if (!r) return false;
    if (r->gpu_timer_queries[0] != 0 && r->gpu_timer_queries[1] != 0) return true;
    glGenQueries(2, r->gpu_timer_queries);
    return r->gpu_timer_queries[0] != 0 && r->gpu_timer_queries[1] != 0;
}

bool zcsr_gl_gpu_timer_begin(zcsr_gl_renderer* r) {
    if (!r || r->gpu_timer_active) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_gpu_timer_ensure(r)) return false;
    glBeginQuery(GL_TIME_ELAPSED, r->gpu_timer_queries[r->gpu_timer_write]);
    r->gpu_timer_active = true;
    return true;
}

bool zcsr_gl_gpu_timer_end(zcsr_gl_renderer* r) {
    if (!r || !r->gpu_timer_active) return false;
    glEndQuery(GL_TIME_ELAPSED);
    r->gpu_timer_active = false;
    r->gpu_timer_read = r->gpu_timer_write;
    r->gpu_timer_write ^= 1;
    r->gpu_timer_pending = true;
    return true;
}

bool zcsr_gl_gpu_timer_last_ms(zcsr_gl_renderer* r, float* out_ms) {
    GLint available = 0;
#if ZCSR_PLATFORM_IS_WINDOWS
    unsigned long long ns = 0;
#else
    GLuint64 ns = 0;
#endif
    if (!r || !out_ms || !r->gpu_timer_pending) return false;
    if (!zcsr_gl_make_current(r)) return false;
    glGetQueryObjectiv(r->gpu_timer_queries[r->gpu_timer_read],
                       GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available) return false;
    glGetQueryObjectui64v(r->gpu_timer_queries[r->gpu_timer_read],
                          GL_QUERY_RESULT, &ns);
    r->gpu_timer_pending = false;
    /* Some desktop drivers return a sentinel/partial value when the query
     * result is not yet coherent even though AVAILABLE reports true. A frame
     * above one second is not a measurement; report unavailable instead of
     * feeding garbage into perf logs. */
    if (ns == 0 || ns > 1000000000ull) return false;
    *out_ms = (float)ns / 1000000.0f;
    return true;
}

void zcsr_gl_gpu_timer_destroy(zcsr_gl_renderer* r) {
    if (!r) return;
    if (r->gpu_timer_queries[0] != 0 || r->gpu_timer_queries[1] != 0) {
        glDeleteQueries(2, r->gpu_timer_queries);
        r->gpu_timer_queries[0] = 0;
        r->gpu_timer_queries[1] = 0;
    }
    r->gpu_timer_active = false;
    r->gpu_timer_pending = false;
    r->gpu_timer_write = 0;
    r->gpu_timer_read = 0;
}
#endif
