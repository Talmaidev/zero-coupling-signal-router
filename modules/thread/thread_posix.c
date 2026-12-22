/* POSIX leaves for zcsr/thread.h. The Win32 file owns the other branch.
 * zcsr/thread.h 的 POSIX 叶子。Win32 文件拥有另一分支。 */
#include "zcsr/platform_predicates.h"
#include "zcsr/thread.h"

#if ZCSR_PLATFORM_IS_POSIX

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <string.h>
#include <time.h>

_Static_assert(sizeof(pthread_mutex_t) <= sizeof(zcsr_mutex),
               "zcsr_mutex storage is too small for pthread_mutex_t");
_Static_assert(sizeof(pthread_cond_t) <= sizeof(zcsr_cond),
               "zcsr_cond storage is too small for pthread_cond_t");
_Static_assert(sizeof(pthread_t) <= sizeof(uintptr_t),
               "zcsr_thread storage cannot hold a pthread_t");

static void posix_self_store(uintptr_t* slot, pthread_t self)
{
    uintptr_t value = 0;
    memcpy(&value, &self, sizeof(self));
    __atomic_store_n(slot, value, __ATOMIC_RELEASE);
}

static uintptr_t posix_self_raw(const uintptr_t* slot)
{
    return __atomic_load_n(slot, __ATOMIC_ACQUIRE);
}

static pthread_t posix_self_load(const uintptr_t* slot)
{
    uintptr_t value = posix_self_raw(slot);
    pthread_t self;
    memcpy(&self, &value, sizeof(self));
    return self;
}

static void posix_self_clear(uintptr_t* slot)
{
    __atomic_store_n(slot, 0, __ATOMIC_RELEASE);
}

void zcsr_mutex_init(zcsr_mutex* mutex)
{
    pthread_mutex_init((pthread_mutex_t*)(void*)mutex->opaque, NULL);
}

void zcsr_mutex_destroy(zcsr_mutex* mutex)
{
    pthread_mutex_destroy((pthread_mutex_t*)(void*)mutex->opaque);
}

void zcsr_mutex_lock(zcsr_mutex* mutex)
{
    pthread_mutex_lock((pthread_mutex_t*)(void*)mutex->opaque);
}

void zcsr_mutex_unlock(zcsr_mutex* mutex)
{
    pthread_mutex_unlock((pthread_mutex_t*)(void*)mutex->opaque);
}

void zcsr_cond_init(zcsr_cond* cond)
{
    pthread_cond_init((pthread_cond_t*)(void*)cond->opaque, NULL);
}

void zcsr_cond_destroy(zcsr_cond* cond)
{
    pthread_cond_destroy((pthread_cond_t*)(void*)cond->opaque);
}

void zcsr_cond_wait(zcsr_cond* cond, zcsr_mutex* mutex)
{
    pthread_cond_wait((pthread_cond_t*)(void*)cond->opaque,
                      (pthread_mutex_t*)(void*)mutex->opaque);
}

bool zcsr_cond_timedwait(zcsr_cond* cond,
                         zcsr_mutex* mutex,
                         uint32_t timeout_ms)
{
    struct timespec deadline;
    int rc;

    if (timeout_ms == 0) {
        return false;
    }

    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += (time_t)(timeout_ms / 1000u);
    deadline.tv_nsec += (long)(timeout_ms % 1000u) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    rc = pthread_cond_timedwait((pthread_cond_t*)(void*)cond->opaque,
                                (pthread_mutex_t*)(void*)mutex->opaque,
                                &deadline);
    while (rc == EINTR) {
        /* A signal interrupted the wait before the absolute deadline. Re-enter
         * the same timed wait; pthread_cond_timedwait checks the deadline
         * against the current clock, so no timeout extension is introduced. */
        rc = pthread_cond_timedwait((pthread_cond_t*)(void*)cond->opaque,
                                    (pthread_mutex_t*)(void*)mutex->opaque,
                                    &deadline);
    }
    return rc == 0;
}

void zcsr_cond_signal(zcsr_cond* cond)
{
    pthread_cond_signal((pthread_cond_t*)(void*)cond->opaque);
}

void zcsr_cond_broadcast(zcsr_cond* cond)
{
    pthread_cond_broadcast((pthread_cond_t*)(void*)cond->opaque);
}

static void* posix_thread_trampoline(void* arg)
{
    zcsr_thread* thread = (zcsr_thread*)arg;
    zcsr_thread_fn fn = thread->fn;
    void* user = thread->arg;
    posix_self_store(&thread->opaque[2], pthread_self());
    fn(user);
    /* The worker may exit before the owner joins. Clear the recorded id here
     * so a recycled pthread_t cannot make zcsr_thread_is_current() report the
     * owner as the worker and turn join into a no-op. */
    posix_self_clear(&thread->opaque[2]);
    return NULL;
}

bool zcsr_thread_start(zcsr_thread* thread,
                       zcsr_thread_fn fn,
                       void* arg)
{
    pthread_t handle;

    if (thread == NULL || fn == NULL) {
        return false;
    }
    if (thread->opaque[0] != 0 || thread->opaque[1] != 0) {
        return false;
    }

    thread->fn = fn;
    thread->arg = arg;
    posix_self_clear(&thread->opaque[2]);
    thread->opaque[1] = 1;
    if (pthread_create(&handle, NULL, posix_thread_trampoline, thread) != 0) {
        thread->opaque[1] = 0;
        return false;
    }
    memcpy(thread->opaque, &handle, sizeof(handle));
    return true;
}

void zcsr_thread_join(zcsr_thread* thread)
{
    pthread_t handle;
    if (thread == NULL || thread->opaque[1] == 0) {
        return;
    }
    if (zcsr_thread_is_current(thread)) {
        return;
    }
    memcpy(&handle, thread->opaque, sizeof(handle));
    if (pthread_join(handle, NULL) != 0) {
        /* Do not discard a joinable handle on EDEADLK/ESRCH. The public API is
         * void, so this is not a reported join; the object stays started and
         * the caller may retry zcsr_thread_join(). */
        return;
    }
    thread->opaque[0] = 0;
    thread->opaque[1] = 0;
    posix_self_clear(&thread->opaque[2]);
    thread->fn = NULL;
    thread->arg = NULL;
}

bool zcsr_thread_is_current(const zcsr_thread* thread)
{
    if (thread == NULL || posix_self_raw(&thread->opaque[2]) == 0) {
        return false;
    }
    return pthread_equal(posix_self_load(&thread->opaque[2]),
                         pthread_self()) != 0;
}

/* The public object is zero-initializable. pthread_once_t is not: Darwin's
 * PTHREAD_ONCE_INIT carries a non-zero signature, so a zeroed pthread_once_t
 * is not a valid once control block. This POSIX implementation therefore owns
 * the state itself: 0 = uninitialized, 1 = running, 2 = complete. */
void zcsr_once(zcsr_once_state* once, void (*fn)(void))
{
    uintptr_t expected = 0;

    if (once == NULL || fn == NULL) {
        return;
    }
    if (__atomic_compare_exchange_n(&once->opaque[0], &expected, 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        fn();
        __atomic_store_n(&once->opaque[0], 2, __ATOMIC_RELEASE);
        return;
    }
    while (__atomic_load_n(&once->opaque[0], __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
}

void zcsr_thread_sleep_ms(uint32_t ms)
{
    struct timespec ts;
    struct timespec remaining;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&ts, &remaining) == -1 && errno == EINTR) {
        ts = remaining;
    }
}

#else /* non-POSIX */

typedef int zcsr_thread_posix_unused_tu_;

#endif /* ZCSR_PLATFORM_IS_POSIX */
