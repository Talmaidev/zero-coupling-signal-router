#include "log_internal.h"

#include <stdio.h>
#include <string.h>

#define ZCSR_LOG_FILE_DEFAULT_BYTES (1024u * 1024u)
#define ZCSR_LOG_FILE_MIN_BYTES     4096u
#define ZCSR_LOG_FILE_DEFAULT_BACKUPS 5u
#define ZCSR_LOG_FILE_MAX_BACKUPS   16u
#define ZCSR_LOG_FILE_PATH_MAX      511u

static zcsr_log_once_state   g_file_once;
static zcsr_log_mutex  g_file_lock;

static char            g_path[ZCSR_LOG_FILE_PATH_MAX + 1];
static uint32_t        g_max_bytes;
static uint16_t        g_backups;
static zcsr_log_os_file g_file = ZCSR_LOG_OS_FILE_INVALID;
static uint64_t        g_bytes;
static bool            g_active;

static void file_primitives_init(void)
{
    zcsr_log_mutex_init(&g_file_lock);
}

static bool ensure_file_lock(void)
{
    zcsr_log_once(&g_file_once, file_primitives_init);
    return true;
}

static void make_backup_name(char* out, size_t cap, uint16_t index)
{
    snprintf(out, cap, "%s.%u", g_path, (unsigned)index);
}

static bool rotate_file(void)
{
    uint16_t i;
    char from[ZCSR_LOG_FILE_PATH_MAX + 16];
    char to[ZCSR_LOG_FILE_PATH_MAX + 16];

    if (g_file != ZCSR_LOG_OS_FILE_INVALID) {
        zcsr_log_os_file_close(g_file);
        g_file = ZCSR_LOG_OS_FILE_INVALID;
    }

    for (i = g_backups; i > 1; --i) {
        make_backup_name(from, sizeof(from), (uint16_t)(i - 1));
        make_backup_name(to, sizeof(to), i);
        (void)zcsr_log_os_file_rename(from, to);
    }
    make_backup_name(to, sizeof(to), 1);
    (void)zcsr_log_os_file_rename(g_path, to);

    g_file = zcsr_log_os_file_open_append(g_path);
    if (g_file == ZCSR_LOG_OS_FILE_INVALID) {
        g_bytes = 0;
        g_active = false;
        return false;
    }
    g_bytes = 0;
    return true;
}

static void file_write(void* user, const zcsr_log_record* record)
{
    char line[ZCSR_LOG_MESSAGE_MAX + 96];
    size_t len;
    bool ok;

    (void)user;
    if (record == NULL || !ensure_file_lock()) {
        return;
    }

    zcsr_log_mutex_lock(&g_file_lock);
    if (g_file == ZCSR_LOG_OS_FILE_INVALID || !g_active) {
        zcsr_log_mutex_unlock(&g_file_lock);
        return;
    }

    len = zcsr_log_format_line(line, sizeof(line), record);
    if (len == 0) {
        zcsr_log_mutex_unlock(&g_file_lock);
        return;
    }

    if (g_max_bytes > 0 && g_bytes > 0 &&
        g_bytes + (uint64_t)len > (uint64_t)g_max_bytes) {
        if (!rotate_file()) {
            zcsr_log_mutex_unlock(&g_file_lock);
            return;
        }
    }

    ok = zcsr_log_os_file_write(g_file, line, len);
    if (ok) {
        g_bytes += (uint64_t)len;
    } else {
        zcsr_log_os_file_close(g_file);
        g_file = ZCSR_LOG_OS_FILE_INVALID;
        g_active = false;
    }
    zcsr_log_mutex_unlock(&g_file_lock);
}

static void file_flush(void* user)
{
    (void)user;
    if (!ensure_file_lock()) {
        return;
    }
    zcsr_log_mutex_lock(&g_file_lock);
    if (g_file != ZCSR_LOG_OS_FILE_INVALID) {
        (void)zcsr_log_os_file_sync(g_file);
    }
    zcsr_log_mutex_unlock(&g_file_lock);
}

bool zcsr_log_file_install(const char* path, uint32_t max_bytes,
                           uint16_t backups)
{
    zcsr_log_os_file new_file;
    zcsr_log_sink sink;
    size_t path_len;
    zcsr_log_os_file old_file;

    if (path == NULL) {
        return false;
    }
    path_len = strlen(path);
    if (path_len == 0 || path_len > ZCSR_LOG_FILE_PATH_MAX) {
        return false;
    }
    if (max_bytes == 0) {
        max_bytes = ZCSR_LOG_FILE_DEFAULT_BYTES;
    }
    if (max_bytes < ZCSR_LOG_FILE_MIN_BYTES) {
        return false;
    }
    if (backups == 0) {
        backups = ZCSR_LOG_FILE_DEFAULT_BACKUPS;
    }
    if (backups > ZCSR_LOG_FILE_MAX_BACKUPS) {
        return false;
    }

    new_file = zcsr_log_os_file_open_append(path);
    if (new_file == ZCSR_LOG_OS_FILE_INVALID) {
        return false;
    }

    if (!ensure_file_lock()) {
        zcsr_log_os_file_close(new_file);
        return false;
    }

    /* Register before publishing the new handle.  add is idempotent by name,
     * so this also repairs a file sink that a caller removed explicitly. */
    zcsr_log_sink_init(&sink, "file", file_write, file_flush, NULL);
    if (!zcsr_log_sink_registry_add(&sink)) {
        zcsr_log_os_file_close(new_file);
        return false;
    }

    zcsr_log_mutex_lock(&g_file_lock);
    old_file = g_file;
    memcpy(g_path, path, path_len + 1);
    g_max_bytes = max_bytes;
    g_backups = backups;
    g_file = new_file;
    g_bytes = zcsr_log_os_file_size(new_file);
    g_active = true;
    zcsr_log_mutex_unlock(&g_file_lock);

    if (old_file != ZCSR_LOG_OS_FILE_INVALID) {
        zcsr_log_os_file_close(old_file);
    }

    return true;
}

void zcsr_log_file_uninstall(void)
{
    zcsr_log_os_file file;

    if (!ensure_file_lock()) {
        return;
    }

    (void)zcsr_log_sink_registry_remove("file");

    zcsr_log_mutex_lock(&g_file_lock);
    file = g_file;
    g_file = ZCSR_LOG_OS_FILE_INVALID;
    g_active = false;
    g_bytes = 0;
    zcsr_log_mutex_unlock(&g_file_lock);

    if (file != ZCSR_LOG_OS_FILE_INVALID) {
        zcsr_log_os_file_close(file);
    }
}
