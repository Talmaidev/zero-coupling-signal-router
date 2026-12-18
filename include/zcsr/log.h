#ifndef ZCSR_LOG_H
#define ZCSR_LOG_H

#include "zcsr/platform_predicates.h"

/*
 * ZCSR logging contract, revision 1.
 *
 * Internal-only status: revision 1 is not part of the 1.0.0 product version pin
 * and must not be tagged or released. This tree remains an internal test tree;
 * do not create a tag for this header; release snapshots track `main` only.
 *
 * This header is the only supported logging surface.  It deliberately does
 * not expose mutexes, atomics, queues or platform handles: those are an
 * implementation detail of the selected log tier.  The API is C17 and C++17
 * compatible, and may be included from freestanding translation units that
 * only use the constants and the compile-time macros.
 *
 * Stability rules:
 *   - Level values 0..5 and the public struct layouts are frozen for rev 1.
 *   - Revision 1 is a full break from the pre-contract logging API. The old
 *     names are intentionally not aliased; this is the contract, not a
 *     compatibility layer.
 *   - The extensible structs (record, config and sink) carry `struct_size` so
 *     that fields may be appended in a later revision without changing the
 *     ABI. `zcsr_log_field` is a fixed value type and is not extensible.
 *   - Functions never allocate log-owned memory and never abort.  Text
 *     formatting uses vsnprintf on the caller thread with fixed stack buffers;
 *     the crash raw path uses no stdio.
 *   - A return value of ZCSR_LOG_STATUS_* describes the call, not the sink.
 *   - Tier 0 strips ZCSR_LOG_* macros, not the public symbols: a direct
 *     zcsr_log_write/event call remains one inert external call, not zero
 *     cost. Hot paths must use the macros.
 */

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZCSR_LOG_API_VERSION 1u

#if ZCSR_COMPILER_IS_GNU_STYLE
#  define ZCSR_PRINTF_FORMAT(fmt_index, first_arg) \
     __attribute__((format(printf, fmt_index, first_arg)))
#else
#  define ZCSR_PRINTF_FORMAT(fmt_index, first_arg)
#endif

/* ------------------------------------------------------------------ levels */

typedef enum zcsr_log_level {
    ZCSR_LOG_LEVEL_TRACE = 0,
    ZCSR_LOG_LEVEL_DEBUG = 1,
    ZCSR_LOG_LEVEL_INFO  = 2,
    ZCSR_LOG_LEVEL_WARN  = 3,
    ZCSR_LOG_LEVEL_ERROR = 4,
    ZCSR_LOG_LEVEL_FATAL = 5
} zcsr_log_level;

/* Result of a single call.  FILTERED is not an error: the level or tag was
 * below the active threshold, so no formatting or queue work was performed. */
typedef enum zcsr_log_status {
    ZCSR_LOG_STATUS_ACCEPTED = 0,
    ZCSR_LOG_STATUS_FILTERED = 1,
    ZCSR_LOG_STATUS_DROPPED  = 2,
    ZCSR_LOG_STATUS_DISABLED = 3,
    ZCSR_LOG_STATUS_INVALID  = 4
} zcsr_log_status;

/* Queue policy used by asynchronous tiers (2 and 3).  DROP_NEWEST is the
 * default and the only policy that is safe on an audio thread: the caller
 * never waits for a full queue.  BLOCK is for diagnostic builds only. */
typedef enum zcsr_log_overflow {
    ZCSR_LOG_OVERFLOW_DROP_NEWEST = 0,
    ZCSR_LOG_OVERFLOW_BLOCK      = 1
} zcsr_log_overflow;

/* ----------------------------------------------------------------- records */

/* A record is only valid for the duration of a sink callback.  `message` is
 * NUL-terminated UTF-8, at most ZCSR_LOG_MESSAGE_MAX bytes (excluding NUL).
 * `tag` is a NUL-terminated UTF-8 label, normally a static string literal.
 * Timestamps are monotonic nanoseconds from an unspecified origin. */
typedef struct zcsr_log_record {
    uint32_t       struct_size;
    zcsr_log_level level;
    const char*    tag;
    const char*    message;
    uint64_t       timestamp_ns;
    uint64_t       thread_id;
} zcsr_log_record;

typedef void (*zcsr_log_sink_write_fn)(void* user, const zcsr_log_record* record);
typedef void (*zcsr_log_sink_flush_fn)(void* user);

/* A sink is copied by zcsr_log_sink_add(); the caller need not keep the
 * struct alive, but `name` and `user` must remain valid until removal.
 * Sink callbacks run on the calling thread in tier 1 and on the single
 * worker thread in tiers 2/3.  A sink must not call zcsr_log_shutdown(). */
typedef struct zcsr_log_sink {
    uint32_t                struct_size;
    const char*             name;
    zcsr_log_sink_write_fn  write;
    zcsr_log_sink_flush_fn  flush;
    void*                   user;
} zcsr_log_sink;

/* Initialisation is optional: the first log call installs the compile-time
 * defaults.  After zcsr_log_shutdown() the lazy path is closed; call
 * zcsr_log_init() explicitly to start again.  zcsr_log_init() is idempotent
 * until zcsr_log_shutdown(); passing NULL is equivalent to a zeroed config
 * with defaults filled in.
 *
 * `queue_capacity` is rounded up to a power of two and clamped to the build
 * limit; 0 selects the tier default.  `enable_crash_ring` only reserves the
 * ring; the crash file itself is opened with zcsr_log_crash_open(). */
typedef struct zcsr_log_config {
    uint32_t            struct_size;
    zcsr_log_level      level;
    zcsr_log_overflow   overflow;
    uint32_t            queue_capacity;
    bool                install_stderr_sink;
    bool                enable_crash_ring;
} zcsr_log_config;

/* Fill a config/sink with the revision-1 defaults.  Always call these before
 * setting individual fields; they set `struct_size` correctly. */
void zcsr_log_config_init(zcsr_log_config* config);
void zcsr_log_sink_init(zcsr_log_sink* sink,
                        const char* name,
                        zcsr_log_sink_write_fn write,
                        zcsr_log_sink_flush_fn flush,
                        void* user);

/* ----------------------------------------------------------------- control */

/* Install the configuration and start the backend.  Returns false for an
 * invalid config, an unavailable tier feature (e.g. BLOCK in tier 1), or a
 * failed worker creation.  A failed call restores the previous configuration;
 * if that restore also fails, logging is left disabled.  Calling it again
 * after a successful init is a no-op that returns true; call
 * zcsr_log_shutdown() first to reconfigure. */
bool zcsr_log_init(const zcsr_log_config* config);

/* Stop new submissions, wait for in-flight producer calls, drain accepted
 * records, stop the worker and close the file/crash handles owned by the log
 * system.  Safe to call more than once.  It may run while producers are
 * logging, but init/configuration must not race it.  Do not call from a sink
 * callback or from the worker thread; those calls only request stop and
 * return, so the owner must finish the shutdown. */
void zcsr_log_shutdown(void);

/* Sink registry.  Names are unique and case-sensitive, at most 31 bytes.
 * "stderr" and "file" are reserved for the built-in sinks.  zcsr_log_sink_add()
 * copies the sink; zcsr_log_sink_remove() removes by name and does not wait for
 * an in-flight callback (the caller owns `user`). */
bool zcsr_log_sink_add(const zcsr_log_sink* sink);
bool zcsr_log_sink_remove(const char* name);

/* Level and tag thresholds.  Tag thresholds are exact-match overrides on top
 * of the global level.  `zcsr_log_set_level` accepts 0..5 only; out-of-range
 * values are ignored.  Tag names longer than 31 bytes are rejected. */
void          zcsr_log_set_level(zcsr_log_level level);
zcsr_log_level zcsr_log_get_level(void);
bool          zcsr_log_set_tag_level(const char* tag, zcsr_log_level level);
bool          zcsr_log_get_tag_level(const char* tag, zcsr_log_level* out_level);
void          zcsr_log_reset_tag_levels(void);
bool          zcsr_log_enabled(zcsr_log_level level, const char* tag);

/* ------------------------------------------------------------------ emit */

/* Format and submit one record.  A NULL tag means "zcsr"; a NULL fmt is
 * invalid.  The formatted message is capped at ZCSR_LOG_MESSAGE_MAX bytes and
 * always NUL-terminated.  Out-of-range levels return INVALID.  The call never
 * waits for queue space unless the configured overflow policy is BLOCK; sink
 * callbacks and short internal locks may still block the caller. */
zcsr_log_status zcsr_log_write(zcsr_log_level level,
                               const char* tag,
                               const char* fmt,
                               ...) ZCSR_PRINTF_FORMAT(3, 4);

/* Structured event fields.  Type numbers 0..5 are frozen. */
typedef enum {
    ZCSR_LOG_FIELD_I64  = 0,
    ZCSR_LOG_FIELD_U64  = 1,
    ZCSR_LOG_FIELD_F64  = 2,
    ZCSR_LOG_FIELD_STR  = 3,
    ZCSR_LOG_FIELD_BOOL = 4,
    ZCSR_LOG_FIELD_PTR  = 5
} zcsr_log_field_type;

typedef struct {
    const char*          key;
    zcsr_log_field_type  type;
    union {
        int64_t     i64;
        uint64_t    u64;
        double      f64;
        const char* str;
        bool        b;
        void*       ptr;
    } v;
} zcsr_log_field;

/* Emit one JSON object through the same filter/queue/sink path:
 *   {"ts":<ns>,"tid":<id>,"level":"INFO","tag":"...","event":<id>,"fields":{...}}
 * The object is capped at ZCSR_LOG_MESSAGE_MAX bytes; when fields do not fit,
 * trailing fields are omitted and "truncated":true is added.  The result is
 * always syntactically valid JSON.  `fields` may be NULL when `count` is 0. */
zcsr_log_status zcsr_log_event(zcsr_log_level level,
                               const char* tag,
                               uint32_t event_id,
                               const zcsr_log_field* fields,
                               size_t count);

/* --------------------------------------------------------------- lifecycle */

/* Ask the backend to drain.  In tier 1 this flushes sinks inline; tiers 2/3
 * wait for the queue to empty and for the worker to finish the current batch,
 * then flush sinks.  `timeout_ms == 0` is a non-blocking sink flush and does
 * not wait for an in-flight dispatch.  Returns after `timeout_ms`, even if the
 * queue is still non-empty; inspect zcsr_log_dropped()/written() if exactness
 * matters.  Calling from a sink callback or the worker thread returns
 * immediately. */
void zcsr_log_flush(uint32_t timeout_ms);

/* Runtime tier (0..3), tier name ("inert", "sync", "mutex", "async") and
 * monotonic counters.  Counters wrap modulo 2^64 and are advisory only. */
uint32_t    zcsr_log_mode(void);
const char* zcsr_log_mode_name(void);
uint64_t    zcsr_log_dropped(void);
uint64_t    zcsr_log_written(void);
uint64_t    zcsr_log_now_ns(void);

/* --------------------------------------------------------------- file sink */

/* Add a built-in rotating file sink.  `max_bytes` 0 selects 1 MiB; values
 * below 4096 are rejected.  `backups` 0 selects 5; valid explicit values are
 * 1..16.  The sink is additive: other sinks continue to receive records.
 * Returns false on invalid arguments or open failure; an active sink is left
 * untouched on failure.  Opening while one is active replaces it atomically
 * after the new file is ready. */
bool zcsr_log_file_open(const char* path, uint32_t max_bytes, uint16_t backups);
void zcsr_log_file_close(void);

/* --------------------------------------------------------------- crash path */

/* Pre-open `path` for append and enable the last-64-record crash ring.  The
 * handle stays open until close; no allocation, stdio or formatting happens
 * at crash time.  Returns false for an invalid path or open failure. */
bool zcsr_log_crash_open(const char* path);
void zcsr_log_crash_close(void);

/* Write one raw line to the crash file (or stderr when no crash file is set).
 * No heap, no locks, no stdio, no vsnprintf.  Intended for a host-installed
 * signal handler; it allocates nothing and takes no log-system locks. */
void zcsr_log_crash_write(const char* tag, const char* text);

/* Dump the last-64 normal-log records in chronological order, then sync the
 * crash file.  No heap, no locks, no stdio. */
void zcsr_log_crash_flush(void);

/* Compile-time limits, exposed so consumers can size buffers without
 * duplicating magic numbers. */
#define ZCSR_LOG_MESSAGE_MAX 511u
#define ZCSR_LOG_TAG_MAX     31u
#define ZCSR_LOG_CRASH_SLOTS 64u

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LOG_H */
