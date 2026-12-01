#include "log_internal.h"

#include <string.h>

static zcsr_log_once_state  g_registry_once;
static zcsr_log_mutex g_registry_lock;
static bool           g_registry_ready;

static zcsr_log_sink g_sinks[ZCSR_LOG_SINK_SLOTS];
static bool          g_sink_active[ZCSR_LOG_SINK_SLOTS];

static _Thread_local int g_in_dispatch;

static void registry_mutex_init(void)
{
    zcsr_log_mutex_init(&g_registry_lock);
}

bool zcsr_log_sink_registry_init(void)
{
    zcsr_log_once(&g_registry_once, registry_mutex_init);
    g_registry_ready = true;
    return true;
}

void zcsr_log_sink_registry_shutdown(void)
{
    unsigned i;

    if (g_in_dispatch > 0) {
        return;
    }
    if (!g_registry_ready) {
        return;
    }

    zcsr_log_mutex_lock(&g_registry_lock);
    for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
        g_sink_active[i] = false;
    }
    zcsr_log_mutex_unlock(&g_registry_lock);
    g_registry_ready = false;
}

bool zcsr_log_sink_registry_add(const zcsr_log_sink* sink)
{
    unsigned i;
    unsigned free_slot = ZCSR_LOG_SINK_SLOTS;
    bool ok = false;

    if (!zcsr_log_sink_valid(sink)) {
        return false;
    }
    if (!zcsr_log_sink_registry_init()) {
        return false;
    }

    zcsr_log_mutex_lock(&g_registry_lock);
    for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
        if (g_sink_active[i] && strcmp(g_sinks[i].name, sink->name) == 0) {
            zcsr_log_mutex_unlock(&g_registry_lock);
            return true; /* idempotent by name */
        }
        if (!g_sink_active[i] && free_slot == ZCSR_LOG_SINK_SLOTS) {
            free_slot = i;
        }
    }
    if (free_slot < ZCSR_LOG_SINK_SLOTS) {
        g_sinks[free_slot] = *sink;
        g_sink_active[free_slot] = true;
        ok = true;
    }
    zcsr_log_mutex_unlock(&g_registry_lock);
    return ok;
}

bool zcsr_log_sink_registry_remove(const char* name)
{
    unsigned i;
    bool ok = false;

    if (name == NULL || !g_registry_ready) {
        return false;
    }

    zcsr_log_mutex_lock(&g_registry_lock);
    for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
        if (g_sink_active[i] && strcmp(g_sinks[i].name, name) == 0) {
            g_sink_active[i] = false;
            memset(&g_sinks[i], 0, sizeof(g_sinks[i]));
            ok = true;
            break;
        }
    }
    zcsr_log_mutex_unlock(&g_registry_lock);
    return ok;
}

void zcsr_log_sink_dispatch(const zcsr_log_record* record)
{
    zcsr_log_sink snapshot[ZCSR_LOG_SINK_SLOTS];
    unsigned count = 0;
    unsigned i;

    if (record == NULL || !g_registry_ready) {
        return;
    }

    zcsr_log_mutex_lock(&g_registry_lock);
    for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
        if (g_sink_active[i]) {
            snapshot[count++] = g_sinks[i];
        }
    }
    zcsr_log_mutex_unlock(&g_registry_lock);

    ++g_in_dispatch;
    for (i = 0; i < count; ++i) {
        if (snapshot[i].write != NULL) {
            snapshot[i].write(snapshot[i].user, record);
        }
    }
    --g_in_dispatch;
}

void zcsr_log_sink_flush_all(void)
{
    zcsr_log_sink snapshot[ZCSR_LOG_SINK_SLOTS];
    unsigned count = 0;
    unsigned i;

    if (!g_registry_ready) {
        return;
    }

    zcsr_log_mutex_lock(&g_registry_lock);
    for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
        if (g_sink_active[i]) {
            snapshot[count++] = g_sinks[i];
        }
    }
    zcsr_log_mutex_unlock(&g_registry_lock);

    ++g_in_dispatch;
    for (i = 0; i < count; ++i) {
        if (snapshot[i].flush != NULL) {
            snapshot[i].flush(snapshot[i].user);
        }
    }
    --g_in_dispatch;
}

bool zcsr_log_sink_in_dispatch(void)
{
    return g_in_dispatch > 0;
}

/* --------------------------------------------------------- stderr sink */

static void stderr_write(void* user, const zcsr_log_record* record)
{
    char line[ZCSR_LOG_MESSAGE_MAX + 80];
    size_t len;

    (void)user;
    len = zcsr_log_format_line(line, sizeof(line), record);
    if (len > 0) {
        (void)zcsr_log_os_write(ZCSR_LOG_FD_STDERR, record->level, line, len);
    }
}

static void stderr_flush(void* user)
{
    (void)user;
}

bool zcsr_log_sink_add_stderr(void)
{
    zcsr_log_sink sink;
    unsigned i;

    if (zcsr_log_sink_registry_init()) {
        zcsr_log_mutex_lock(&g_registry_lock);
        for (i = 0; i < ZCSR_LOG_SINK_SLOTS; ++i) {
            if (g_sink_active[i] && strcmp(g_sinks[i].name, "stderr") == 0) {
                zcsr_log_mutex_unlock(&g_registry_lock);
                return true;
            }
        }
        zcsr_log_mutex_unlock(&g_registry_lock);
    }

    zcsr_log_sink_init(&sink, "stderr", stderr_write, stderr_flush, NULL);
    return zcsr_log_sink_registry_add(&sink);
}
