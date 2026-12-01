#include "log_internal.h"

#include <stdio.h>
#include <string.h>

#ifndef ZCSR_LOG_MODE
#  define ZCSR_LOG_MODE 1
#endif

#if ZCSR_LOG_MODE >= 2
#  include <stdatomic.h>
#  define ZCSR_LOG_ATOMIC(T) _Atomic T
#  define ZCSR_LOG_LOAD(p) atomic_load_explicit((p), memory_order_relaxed)
#  define ZCSR_LOG_STORE(p, v) atomic_store_explicit((p), (v), memory_order_relaxed)
#else
#  define ZCSR_LOG_ATOMIC(T) T
#  define ZCSR_LOG_LOAD(p) (*(p))
#  define ZCSR_LOG_STORE(p, v) (*(p) = (v))
#endif

/* --------------------------------------------------------------- state */

static zcsr_log_once_state  g_state_once;
static zcsr_log_mutex g_state_lock;
static zcsr_log_mutex g_lifecycle_lock;

static zcsr_log_once_state  g_init_once;
static ZCSR_LOG_ATOMIC(int) g_initialized;
static bool           g_explicit_init;
#if ZCSR_LOG_MODE >= 2
static _Atomic bool   g_lazy_init_allowed = true;
#else
static bool           g_lazy_init_allowed = true;
#endif
static zcsr_log_config g_active_config;
static bool           g_active_config_valid;

static ZCSR_LOG_ATOMIC(int) g_level = ZCSR_LOG_DEFAULT_LEVEL;

static char     g_tag_names[ZCSR_LOG_TAG_SLOTS][ZCSR_LOG_TAG_MAX + 1];
static int      g_tag_levels[ZCSR_LOG_TAG_SLOTS];
static bool     g_tag_active[ZCSR_LOG_TAG_SLOTS];
#if ZCSR_LOG_MODE >= 2
static _Atomic uint32_t g_tag_version;
#else
static uint32_t g_tag_version;
#endif

static void state_init(void)
{
    zcsr_log_mutex_init(&g_state_lock);
    zcsr_log_mutex_init(&g_lifecycle_lock);
}

static void ensure_state(void)
{
    zcsr_log_once(&g_state_once, state_init);
}

/* Tag table readers use a seqlock in tiers 2/3: writers take the state lock
 * and bump the version odd/even, readers retry when the version changes.  Tier
 * 1 is documented as single-threaded for configuration, so a plain read is
 * enough. */
#if ZCSR_LOG_MODE >= 2
static uint32_t tag_version_load(void)
{
    return atomic_load_explicit(&g_tag_version, memory_order_acquire);
}

static void tag_version_begin(void)
{
    atomic_fetch_add_explicit(&g_tag_version, 1u, memory_order_acq_rel);
}

static void tag_version_end(void)
{
    atomic_fetch_add_explicit(&g_tag_version, 1u, memory_order_release);
}
#else
static uint32_t tag_version_load(void) { return g_tag_version; }
static void tag_version_begin(void) { ++g_tag_version; }
static void tag_version_end(void) { ++g_tag_version; }
#endif

static int lookup_tag_level(const char* tag)
{
    uint32_t v1 = 0;
    uint32_t v2 = 0;
    int found = -1;
    unsigned i;

    if (tag == NULL || tag[0] == '\0') {
        return -1;
    }

    do {
        v1 = tag_version_load();
        if ((v1 & 1u) != 0u) {
            continue;
        }
        found = -1;
        for (i = 0; i < ZCSR_LOG_TAG_SLOTS; ++i) {
            if (g_tag_active[i] && strcmp(g_tag_names[i], tag) == 0) {
                found = g_tag_levels[i];
                break;
            }
        }
        v2 = tag_version_load();
    } while (v1 != v2 || (v2 & 1u) != 0u);

    return found;
}

static bool level_valid(int level)
{
    return level >= (int)ZCSR_LOG_LEVEL_TRACE &&
           level <= (int)ZCSR_LOG_LEVEL_FATAL;
}

static const char* normalize_tag(const char* tag)
{
    return (tag == NULL || tag[0] == '\0') ? "zcsr" : tag;
}

/* --------------------------------------------------------------- config */

void zcsr_log_config_init(zcsr_log_config* config)
{
    if (config == NULL) {
        return;
    }
    memset(config, 0, sizeof(*config));
    config->struct_size = (uint32_t)sizeof(*config);
    config->level = ZCSR_LOG_DEFAULT_LEVEL;
    config->overflow = ZCSR_LOG_OVERFLOW_DROP_NEWEST;
    config->queue_capacity = 0;
    config->install_stderr_sink = true;
    config->enable_crash_ring = true;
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

bool zcsr_log_config_valid(const zcsr_log_config* config)
{
    if (config == NULL) {
        return false;
    }
    if (config->struct_size < (uint32_t)sizeof(*config)) {
        return false;
    }
    if (!level_valid((int)config->level)) {
        return false;
    }
    if (config->overflow != ZCSR_LOG_OVERFLOW_DROP_NEWEST &&
        config->overflow != ZCSR_LOG_OVERFLOW_BLOCK) {
        return false;
    }
    return true;
}

bool zcsr_log_sink_valid(const zcsr_log_sink* sink)
{
    if (sink == NULL) {
        return false;
    }
    if (sink->struct_size < (uint32_t)sizeof(*sink)) {
        return false;
    }
    if (sink->name == NULL || sink->name[0] == '\0' ||
        strlen(sink->name) > ZCSR_LOG_TAG_MAX) {
        return false;
    }
    return sink->write != NULL;
}

/* --------------------------------------------------------------- init */

static bool restore_active_config(void)
{
    zcsr_log_config previous;

    if (!g_active_config_valid) {
        return false;
    }
    previous = g_active_config;

    if (!zcsr_log_sink_registry_init()) {
        g_active_config_valid = false;
        return false;
    }
    if (previous.install_stderr_sink) {
        if (!zcsr_log_sink_add_stderr()) {
            g_active_config_valid = false;
            return false;
        }
    } else {
        (void)zcsr_log_sink_registry_remove("stderr");
    }
    zcsr_log_crash_set_ring(previous.enable_crash_ring);
    if (!zcsr_log_backend_start(&previous)) {
        g_active_config_valid = false;
        return false;
    }

    zcsr_log_mutex_lock(&g_state_lock);
    g_level = (int)previous.level;
    g_initialized = 1;
    zcsr_log_mutex_unlock(&g_state_lock);
    return true;
}

static bool apply_config_locked(const zcsr_log_config* config,
                                bool explicit_init)
{
    bool restart;

    zcsr_log_mutex_lock(&g_state_lock);
    if (g_initialized && g_explicit_init) {
        zcsr_log_mutex_unlock(&g_state_lock);
        return true;
    }
    if (!explicit_init && !g_lazy_init_allowed) {
        zcsr_log_mutex_unlock(&g_state_lock);
        return false;
    }
    restart = g_initialized != 0;
    g_initialized = 0;
    zcsr_log_mutex_unlock(&g_state_lock);

    if (restart) {
        zcsr_log_backend_stop();
    }

    if (!zcsr_log_sink_registry_init()) {
        goto failed;
    }

    if (config->install_stderr_sink) {
        if (!zcsr_log_sink_add_stderr()) {
            goto failed;
        }
    } else {
        (void)zcsr_log_sink_registry_remove("stderr");
    }

    zcsr_log_crash_set_ring(config->enable_crash_ring);

    if (!zcsr_log_backend_start(config)) {
        goto failed;
    }

    zcsr_log_mutex_lock(&g_state_lock);
    g_level = (int)config->level;
    g_explicit_init = explicit_init;
    g_lazy_init_allowed = true;
    g_initialized = 1;
    zcsr_log_mutex_unlock(&g_state_lock);
    g_active_config = *config;
    g_active_config_valid = true;

    return true;

failed:
    if (restart && restore_active_config()) {
        return false;
    }
    g_active_config_valid = false;
    return false;
}

static bool apply_config(const zcsr_log_config* config, bool explicit_init)
{
    bool result;

    ensure_state();
    zcsr_log_mutex_lock(&g_lifecycle_lock);
    result = apply_config_locked(config, explicit_init);
    zcsr_log_mutex_unlock(&g_lifecycle_lock);
    return result;
}

static void lazy_init(void)
{
    zcsr_log_config config;
    zcsr_log_config_init(&config);
    (void)apply_config(&config, false);
}

static void ensure_init(void)
{
    if (!ZCSR_LOG_LOAD(&g_initialized) &&
        ZCSR_LOG_LOAD(&g_lazy_init_allowed)) {
        zcsr_log_once(&g_init_once, lazy_init);
    }
}

bool zcsr_log_init(const zcsr_log_config* config)
{
    zcsr_log_config defaults;

    if (config == NULL) {
        zcsr_log_config_init(&defaults);
        config = &defaults;
    }
    if (!zcsr_log_config_valid(config)) {
        return false;
    }
    if (!apply_config(config, true)) {
        return false;
    }
    return true;
}

void zcsr_log_shutdown(void)
{
    bool in_callback;
    bool was_initialized;

    ensure_state();
    zcsr_log_mutex_lock(&g_state_lock);
    in_callback = zcsr_log_sink_in_dispatch() ||
                  zcsr_log_backend_is_worker_thread();
    if (in_callback) {
        was_initialized = g_initialized != 0;
        g_lazy_init_allowed = false;
        zcsr_log_mutex_unlock(&g_state_lock);
        if (was_initialized) {
            zcsr_log_backend_stop();
        }
        return;
    }
    zcsr_log_mutex_unlock(&g_state_lock);

    zcsr_log_mutex_lock(&g_lifecycle_lock);
    zcsr_log_mutex_lock(&g_state_lock);
    was_initialized = g_initialized != 0;
    g_initialized = 0;
    g_explicit_init = false;
    g_lazy_init_allowed = false;
    g_active_config_valid = false;
    zcsr_log_mutex_unlock(&g_state_lock);

    if (was_initialized) {
        zcsr_log_backend_stop();
    }
    zcsr_log_file_uninstall();
    zcsr_log_crash_file_close();
    zcsr_log_sink_registry_shutdown();
    zcsr_log_mutex_unlock(&g_lifecycle_lock);
}

/* --------------------------------------------------------------- control */

bool zcsr_log_sink_add(const zcsr_log_sink* sink)
{
    if (!zcsr_log_sink_valid(sink)) {
        return false;
    }
    if (strcmp(sink->name, "stderr") == 0 ||
        strcmp(sink->name, "file") == 0) {
        return false; /* built-in names are reserved */
    }
    ensure_init();
    return zcsr_log_sink_registry_add(sink);
}

bool zcsr_log_sink_remove(const char* name)
{
    if (name == NULL) {
        return false;
    }
    ensure_init();
    return zcsr_log_sink_registry_remove(name);
}

void zcsr_log_set_level(zcsr_log_level level)
{
    if (!level_valid((int)level)) {
        return;
    }
    ensure_init();
    ZCSR_LOG_STORE(&g_level, (int)level);
}

zcsr_log_level zcsr_log_get_level(void)
{
    int level = ZCSR_LOG_LOAD(&g_level);
    if (!level_valid(level)) {
        level = (int)ZCSR_LOG_DEFAULT_LEVEL;
    }
    return (zcsr_log_level)level;
}

bool zcsr_log_set_tag_level(const char* tag, zcsr_log_level level)
{
    unsigned i;
    unsigned free_slot = ZCSR_LOG_TAG_SLOTS;
    bool ok = false;

    if (tag == NULL || tag[0] == '\0' ||
        strlen(tag) > ZCSR_LOG_TAG_MAX || !level_valid((int)level)) {
        return false;
    }

    ensure_init();
    ensure_state();
    zcsr_log_mutex_lock(&g_state_lock);
    tag_version_begin();

    for (i = 0; i < ZCSR_LOG_TAG_SLOTS; ++i) {
        if (g_tag_active[i] && strcmp(g_tag_names[i], tag) == 0) {
            g_tag_levels[i] = (int)level;
            ok = true;
            break;
        }
        if (!g_tag_active[i] && free_slot == ZCSR_LOG_TAG_SLOTS) {
            free_slot = i;
        }
    }
    if (!ok && free_slot < ZCSR_LOG_TAG_SLOTS) {
        memcpy(g_tag_names[free_slot], tag, strlen(tag) + 1);
        g_tag_levels[free_slot] = (int)level;
        g_tag_active[free_slot] = true;
        ok = true;
    }

    tag_version_end();
    zcsr_log_mutex_unlock(&g_state_lock);
    return ok;
}

bool zcsr_log_get_tag_level(const char* tag, zcsr_log_level* out_level)
{
    int level;

    if (tag == NULL || out_level == NULL) {
        return false;
    }
    ensure_state();
    level = lookup_tag_level(tag);
    if (level < 0) {
        return false;
    }
    *out_level = (zcsr_log_level)level;
    return true;
}

void zcsr_log_reset_tag_levels(void)
{
    ensure_init();
    ensure_state();
    zcsr_log_mutex_lock(&g_state_lock);
    tag_version_begin();
    memset(g_tag_names, 0, sizeof(g_tag_names));
    memset(g_tag_levels, 0, sizeof(g_tag_levels));
    memset(g_tag_active, 0, sizeof(g_tag_active));
    tag_version_end();
    zcsr_log_mutex_unlock(&g_state_lock);
}

bool zcsr_log_enabled(zcsr_log_level level, const char* tag)
{
    int global;
    int tag_level;
    const char* actual_tag;

    if (!level_valid((int)level)) {
        return false;
    }

    global = ZCSR_LOG_LOAD(&g_level);
    if (!level_valid(global)) {
        global = (int)ZCSR_LOG_DEFAULT_LEVEL;
    }

    actual_tag = normalize_tag(tag);
    ensure_state();
    tag_level = lookup_tag_level(actual_tag);
    if (tag_level >= 0) {
        global = tag_level;
    }

    return (int)level >= global;
}

/* ---------------------------------------------------------------- emit */

static void fill_record(zcsr_log_record* record,
                        zcsr_log_level level,
                        const char* tag,
                        const char* message)
{
    memset(record, 0, sizeof(*record));
    record->struct_size = (uint32_t)sizeof(*record);
    record->level = level;
    record->tag = normalize_tag(tag);
    record->message = message;
    record->timestamp_ns = zcsr_log_os_now_ns();
    record->thread_id = zcsr_log_os_thread_id();
}

static void emit_nested(const zcsr_log_record* record)
{
    char line[ZCSR_LOG_MESSAGE_MAX + 64];
    size_t len;

    len = zcsr_log_format_line(line, sizeof(line), record);
    if (len > 0) {
        (void)zcsr_log_os_write(ZCSR_LOG_FD_STDERR, record->level, line, len);
    }
}

static zcsr_log_status submit(zcsr_log_record* record)
{
    zcsr_log_crash_push(record);

    /* A message emitted from a sink callback must never re-enter the sink
     * registry or the queue.  Send it to the OS stderr channel instead. */
    if (zcsr_log_sink_in_dispatch()) {
        emit_nested(record);
        return ZCSR_LOG_STATUS_ACCEPTED;
    }

    return zcsr_log_backend_write(record);
}

zcsr_log_status zcsr_log_write(zcsr_log_level level,
                              const char* tag,
                              const char* fmt,
                              ...)
{
    char message[ZCSR_LOG_MESSAGE_MAX + 1];
    zcsr_log_record record;
    va_list args;
    int written;

    if (!level_valid((int)level) || fmt == NULL) {
        return ZCSR_LOG_STATUS_INVALID;
    }
    if (!zcsr_log_enabled(level, tag)) {
        return ZCSR_LOG_STATUS_FILTERED;
    }

    ensure_init();
    if (!ZCSR_LOG_LOAD(&g_initialized) &&
        !ZCSR_LOG_LOAD(&g_lazy_init_allowed)) {
        return ZCSR_LOG_STATUS_DISABLED;
    }

    va_start(args, fmt);
    written = vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    if (written < 0) {
        return ZCSR_LOG_STATUS_INVALID;
    }

    fill_record(&record, level, tag, message);
    return submit(&record);
}

zcsr_log_status zcsr_log_event(zcsr_log_level level,
                               const char* tag,
                               uint32_t event_id,
                               const zcsr_log_field* fields,
                               size_t count)
{
    char json[ZCSR_LOG_MESSAGE_MAX + 1];
    zcsr_log_record record;
    size_t i;

    if (!level_valid((int)level)) {
        return ZCSR_LOG_STATUS_INVALID;
    }
    if (count > 0 && fields == NULL) {
        return ZCSR_LOG_STATUS_INVALID;
    }
    for (i = 0; i < count; ++i) {
        if (fields[i].key == NULL || fields[i].key[0] == '\0' ||
            (int)fields[i].type < 0 || (int)fields[i].type > 5) {
            return ZCSR_LOG_STATUS_INVALID;
        }
    }
    if (!zcsr_log_enabled(level, tag)) {
        return ZCSR_LOG_STATUS_FILTERED;
    }

    ensure_init();
    if (!ZCSR_LOG_LOAD(&g_initialized) &&
        !ZCSR_LOG_LOAD(&g_lazy_init_allowed)) {
        return ZCSR_LOG_STATUS_DISABLED;
    }

    fill_record(&record, level, tag, json);
    (void)zcsr_log_format_event(json, sizeof(json), &record, event_id,
                                fields, count);
    record.message = json;
    return submit(&record);
}

/* ------------------------------------------------------------- lifecycle */

void zcsr_log_flush(uint32_t timeout_ms)
{
    if (zcsr_log_sink_in_dispatch() || zcsr_log_backend_is_worker_thread()) {
        return;
    }
    ensure_state();
    zcsr_log_mutex_lock(&g_lifecycle_lock);
    zcsr_log_backend_flush(timeout_ms);
    zcsr_log_mutex_unlock(&g_lifecycle_lock);
}

uint32_t zcsr_log_mode(void)
{
    return (uint32_t)ZCSR_LOG_MODE;
}

const char* zcsr_log_mode_name(void)
{
    switch (ZCSR_LOG_MODE) {
    case 0: return "inert";
    case 1: return "sync";
    case 2: return "mutex";
    default: return "async";
    }
}

uint64_t zcsr_log_dropped(void)
{
    return zcsr_log_backend_dropped();
}

uint64_t zcsr_log_written(void)
{
    return zcsr_log_backend_written();
}

uint64_t zcsr_log_now_ns(void)
{
    return zcsr_log_os_now_ns();
}

/* ------------------------------------------------------------------ file */

bool zcsr_log_file_open(const char* path, uint32_t max_bytes,
                        uint16_t backups)
{
    ensure_init();
    return zcsr_log_file_install(path, max_bytes, backups);
}

void zcsr_log_file_close(void)
{
    zcsr_log_file_uninstall();
}

/* ----------------------------------------------------------------- crash */

bool zcsr_log_crash_open(const char* path)
{
    return zcsr_log_crash_file_open(path);
}

void zcsr_log_crash_close(void)
{
    zcsr_log_crash_file_close();
}

void zcsr_log_crash_write(const char* tag, const char* text)
{
    zcsr_log_crash_raw_write(tag, text);
}

void zcsr_log_crash_flush(void)
{
    zcsr_log_crash_ring_flush();
}
