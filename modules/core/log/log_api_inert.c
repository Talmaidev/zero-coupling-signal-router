#include "zcsr/log.h"

#include <string.h>

/*
 * Tier 0: a freestanding, dependency-free implementation of the public log
 * contract.  Every call is a constant-time no-op; the macros in diagnostics.h
 * are also stripped when ZCSR_LOG_COMPILE_LEVEL is 6, so a tier-0 build has no
 * formatting, no varargs and no platform calls at the call site.
 */

void zcsr_log_config_init(zcsr_log_config* config)
{
    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    config->struct_size = (uint32_t)sizeof(*config);
    config->level = ZCSR_LOG_LEVEL_INFO;
    config->overflow = ZCSR_LOG_OVERFLOW_DROP_NEWEST;
    config->queue_capacity = 0;
    config->install_stderr_sink = false;
    config->enable_crash_ring = false;
}

void zcsr_log_sink_init(zcsr_log_sink* sink,
                        const char* name,
                        zcsr_log_sink_write_fn write,
                        zcsr_log_sink_flush_fn flush,
                        void* user)
{
    if (sink == NULL) {
        return;
    }
    memset(sink, 0, sizeof(*sink));
    sink->struct_size = (uint32_t)sizeof(*sink);
    sink->name = name;
    sink->write = write;
    sink->flush = flush;
    sink->user = user;
}

bool zcsr_log_init(const zcsr_log_config* config)
{
    if (config != NULL) {
        if (config->struct_size < (uint32_t)sizeof(*config) ||
            (int)config->level < (int)ZCSR_LOG_LEVEL_TRACE ||
            (int)config->level > (int)ZCSR_LOG_LEVEL_FATAL ||
            (config->overflow != ZCSR_LOG_OVERFLOW_DROP_NEWEST &&
             config->overflow != ZCSR_LOG_OVERFLOW_BLOCK)) {
            return false;
        }
    }
    return true;
}

void zcsr_log_shutdown(void)
{
}

bool zcsr_log_sink_add(const zcsr_log_sink* sink)
{
    (void)sink;
    return false;
}

bool zcsr_log_sink_remove(const char* name)
{
    (void)name;
    return false;
}

void zcsr_log_set_level(zcsr_log_level level)
{
    (void)level;
}

zcsr_log_level zcsr_log_get_level(void)
{
    return ZCSR_LOG_LEVEL_INFO;
}

bool zcsr_log_set_tag_level(const char* tag, zcsr_log_level level)
{
    (void)tag;
    (void)level;
    return false;
}

bool zcsr_log_get_tag_level(const char* tag, zcsr_log_level* out_level)
{
    (void)tag;
    (void)out_level;
    return false;
}

void zcsr_log_reset_tag_levels(void)
{
}

bool zcsr_log_enabled(zcsr_log_level level, const char* tag)
{
    (void)level;
    (void)tag;
    return false;
}

zcsr_log_status zcsr_log_write(zcsr_log_level level,
                               const char* tag,
                               const char* fmt,
                               ...)
{
    (void)level;
    (void)tag;
    (void)fmt;
    return ZCSR_LOG_STATUS_DISABLED;
}

zcsr_log_status zcsr_log_event(zcsr_log_level level,
                               const char* tag,
                               uint32_t event_id,
                               const zcsr_log_field* fields,
                               size_t count)
{
    (void)level;
    (void)tag;
    (void)event_id;
    (void)fields;
    (void)count;
    return ZCSR_LOG_STATUS_DISABLED;
}

void zcsr_log_flush(uint32_t timeout_ms)
{
    (void)timeout_ms;
}

uint32_t zcsr_log_mode(void)
{
    return 0;
}

const char* zcsr_log_mode_name(void)
{
    return "inert";
}

uint64_t zcsr_log_dropped(void)
{
    return 0;
}

uint64_t zcsr_log_written(void)
{
    return 0;
}

uint64_t zcsr_log_now_ns(void)
{
    return 0;
}

bool zcsr_log_file_open(const char* path, uint32_t max_bytes,
                        uint16_t backups)
{
    (void)path;
    (void)max_bytes;
    (void)backups;
    return false;
}

void zcsr_log_file_close(void)
{
}

bool zcsr_log_crash_open(const char* path)
{
    (void)path;
    return false;
}

void zcsr_log_crash_close(void)
{
}

void zcsr_log_crash_write(const char* tag, const char* text)
{
    (void)tag;
    (void)text;
}

void zcsr_log_crash_flush(void)
{
}
