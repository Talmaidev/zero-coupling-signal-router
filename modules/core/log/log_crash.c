#include "log_internal.h"

#if ZCSR_LOG_MODE >= 2
#  include <stdatomic.h>
#endif
#include <string.h>

#define ZCSR_CRASH_TEXT_MAX 255u

typedef struct {
#if ZCSR_LOG_MODE >= 2
    _Atomic uint32_t seq;
    _Atomic bool     busy;
#else
    volatile uint32_t seq;
    volatile bool     busy;
#endif
    zcsr_log_level level;
    char           tag[ZCSR_LOG_TAG_MAX + 1];
    char           message[ZCSR_CRASH_TEXT_MAX + 1];
    uint64_t       timestamp_ns;
    uint64_t       thread_id;
    uint32_t       ticket;
} crash_slot;

static crash_slot g_ring[ZCSR_LOG_CRASH_SLOTS];

#if ZCSR_LOG_MODE >= 2
static _Atomic uint32_t g_head;
static _Atomic bool     g_crash_open;
static _Atomic bool     g_ring_enabled = true;
#else
static volatile uint32_t g_head;
static volatile bool     g_crash_open;
static volatile bool     g_ring_enabled = true;
#endif

static zcsr_log_once_state   g_crash_once;
static zcsr_log_mutex  g_crash_lock;
static zcsr_log_os_file g_crash_file = ZCSR_LOG_OS_FILE_INVALID;

static void crash_primitives_init(void)
{
    zcsr_log_mutex_init(&g_crash_lock);
}

static bool ensure_crash_lock(void)
{
    zcsr_log_once(&g_crash_once, crash_primitives_init);
    return true;
}

#if ZCSR_LOG_MODE >= 2
static uint32_t crash_load_u32(const _Atomic uint32_t* value)
{
    return atomic_load_explicit(value, memory_order_acquire);
}

static void crash_store_u32(_Atomic uint32_t* value, uint32_t v)
{
    atomic_store_explicit(value, v, memory_order_release);
}

static uint32_t crash_fetch_add_u32(_Atomic uint32_t* value, uint32_t v)
{
    return atomic_fetch_add_explicit(value, v, memory_order_acq_rel);
}

static bool crash_load_bool(const _Atomic bool* value)
{
    return atomic_load_explicit(value, memory_order_acquire);
}

static void crash_store_bool(_Atomic bool* value, bool v)
{
    atomic_store_explicit(value, v, memory_order_release);
}

static bool crash_try_lock(_Atomic bool* value)
{
    bool expected = false;
    return atomic_compare_exchange_strong_explicit(
        value, &expected, true, memory_order_acquire, memory_order_relaxed);
}

static void crash_unlock(_Atomic bool* value)
{
    atomic_store_explicit(value, false, memory_order_release);
}
#else
static uint32_t crash_load_u32(const volatile uint32_t* value)
{
    return *value;
}

static void crash_store_u32(volatile uint32_t* value, uint32_t v)
{
    *value = v;
}

static uint32_t crash_fetch_add_u32(volatile uint32_t* value, uint32_t v)
{
    uint32_t old = *value;
    *value = old + v;
    return old;
}

static bool crash_load_bool(const volatile bool* value)
{
    return *value;
}

static void crash_store_bool(volatile bool* value, bool v)
{
    *value = v;
}

static bool crash_try_lock(volatile bool* value)
{
    if (*value) {
        return false;
    }
    *value = true;
    return true;
}

static void crash_unlock(volatile bool* value)
{
    *value = false;
}
#endif

void zcsr_log_crash_set_ring(bool enabled)
{
    crash_store_bool(&g_ring_enabled, enabled);
}

bool zcsr_log_crash_enabled(void)
{
    return crash_load_bool(&g_crash_open) &&
           crash_load_bool(&g_ring_enabled);
}

void zcsr_log_crash_push(const zcsr_log_record* record)
{
    crash_slot* slot;
    uint32_t ticket;
    uint32_t seq;
    size_t tag_len;
    size_t message_len;

    if (record == NULL || !crash_load_bool(&g_crash_open) ||
        !crash_load_bool(&g_ring_enabled)) {
        return;
    }

    ticket = crash_fetch_add_u32(&g_head, 1u);
    slot = &g_ring[ticket % ZCSR_LOG_CRASH_SLOTS];

    if (!crash_try_lock(&slot->busy)) {
        return; /* the slot is already being written; crash data is best effort */
    }

    seq = crash_load_u32(&slot->seq);
    crash_store_u32(&slot->seq, seq + 1u); /* odd: writer active */

    slot->level = record->level;
    slot->timestamp_ns = record->timestamp_ns;
    slot->thread_id = record->thread_id;
    slot->ticket = ticket;

    tag_len = record->tag != NULL ? strlen(record->tag) : 0;
    if (tag_len > ZCSR_LOG_TAG_MAX) {
        tag_len = ZCSR_LOG_TAG_MAX;
    }
    if (tag_len > 0) {
        memcpy(slot->tag, record->tag, tag_len);
    }
    slot->tag[tag_len] = '\0';

    message_len = record->message != NULL ? strlen(record->message) : 0;
    if (message_len > ZCSR_CRASH_TEXT_MAX) {
        message_len = ZCSR_CRASH_TEXT_MAX;
    }
    if (message_len > 0) {
        memcpy(slot->message, record->message, message_len);
    }
    slot->message[message_len] = '\0';

    crash_store_u32(&slot->seq, seq + 2u); /* even: reader may copy */
    crash_unlock(&slot->busy);
}

void zcsr_log_crash_raw_write(const char* tag, const char* text)
{
    char line[ZCSR_LOG_MESSAGE_MAX + 96];
    size_t used = 0;
    size_t tag_len;
    size_t text_len;

    if (tag == NULL || tag[0] == '\0') {
        tag = "crash";
    }
    if (text == NULL) {
        text = "";
    }

    tag_len = 0;
    while (tag[tag_len] != '\0' && tag_len < ZCSR_LOG_TAG_MAX) {
        ++tag_len;
    }
    text_len = 0;
    while (text[text_len] != '\0' && text_len < ZCSR_LOG_MESSAGE_MAX) {
        ++text_len;
    }

    line[used++] = '[';
    line[used++] = 'C';
    line[used++] = 'R';
    line[used++] = 'A';
    line[used++] = 'S';
    line[used++] = 'H';
    line[used++] = ']';
    line[used++] = '[';
    memcpy(line + used, tag, tag_len);
    used += tag_len;
    line[used++] = ']';
    line[used++] = ' ';
    memcpy(line + used, text, text_len);
    used += text_len;
    if (used == 0 || line[used - 1] != '\n') {
        line[used++] = '\n';
    }
    line[used] = '\0';

    if (g_crash_file != ZCSR_LOG_OS_FILE_INVALID) {
        (void)zcsr_log_os_file_write(g_crash_file, line, used);
    } else {
        (void)zcsr_log_os_write(ZCSR_LOG_FD_STDERR, ZCSR_LOG_LEVEL_FATAL,
                                line, used);
    }
}

static const char* crash_level_name(zcsr_log_level level)
{
    switch (level) {
    case ZCSR_LOG_LEVEL_FATAL: return "FATAL";
    case ZCSR_LOG_LEVEL_ERROR: return "ERROR";
    case ZCSR_LOG_LEVEL_WARN:  return "WARN";
    case ZCSR_LOG_LEVEL_INFO:  return "INFO";
    case ZCSR_LOG_LEVEL_DEBUG: return "DEBUG";
    default:                   return "TRACE";
    }
}

static void crash_write_record(zcsr_log_level level, const char* tag,
                               const char* message)
{
    char line[ZCSR_LOG_MESSAGE_MAX + 96];
    const char* level_text = crash_level_name(level);
    size_t used = 0;
    size_t tag_len;
    size_t message_len;

    tag_len = tag != NULL ? strlen(tag) : 0;
    if (tag_len > ZCSR_LOG_TAG_MAX) {
        tag_len = ZCSR_LOG_TAG_MAX;
    }
    message_len = message != NULL ? strlen(message) : 0;
    if (message_len > ZCSR_CRASH_TEXT_MAX) {
        message_len = ZCSR_CRASH_TEXT_MAX;
    }

    line[used++] = '[';
    memcpy(line + used, level_text, strlen(level_text));
    used += strlen(level_text);
    line[used++] = ']';
    line[used++] = '[';
    if (tag_len > 0) {
        memcpy(line + used, tag, tag_len);
        used += tag_len;
    }
    line[used++] = ']';
    line[used++] = ' ';
    if (message_len > 0) {
        memcpy(line + used, message, message_len);
        used += message_len;
    }
    if (message_len == 0 || line[used - 1] != '\n') {
        line[used++] = '\n';
    }
    line[used] = '\0';

    if (g_crash_file != ZCSR_LOG_OS_FILE_INVALID) {
        (void)zcsr_log_os_file_write(g_crash_file, line, used);
    } else {
        (void)zcsr_log_os_write(ZCSR_LOG_FD_STDERR, level, line, used);
    }
}

void zcsr_log_crash_ring_flush(void)
{
    uint32_t head;
    uint32_t count;
    uint32_t start;
    uint32_t index;
    bool wrote = false;

    if (!crash_load_bool(&g_crash_open) ||
        !crash_load_bool(&g_ring_enabled)) {
        return;
    }

    head = crash_load_u32(&g_head);
    count = head > ZCSR_LOG_CRASH_SLOTS ? ZCSR_LOG_CRASH_SLOTS : head;
    start = head - count;

    for (index = 0; index < count; ++index) {
        uint32_t ticket = start + index;
        crash_slot* slot = &g_ring[ticket % ZCSR_LOG_CRASH_SLOTS];
        char tag[ZCSR_LOG_TAG_MAX + 1];
        char message[ZCSR_CRASH_TEXT_MAX + 1];
        zcsr_log_level level;
        uint32_t v1;
        uint32_t v2;
        uint32_t stored_ticket;

        v1 = crash_load_u32(&slot->seq);
        if ((v1 & 1u) != 0u) {
            continue;
        }
        level = slot->level;
        stored_ticket = slot->ticket;
        memcpy(tag, slot->tag, sizeof(tag));
        tag[sizeof(tag) - 1] = '\0';
        memcpy(message, slot->message, sizeof(message));
        message[sizeof(message) - 1] = '\0';
        v2 = crash_load_u32(&slot->seq);
        if (v1 != v2 || stored_ticket != ticket) {
            continue;
        }
        crash_write_record(level, tag, message);
        wrote = true;
    }

    if (g_crash_file != ZCSR_LOG_OS_FILE_INVALID) {
        (void)zcsr_log_os_file_sync(g_crash_file);
    }
    (void)wrote;
}

bool zcsr_log_crash_file_open(const char* path)
{
    zcsr_log_os_file file;
    unsigned i;

    if (path == NULL || path[0] == '\0') {
        return false;
    }
    file = zcsr_log_os_file_open_append(path);
    if (file == ZCSR_LOG_OS_FILE_INVALID) {
        return false;
    }
    if (!ensure_crash_lock()) {
        zcsr_log_os_file_close(file);
        return false;
    }

    zcsr_log_mutex_lock(&g_crash_lock);
    if (g_crash_file != ZCSR_LOG_OS_FILE_INVALID) {
        zcsr_log_os_file_close(g_crash_file);
    }
    g_crash_file = file;
    crash_store_u32(&g_head, 0);
    for (i = 0; i < ZCSR_LOG_CRASH_SLOTS; ++i) {
        crash_store_u32(&g_ring[i].seq, 0);
        crash_unlock(&g_ring[i].busy);
    }
    crash_store_bool(&g_ring_enabled, true);
    crash_store_bool(&g_crash_open, true);
    zcsr_log_mutex_unlock(&g_crash_lock);
    return true;
}

void zcsr_log_crash_file_close(void)
{
    zcsr_log_os_file file;

    if (!ensure_crash_lock()) {
        return;
    }

    zcsr_log_mutex_lock(&g_crash_lock);
    crash_store_bool(&g_crash_open, false);
    file = g_crash_file;
    g_crash_file = ZCSR_LOG_OS_FILE_INVALID;
    zcsr_log_mutex_unlock(&g_crash_lock);

    if (file != ZCSR_LOG_OS_FILE_INVALID) {
        zcsr_log_os_file_close(file);
    }
}
