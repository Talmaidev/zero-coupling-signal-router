#ifndef ZCSR_LOG_INTERNAL_H
#define ZCSR_LOG_INTERNAL_H

/*
 * Private interface between the log API, the tier backend and the platform
 * leaf.  Only the log source files in modules/core/log may include this
 * header.  No OS header is included here; the log platform leaf is the only
 * log translation unit that sees <windows.h>, <pthread.h>, <unistd.h>,
 * <android/log.h> or <os/log.h>.  Thread and sync types come from
 * zcsr/thread.h and are implemented by modules/thread's platform leaves.
 */

#include "zcsr/log.h"
#include "zcsr/thread.h"

#include <stddef.h>
#include <stdint.h>

#define ZCSR_LOG_QUEUE_MAX      2048u
#define ZCSR_LOG_QUEUE_DEFAULT  1024u
#define ZCSR_LOG_TAG_SLOTS      32u
#define ZCSR_LOG_SINK_SLOTS     8u
#define ZCSR_LOG_EVENT_MAX      ZCSR_LOG_MESSAGE_MAX

#define ZCSR_LOG_DEFAULT_LEVEL ZCSR_LOG_LEVEL_INFO

/* ------------------------------------------------------------- platform */

typedef enum zcsr_log_fd {
    ZCSR_LOG_FD_STDERR = 0,
    ZCSR_LOG_FD_STDOUT = 1
} zcsr_log_fd;

/* Write one complete, NUL-terminated line.  `level` is passed so that
 * Android logcat and Apple os_log can preserve severity.  Returns the number
 * of bytes accepted by the OS (may be short on a closed pipe). */
size_t zcsr_log_os_write(zcsr_log_fd fd,
                         zcsr_log_level level,
                         const char* line,
                         size_t len);

uint64_t zcsr_log_os_now_ns(void);
uint64_t zcsr_log_os_thread_id(void);

/* Opaque file handle: a POSIX fd or a Win32 HANDLE.  Kept as intptr_t so the
 * rest of the log module never includes an OS header. */
typedef intptr_t zcsr_log_os_file;
#define ZCSR_LOG_OS_FILE_INVALID ((zcsr_log_os_file)-1)

zcsr_log_os_file zcsr_log_os_file_open_append(const char* path);
bool zcsr_log_os_file_write(zcsr_log_os_file file, const char* data, size_t len);
bool zcsr_log_os_file_sync(zcsr_log_os_file file);
uint64_t zcsr_log_os_file_size(zcsr_log_os_file file);
void zcsr_log_os_file_close(zcsr_log_os_file file);
bool zcsr_log_os_file_rename(const char* from, const char* to);
bool zcsr_log_os_file_remove(const char* path);

/* -------------------------------------------------------------- threads */

/* Thread/sync primitives live in modules/thread; the log backend consumes the
 * generic zcsr_* API from zcsr/thread.h. */

/* -------------------------------------------------------------- backend */

bool zcsr_log_backend_start(const zcsr_log_config* config);
void zcsr_log_backend_stop(void);
zcsr_log_status zcsr_log_backend_write(const zcsr_log_record* record);
void zcsr_log_backend_flush(uint32_t timeout_ms);
bool zcsr_log_backend_is_worker_thread(void);
uint64_t zcsr_log_backend_dropped(void);
uint64_t zcsr_log_backend_written(void);

/* ---------------------------------------------------------------- sinks */

bool zcsr_log_sink_registry_init(void);
void zcsr_log_sink_registry_shutdown(void);
bool zcsr_log_sink_registry_add(const zcsr_log_sink* sink);
bool zcsr_log_sink_registry_remove(const char* name);
void zcsr_log_sink_dispatch(const zcsr_log_record* record);
void zcsr_log_sink_flush_all(void);
bool zcsr_log_sink_in_dispatch(void);

/* Install the built-in stderr sink (used by zcsr_log_init defaults). */
bool zcsr_log_sink_add_stderr(void);

/* --------------------------------------------------------------- format */

size_t zcsr_log_format_line(char* out, size_t cap,
                            const zcsr_log_record* record);

/* Build the event JSON object.  Always returns a NUL-terminated, syntactically
 * valid object within `cap`. */
size_t zcsr_log_format_event(char* out, size_t cap,
                             const zcsr_log_record* record,
                             uint32_t event_id,
                             const zcsr_log_field* fields,
                             size_t count);

/* --------------------------------------------------------------- crash */

void zcsr_log_crash_push(const zcsr_log_record* record);
bool zcsr_log_crash_enabled(void);
void zcsr_log_crash_set_ring(bool enabled);

/* Public crash functions are implemented in log_api.c on top of these
 * platform-only primitives.  They do not take the log state lock. */
bool zcsr_log_crash_file_open(const char* path);
void zcsr_log_crash_file_close(void);
void zcsr_log_crash_raw_write(const char* tag, const char* text);
void zcsr_log_crash_ring_flush(void);

/* ---------------------------------------------------------------- file */

bool zcsr_log_file_install(const char* path, uint32_t max_bytes,
                           uint16_t backups);
void zcsr_log_file_uninstall(void);

/* --------------------------------------------------------------- helpers */

/* Validate a config/sink struct.  Returns false when struct_size is too small
 * or a field is out of range.  Implemented in log_api.c. */
bool zcsr_log_config_valid(const zcsr_log_config* config);
bool zcsr_log_sink_valid(const zcsr_log_sink* sink);

#endif /* ZCSR_LOG_INTERNAL_H */
