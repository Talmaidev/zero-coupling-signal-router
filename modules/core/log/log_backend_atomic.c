#include "log_internal.h"

#include <stdatomic.h>
#include <string.h>

typedef struct {
    _Atomic uint32_t seq;
    zcsr_log_level   level;
    char             tag[ZCSR_LOG_TAG_MAX + 1];
    char             message[ZCSR_LOG_MESSAGE_MAX + 1];
    uint64_t         timestamp_ns;
    uint64_t         thread_id;
} log_slot;

static zcsr_log_once_state   g_primitives_once;
static zcsr_log_mutex  g_lock;
static zcsr_log_cond   g_not_empty;
static zcsr_log_cond   g_not_full;
static zcsr_log_cond   g_drained;
static bool            g_primitives_ready;

static log_slot        g_slots[ZCSR_LOG_QUEUE_MAX];
static uint32_t        g_capacity;
static uint32_t        g_mask;
static _Atomic uint32_t g_enqueue_pos;
static _Atomic uint32_t g_dequeue_pos;
static _Atomic uint32_t g_pending;
static _Atomic uint32_t g_producers;
static _Atomic bool     g_stop;
static zcsr_log_overflow g_overflow;

static zcsr_log_thread g_worker;
static _Atomic bool    g_worker_started;

static _Atomic uint64_t g_written;
static _Atomic uint64_t g_dropped;

static void primitives_init(void)
{
    zcsr_log_mutex_init(&g_lock);
    zcsr_log_cond_init(&g_not_empty);
    zcsr_log_cond_init(&g_not_full);
    zcsr_log_cond_init(&g_drained);
}

static uint32_t resolve_capacity(uint32_t requested)
{
    uint32_t capacity = requested;

    if (capacity == 0) {
        capacity = ZCSR_LOG_QUEUE_DEFAULT;
    }
    if (capacity < 4) {
        capacity = 4;
    }
    if (capacity > ZCSR_LOG_QUEUE_MAX) {
        capacity = ZCSR_LOG_QUEUE_MAX;
    }
    while ((capacity & (capacity - 1u)) != 0u) {
        ++capacity;
    }
    return capacity;
}

static void copy_entry(log_slot* entry, const zcsr_log_record* record)
{
    size_t tag_len;
    size_t message_len;

    entry->level = record->level;
    entry->timestamp_ns = record->timestamp_ns;
    entry->thread_id = record->thread_id;

    tag_len = record->tag != NULL ? strlen(record->tag) : 0;
    if (tag_len > ZCSR_LOG_TAG_MAX) {
        tag_len = ZCSR_LOG_TAG_MAX;
    }
    if (tag_len > 0) {
        memcpy(entry->tag, record->tag, tag_len);
    }
    entry->tag[tag_len] = '\0';

    message_len = record->message != NULL ? strlen(record->message) : 0;
    if (message_len > ZCSR_LOG_MESSAGE_MAX) {
        message_len = ZCSR_LOG_MESSAGE_MAX;
    }
    if (message_len > 0) {
        memcpy(entry->message, record->message, message_len);
    }
    entry->message[message_len] = '\0';
}

/* Bounded MPMC ring (Vyukov): one consumer, many producers.  The per-slot
 * sequence number is the publication point; the producer never advances the
 * enqueue cursor when the ring is full, so a failed push is a clean drop. */
static bool queue_push(const zcsr_log_record* record)
{
    uint32_t pos = atomic_load_explicit(&g_enqueue_pos, memory_order_relaxed);

    for (;;) {
        log_slot* slot = &g_slots[pos & g_mask];
        uint32_t seq = atomic_load_explicit(&slot->seq, memory_order_acquire);
        int32_t dif = (int32_t)seq - (int32_t)pos;

        if (dif == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &g_enqueue_pos, &pos, pos + 1u,
                    memory_order_relaxed, memory_order_relaxed)) {
                copy_entry(slot, record);
                atomic_store_explicit(&slot->seq, pos + 1u,
                                      memory_order_release);
                return true;
            }
        } else if (dif < 0) {
            return false;
        } else {
            pos = atomic_load_explicit(&g_enqueue_pos, memory_order_relaxed);
        }
    }
}

static bool queue_pop(log_slot* out)
{
    uint32_t pos = atomic_load_explicit(&g_dequeue_pos, memory_order_relaxed);

    for (;;) {
        log_slot* slot = &g_slots[pos & g_mask];
        uint32_t seq = atomic_load_explicit(&slot->seq, memory_order_acquire);
        int32_t dif = (int32_t)seq - (int32_t)(pos + 1u);

        if (dif == 0) {
            if (atomic_compare_exchange_weak_explicit(
                    &g_dequeue_pos, &pos, pos + 1u,
                    memory_order_relaxed, memory_order_relaxed)) {
                out->level = slot->level;
                out->timestamp_ns = slot->timestamp_ns;
                out->thread_id = slot->thread_id;
                memcpy(out->tag, slot->tag, sizeof(out->tag));
                memcpy(out->message, slot->message, sizeof(out->message));
                atomic_store_explicit(&slot->seq, pos + g_capacity,
                                      memory_order_release);
                return true;
            }
        } else if (dif < 0) {
            return false;
        } else {
            pos = atomic_load_explicit(&g_dequeue_pos, memory_order_relaxed);
        }
    }
}

static void worker_main(void* arg)
{
    (void)arg;

    for (;;) {
        log_slot entry;
        zcsr_log_record record;
        uint32_t old_pending;
        bool stop;

        zcsr_log_mutex_lock(&g_lock);
        while (atomic_load_explicit(&g_pending, memory_order_acquire) == 0 &&
               (!atomic_load_explicit(&g_stop, memory_order_acquire) ||
                atomic_load_explicit(&g_producers, memory_order_acquire) != 0)) {
            zcsr_log_cond_wait(&g_not_empty, &g_lock);
        }
        stop = atomic_load_explicit(&g_stop, memory_order_acquire);
        if (stop &&
            atomic_load_explicit(&g_pending, memory_order_acquire) == 0 &&
            atomic_load_explicit(&g_producers, memory_order_acquire) == 0) {
            zcsr_log_mutex_unlock(&g_lock);
            break;
        }
        zcsr_log_mutex_unlock(&g_lock);

        if (!queue_pop(&entry)) {
            continue;
        }

        memset(&record, 0, sizeof(record));
        record.struct_size = (uint32_t)sizeof(record);
        record.level = entry.level;
        record.tag = entry.tag;
        record.message = entry.message;
        record.timestamp_ns = entry.timestamp_ns;
        record.thread_id = entry.thread_id;

        zcsr_log_sink_dispatch(&record);
        atomic_fetch_add_explicit(&g_written, 1u, memory_order_relaxed);

        old_pending = atomic_fetch_sub_explicit(&g_pending, 1u,
                                                memory_order_acq_rel);
        if (old_pending == 1u) {
            zcsr_log_mutex_lock(&g_lock);
            zcsr_log_cond_broadcast(&g_drained);
            zcsr_log_mutex_unlock(&g_lock);
        }
        if (old_pending >= g_capacity) {
            zcsr_log_mutex_lock(&g_lock);
            zcsr_log_cond_signal(&g_not_full);
            zcsr_log_mutex_unlock(&g_lock);
        }
    }
}

bool zcsr_log_backend_start(const zcsr_log_config* config)
{
    unsigned i;

    if (config == NULL) {
        return false;
    }

    if (!g_primitives_ready) {
        zcsr_log_once(&g_primitives_once, primitives_init);
        g_primitives_ready = true;
    }

    g_capacity = resolve_capacity(config->queue_capacity);
    g_mask = g_capacity - 1u;
    g_overflow = config->overflow;
    atomic_store_explicit(&g_enqueue_pos, 0, memory_order_relaxed);
    atomic_store_explicit(&g_dequeue_pos, 0, memory_order_relaxed);
    atomic_store_explicit(&g_pending, 0, memory_order_relaxed);
    atomic_store_explicit(&g_producers, 0, memory_order_relaxed);
    atomic_store_explicit(&g_stop, false, memory_order_relaxed);
    atomic_store_explicit(&g_written, 0, memory_order_relaxed);
    atomic_store_explicit(&g_dropped, 0, memory_order_relaxed);

    for (i = 0; i < ZCSR_LOG_QUEUE_MAX; ++i) {
        atomic_store_explicit(&g_slots[i].seq, i, memory_order_relaxed);
    }

    atomic_store_explicit(&g_worker_started, true, memory_order_release);
    if (!zcsr_log_thread_start(&g_worker, worker_main, NULL)) {
        atomic_store_explicit(&g_worker_started, false, memory_order_release);
        return false;
    }
    return true;
}

void zcsr_log_backend_stop(void)
{
    if (!atomic_load_explicit(&g_worker_started, memory_order_acquire)) {
        return;
    }

    atomic_store_explicit(&g_stop, true, memory_order_release);
    zcsr_log_mutex_lock(&g_lock);
    zcsr_log_cond_broadcast(&g_not_empty);
    zcsr_log_cond_broadcast(&g_not_full);
    zcsr_log_mutex_unlock(&g_lock);

    if (!zcsr_log_thread_is_current(&g_worker)) {
        zcsr_log_thread_join(&g_worker);
        atomic_store_explicit(&g_worker_started, false, memory_order_release);
    }
}

static zcsr_log_status write_one(const zcsr_log_record* record)
{
    uint32_t old_pending;

    for (;;) {
        if (atomic_load_explicit(&g_stop, memory_order_acquire)) {
            return ZCSR_LOG_STATUS_DISABLED;
        }
        if (g_overflow == ZCSR_LOG_OVERFLOW_BLOCK) {
            zcsr_log_mutex_lock(&g_lock);
            while (atomic_load_explicit(&g_pending, memory_order_acquire) >=
                       g_capacity &&
                   !atomic_load_explicit(&g_stop, memory_order_acquire)) {
                zcsr_log_cond_wait(&g_not_full, &g_lock);
            }
            if (atomic_load_explicit(&g_stop, memory_order_acquire)) {
                zcsr_log_mutex_unlock(&g_lock);
                return ZCSR_LOG_STATUS_DISABLED;
            }
            zcsr_log_mutex_unlock(&g_lock);
        }

        /* Reserve a pending slot before publication.  The worker may pop the
         * slot as soon as queue_push stores its sequence, so incrementing
         * after publication would let flush() observe zero while a record is
         * already visible to the consumer. */
        old_pending = atomic_fetch_add_explicit(&g_pending, 1u,
                                                memory_order_acq_rel);
        if (old_pending == 0u) {
            zcsr_log_mutex_lock(&g_lock);
            zcsr_log_cond_signal(&g_not_empty);
            zcsr_log_mutex_unlock(&g_lock);
        }

        if (queue_push(record)) {
            return ZCSR_LOG_STATUS_ACCEPTED;
        }

        old_pending = atomic_fetch_sub_explicit(&g_pending, 1u,
                                                memory_order_acq_rel);
        if (old_pending == 1u) {
            zcsr_log_mutex_lock(&g_lock);
            zcsr_log_cond_broadcast(&g_drained);
            zcsr_log_mutex_unlock(&g_lock);
        }
        if (g_overflow != ZCSR_LOG_OVERFLOW_BLOCK) {
            atomic_fetch_add_explicit(&g_dropped, 1u, memory_order_relaxed);
            return ZCSR_LOG_STATUS_DROPPED;
        }
        /* Blocking mode: the ring was full between the pending check and the
         * push.  Wait for the worker to free a slot, then retry. */
    }
}

zcsr_log_status zcsr_log_backend_write(const zcsr_log_record* record)
{
    zcsr_log_status status;
    uint32_t old_producers;

    if (record == NULL) {
        return ZCSR_LOG_STATUS_INVALID;
    }

    /* A producer that passes the stop check is allowed to finish.  shutdown
     * waits for g_producers to reach zero before joining the worker, so an
     * accepted record cannot be published after the consumer has exited. */
    atomic_fetch_add_explicit(&g_producers, 1u, memory_order_acq_rel);
    if (!atomic_load_explicit(&g_worker_started, memory_order_acquire) ||
        atomic_load_explicit(&g_stop, memory_order_acquire)) {
        atomic_fetch_sub_explicit(&g_producers, 1u, memory_order_acq_rel);
        return ZCSR_LOG_STATUS_DISABLED;
    }

    status = write_one(record);
    old_producers = atomic_fetch_sub_explicit(&g_producers, 1u,
                                              memory_order_acq_rel);
    if (old_producers == 1u) {
        zcsr_log_mutex_lock(&g_lock);
        zcsr_log_cond_broadcast(&g_drained);
        zcsr_log_cond_broadcast(&g_not_empty);
        zcsr_log_mutex_unlock(&g_lock);
    }
    return status;
}

void zcsr_log_backend_flush(uint32_t timeout_ms)
{
    uint64_t deadline;
    bool timed_out = false;

    if (atomic_load_explicit(&g_worker_started, memory_order_acquire)) {
        if (timeout_ms == 0) {
            timed_out = atomic_load_explicit(&g_pending,
                                             memory_order_acquire) != 0;
        } else {
            deadline = zcsr_log_os_now_ns() +
                       (uint64_t)timeout_ms * 1000000ULL;
            zcsr_log_mutex_lock(&g_lock);
            while (atomic_load_explicit(&g_pending, memory_order_acquire) > 0) {
                uint64_t now = zcsr_log_os_now_ns();
                uint32_t remaining;
                if (now >= deadline) {
                    timed_out = true;
                    break;
                }
                remaining = (uint32_t)((deadline - now + 999999ULL) /
                                       1000000ULL);
                if (!zcsr_log_cond_timedwait(&g_drained, &g_lock,
                                             remaining)) {
                    timed_out = true;
                    break;
                }
            }
            zcsr_log_mutex_unlock(&g_lock);
        }
    }
    (void)timed_out;
    zcsr_log_sink_flush_all();
}

bool zcsr_log_backend_is_worker_thread(void)
{
    return atomic_load_explicit(&g_worker_started, memory_order_acquire) &&
           zcsr_log_thread_is_current(&g_worker);
}

uint64_t zcsr_log_backend_dropped(void)
{
    return atomic_load_explicit(&g_dropped, memory_order_relaxed);
}

uint64_t zcsr_log_backend_written(void)
{
    return atomic_load_explicit(&g_written, memory_order_relaxed);
}
