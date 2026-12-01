#include "log_capture.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <threads.h>
typedef int (*log_test_thread_fn)(void*);

typedef struct {
    thrd_t handle;
    log_test_thread_fn fn;
    void* arg;
} log_test_thread_impl;

static int log_test_thread_trampoline(void* p)
{
    log_test_thread_impl* t = (log_test_thread_impl*)p;
    return t->fn(t->arg);
}

static ZCSR_TEST_UNUSED bool log_test_thread_create(log_test_thread_impl* t,
                                   log_test_thread_fn fn,
                                   void* arg)
{
    t->fn = fn;
    t->arg = arg;
    return thrd_create(&t->handle, log_test_thread_trampoline, t) ==
           thrd_success;
}

static ZCSR_TEST_UNUSED bool log_test_thread_join(log_test_thread_impl* t)
{
    return thrd_join(t->handle, NULL) == thrd_success;
}

static ZCSR_TEST_UNUSED void log_test_thread_yield(void)
{
    thrd_yield();
}

#define LOG_TEST_THREAD log_test_thread_impl
#else
#include <pthread.h>
#include <sched.h>

typedef int (*log_test_thread_fn)(void*);

typedef struct {
    pthread_t handle;
    log_test_thread_fn fn;
    void* arg;
} log_test_thread_impl;

static void* log_test_thread_trampoline(void* p)
{
    log_test_thread_impl* t = (log_test_thread_impl*)p;
    (void)t->fn(t->arg);
    return NULL;
}

static ZCSR_TEST_UNUSED bool log_test_thread_create(log_test_thread_impl* t,
                                   log_test_thread_fn fn,
                                   void* arg)
{
    t->fn = fn;
    t->arg = arg;
    return pthread_create(&t->handle, NULL, log_test_thread_trampoline, t) == 0;
}

static ZCSR_TEST_UNUSED bool log_test_thread_join(log_test_thread_impl* t)
{
    return pthread_join(t->handle, NULL) == 0;
}

static ZCSR_TEST_UNUSED void log_test_thread_yield(void)
{
    sched_yield();
}

#define LOG_TEST_THREAD log_test_thread_impl
#endif

#if ZCSR_EXPECT_LOG_MODE < 2

int main(void)
{
    puts("log_async: skipped (tier 0/1 has no worker)");
    return 0;
}

#else

#include <threads.h>

#define THREADS 8
#define PER_THREAD 5000
#define TOTAL (THREADS * PER_THREAD)

#define SHUTDOWN_THREADS 4
#define SHUTDOWN_PER_THREAD 2000

typedef struct {
    int last[THREADS];
    int errors;
    int count;
} order_state;

typedef struct {
    int  id;
    char tag[8];
    int  accepted;
} worker_arg;

static void order_reset(order_state* state)
{
    int i;
    memset(state, 0, sizeof(*state));
    for (i = 0; i < THREADS; ++i) {
        state->last[i] = -1;
    }
}

static void order_write(void* user, const zcsr_log_record* record)
{
    order_state* state = (order_state*)user;
    int id = -1;
    int seq = -1;

    if (record->tag != NULL) {
        (void)sscanf(record->tag, "t%d", &id);
    }
    if (record->message != NULL) {
        (void)sscanf(record->message, "%d", &seq);
    }
    if (id < 0 || id >= THREADS || seq < 0) {
        ++state->errors;
        return;
    }
    if (seq <= state->last[id]) {
        ++state->errors;
    }
    state->last[id] = seq;
    ++state->count;
}

static int worker_main(void* arg)
{
    worker_arg* worker = (worker_arg*)arg;
    int i;

    for (i = 0; i < PER_THREAD; ++i) {
        zcsr_log_status status = zcsr_log_write(
            ZCSR_LOG_LEVEL_INFO, worker->tag, "%d", i);
        if (status == ZCSR_LOG_STATUS_ACCEPTED) {
            ++worker->accepted;
        }
    }
    return 0;
}

static int reentrant_writes;

static void reentrant_write(void* user, const zcsr_log_record* record)
{
    (void)user;
    (void)record;
    ++reentrant_writes;
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_WARN, "nested",
                          "nested from sink") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(0); /* must return immediately on the worker thread */
}

static int shutdown_calls;

static void shutdown_write(void* user, const zcsr_log_record* record)
{
    (void)user;
    (void)record;
    ++shutdown_calls;
}

static int shutdown_worker_main(void* arg)
{
    worker_arg* worker = (worker_arg*)arg;
    int i;

    for (i = 0; i < SHUTDOWN_PER_THREAD; ++i) {
        zcsr_log_status status = zcsr_log_write(
            ZCSR_LOG_LEVEL_INFO, worker->tag, "%d", i);
        if (status == ZCSR_LOG_STATUS_ACCEPTED) {
            ++worker->accepted;
        }
    }
    return 0;
}

int main(void)
{
    zcsr_log_config config;
    zcsr_log_sink order_sink;
    zcsr_log_sink reentrant_sink;
    order_state order;
    worker_arg args[THREADS];
    LOG_TEST_THREAD threads[THREADS];
    int accepted_total = 0;
    int i;

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.queue_capacity = 64; /* deliberately small: exercise the drop path */
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    order_reset(&order);
    zcsr_log_sink_init(&order_sink, "order", order_write, NULL, &order);
    assert(zcsr_log_sink_add(&order_sink));

    for (i = 0; i < THREADS; ++i) {
        args[i].id = i;
        args[i].accepted = 0;
        (void)snprintf(args[i].tag, sizeof(args[i].tag), "t%d", i);
        assert(log_test_thread_create(&threads[i], worker_main, &args[i]));
    }
    for (i = 0; i < THREADS; ++i) {
        assert(log_test_thread_join(&threads[i]));
        accepted_total += args[i].accepted;
    }

    zcsr_log_flush(10000);

    assert(order.errors == 0);
    assert(order.count == (int)zcsr_log_written());
    assert(zcsr_log_written() == (uint64_t)accepted_total);
    assert(zcsr_log_written() + zcsr_log_dropped() == (uint64_t)TOTAL);
    assert(zcsr_log_dropped() > 0);
    printf("log_async: accepted=%d written=%llu dropped=%llu\n",
           accepted_total,
           (unsigned long long)zcsr_log_written(),
           (unsigned long long)zcsr_log_dropped());

    zcsr_log_sink_init(&reentrant_sink, "reentrant", reentrant_write,
                       NULL, NULL);
    assert(zcsr_log_sink_add(&reentrant_sink));
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "outer", "outer") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);
    assert(reentrant_writes == 1);
    assert(zcsr_log_sink_remove("reentrant"));

    zcsr_log_shutdown();

    /* Shutdown may race live producers.  Every record that reported ACCEPTED
     * must reach a sink; records that lose the stop race must report DISABLED.
     * This is the contract that keeps a shutdown from silently losing an
     * accepted record. */
    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.queue_capacity = 1024;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    {
        zcsr_log_sink shutdown_sink;
        worker_arg shut_args[SHUTDOWN_THREADS];
        LOG_TEST_THREAD shut_threads[SHUTDOWN_THREADS];
        int shut_accepted = 0;
        int j;

        shutdown_calls = 0;
        zcsr_log_sink_init(&shutdown_sink, "shutdown", shutdown_write, NULL,
                           NULL);
        assert(zcsr_log_sink_add(&shutdown_sink));

        for (j = 0; j < SHUTDOWN_THREADS; ++j) {
            shut_args[j].id = j;
            shut_args[j].accepted = 0;
            (void)snprintf(shut_args[j].tag, sizeof(shut_args[j].tag),
                           "s%d", j);
            assert(log_test_thread_create(&shut_threads[j],
                                          shutdown_worker_main,
                                          &shut_args[j]));
        }

        for (j = 0; j < 200; ++j) {
            log_test_thread_yield();
        }
        zcsr_log_shutdown();

        for (j = 0; j < SHUTDOWN_THREADS; ++j) {
            assert(log_test_thread_join(&shut_threads[j]));
            shut_accepted += shut_args[j].accepted;
        }

        printf("log_async: shutdown accepted=%d written=%llu dropped=%llu "
               "sink=%d\n",
               shut_accepted,
               (unsigned long long)zcsr_log_written(),
               (unsigned long long)zcsr_log_dropped(), shutdown_calls);
        assert(zcsr_log_written() + zcsr_log_dropped() ==
               (uint64_t)shut_accepted);
        assert(shutdown_calls == (int)zcsr_log_written());
    }

    puts("log_async: worker/drop/order/reentrancy/shutdown contract ok");
    return 0;
}

#endif
