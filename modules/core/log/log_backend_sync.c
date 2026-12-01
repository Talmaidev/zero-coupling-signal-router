#include "log_internal.h"

#include <string.h>

static uint64_t g_written;
static bool     g_started;

bool zcsr_log_backend_start(const zcsr_log_config* config)
{
    if (config == NULL || config->overflow == ZCSR_LOG_OVERFLOW_BLOCK) {
        return false; /* tier 1 cannot honour a blocking queue contract */
    }
    g_written = 0;
    g_started = true;
    return true;
}

void zcsr_log_backend_stop(void)
{
    /* Nothing to join: tier 1 dispatches on the caller's thread. */
    g_started = false;
}

zcsr_log_status zcsr_log_backend_write(const zcsr_log_record* record)
{
    if (record == NULL) {
        return ZCSR_LOG_STATUS_INVALID;
    }
    if (!g_started) {
        return ZCSR_LOG_STATUS_DISABLED;
    }
    zcsr_log_sink_dispatch(record);
    ++g_written;
    return ZCSR_LOG_STATUS_ACCEPTED;
}

void zcsr_log_backend_flush(uint32_t timeout_ms)
{
    (void)timeout_ms;
    zcsr_log_sink_flush_all();
}

bool zcsr_log_backend_is_worker_thread(void)
{
    return false;
}

uint64_t zcsr_log_backend_dropped(void)
{
    return 0;
}

uint64_t zcsr_log_backend_written(void)
{
    return g_written;
}
