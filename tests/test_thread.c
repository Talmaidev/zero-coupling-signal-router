#include "zcsr/thread.h"

#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

static zcsr_mutex g_mutex;
static zcsr_cond g_cond;
static zcsr_thread g_thread;
static int g_ready;
static atomic_int g_worker_count;
static atomic_bool g_worker_saw_self;
static atomic_bool g_self_join_returned;

static void worker(void* arg)
{
    zcsr_thread* self = (zcsr_thread*)arg;
    atomic_store(&g_worker_saw_self, zcsr_thread_is_current(self));

    zcsr_mutex_lock(&g_mutex);
    g_ready = 1;
    zcsr_cond_signal(&g_cond);
    zcsr_mutex_unlock(&g_mutex);

    atomic_fetch_add(&g_worker_count, 1);
}

static void self_join_worker(void* arg)
{
    zcsr_thread* self = (zcsr_thread*)arg;
    zcsr_thread_join(self);
    atomic_store(&g_self_join_returned, true);
}

static atomic_int g_once_count;
static zcsr_once_state g_once;
static zcsr_once_state g_once_mt;

static void once_fn(void)
{
    atomic_fetch_add(&g_once_count, 1);
}

static void once_worker(void* arg)
{
    (void)arg;
    zcsr_once(&g_once_mt, once_fn);
}

int main(void)
{
    zcsr_thread self_thread = {0};
    zcsr_thread once_threads[4] = {0};

    assert(!zcsr_thread_start(NULL, worker, NULL));
    assert(!zcsr_thread_start(&g_thread, NULL, NULL));
    assert(!zcsr_thread_is_current(NULL));
    zcsr_thread_join(NULL);
    zcsr_once(NULL, once_fn);
    zcsr_once(&g_once, NULL);

    zcsr_mutex_init(&g_mutex);
    zcsr_cond_init(&g_cond);

    assert(zcsr_thread_start(&g_thread, worker, &g_thread));
    assert(!zcsr_thread_start(&g_thread, worker, &g_thread));
    assert(!zcsr_thread_is_current(&g_thread));

    zcsr_mutex_lock(&g_mutex);
    while (!g_ready) {
        zcsr_cond_wait(&g_cond, &g_mutex);
    }
    zcsr_mutex_unlock(&g_mutex);

    zcsr_thread_join(&g_thread);
    assert(atomic_load(&g_worker_count) == 1);
    assert(atomic_load(&g_worker_saw_self));

    zcsr_mutex_lock(&g_mutex);
    assert(!zcsr_cond_timedwait(&g_cond, &g_mutex, 0));
    assert(!zcsr_cond_timedwait(&g_cond, &g_mutex, 20));
    zcsr_mutex_unlock(&g_mutex);

    assert(zcsr_thread_start(&g_thread, worker, &g_thread));
    zcsr_thread_join(&g_thread);

    assert(zcsr_thread_start(&self_thread, self_join_worker, &self_thread));
    zcsr_thread_join(&self_thread);
    assert(atomic_load(&g_self_join_returned));

    for (int i = 0; i < 4; i++) {
        assert(zcsr_thread_start(&once_threads[i], once_worker, NULL));
    }
    for (int i = 0; i < 4; i++) {
        zcsr_thread_join(&once_threads[i]);
    }
    assert(atomic_load(&g_once_count) == 1);

    zcsr_once(&g_once, once_fn);
    zcsr_once(&g_once, once_fn);
    assert(atomic_load(&g_once_count) == 2);

    zcsr_thread_sleep_ms(0);
    zcsr_thread_sleep_ms(1);

    zcsr_cond_destroy(&g_cond);
    zcsr_mutex_destroy(&g_mutex);
    return 0;
}
