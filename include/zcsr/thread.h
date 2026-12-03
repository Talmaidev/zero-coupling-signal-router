#ifndef ZCSR_THREAD_H
#define ZCSR_THREAD_H

#include <stdbool.h>
#include <stdint.h>

/* Thread and synchronization primitives shared by engine modules.
 *
 * The implementation is platform-owned (Win32 or POSIX); callers do not
 * include OS headers. Storage is inline so a thread object can live inside
 * another struct without a heap allocation, matching the engine's zero-heap
 * hot-path contract.
 *
 * Zero-initialize the whole object before first use. A started thread object
 * must stay alive until the owning thread's zcsr_thread_join() returns; start
 * rejects a second launch until the first one is joined. Joining from the
 * worker itself is a no-op, not a completed join.
 *
 * zcsr_once: for a given state every caller must pass the same function. The
 * first caller wins; later calls (including calls with a different function)
 * do not run. Recursive use of the same state from inside its own callback is
 * not supported and will deadlock. */

typedef void (*zcsr_thread_fn)(void* arg);

typedef struct zcsr_mutex { uintptr_t opaque[8]; } zcsr_mutex;
typedef struct zcsr_cond  { uintptr_t opaque[8]; } zcsr_cond;
typedef struct zcsr_once_state { uintptr_t opaque[2]; } zcsr_once_state;
typedef struct zcsr_thread {
    uintptr_t opaque[3];
    zcsr_thread_fn fn;
    void* arg;
} zcsr_thread;

void zcsr_mutex_init(zcsr_mutex* mutex);
void zcsr_mutex_destroy(zcsr_mutex* mutex);
void zcsr_mutex_lock(zcsr_mutex* mutex);
void zcsr_mutex_unlock(zcsr_mutex* mutex);

void zcsr_cond_init(zcsr_cond* cond);
void zcsr_cond_destroy(zcsr_cond* cond);
void zcsr_cond_wait(zcsr_cond* cond, zcsr_mutex* mutex);
/* Returns true when signalled, false on timeout or timeout_ms == 0. */
bool zcsr_cond_timedwait(zcsr_cond* cond,
                         zcsr_mutex* mutex,
                         uint32_t timeout_ms);
void zcsr_cond_signal(zcsr_cond* cond);
void zcsr_cond_broadcast(zcsr_cond* cond);

bool zcsr_thread_start(zcsr_thread* thread,
                       zcsr_thread_fn fn,
                       void* arg);
void zcsr_thread_join(zcsr_thread* thread);
bool zcsr_thread_is_current(const zcsr_thread* thread);
void zcsr_thread_sleep_ms(uint32_t ms);

void zcsr_once(zcsr_once_state* once, void (*fn)(void));

#endif /* ZCSR_THREAD_H */
