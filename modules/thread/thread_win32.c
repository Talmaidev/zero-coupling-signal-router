/* Win32 leaves for zcsr/thread.h. The POSIX file owns the other branch.
 * zcsr/thread.h 的 Win32 叶子。POSIX 文件拥有另一分支。 */
#include "zcsr/platform_predicates.h"
#include "zcsr/thread.h"

#if ZCSR_PLATFORM_IS_WINDOWS

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>

_Static_assert(sizeof(SRWLOCK) <= sizeof(zcsr_mutex),
               "zcsr_mutex storage is too small for SRWLOCK");
_Static_assert(sizeof(CONDITION_VARIABLE) <= sizeof(zcsr_cond),
               "zcsr_cond storage is too small for CONDITION_VARIABLE");
_Static_assert(sizeof(INIT_ONCE) <= sizeof(zcsr_once_state),
               "zcsr_once_state storage is too small for INIT_ONCE");
_Static_assert(sizeof(HANDLE) <= sizeof(uintptr_t),
               "zcsr_thread storage cannot hold a HANDLE");
_Static_assert(sizeof(DWORD) <= sizeof(uintptr_t),
               "zcsr_thread storage cannot hold a thread id");

static void win_thread_id_store(uintptr_t* slot, uintptr_t value)
{
    InterlockedExchangePointer((void* volatile*)(void*)slot, (void*)value);
}

static uintptr_t win_thread_id_load(const uintptr_t* slot)
{
    return (uintptr_t)InterlockedCompareExchangePointer(
        (void* volatile*)(void*)slot, NULL, NULL);
}

static void win_thread_id_clear(uintptr_t* slot)
{
    win_thread_id_store(slot, 0);
}

void zcsr_mutex_init(zcsr_mutex* mutex)
{
    InitializeSRWLock((SRWLOCK*)(void*)mutex->opaque);
}

void zcsr_mutex_destroy(zcsr_mutex* mutex)
{
    (void)mutex; /* SRW locks have no destroy step. */
}

void zcsr_mutex_lock(zcsr_mutex* mutex)
{
    AcquireSRWLockExclusive((SRWLOCK*)(void*)mutex->opaque);
}

void zcsr_mutex_unlock(zcsr_mutex* mutex)
{
    ReleaseSRWLockExclusive((SRWLOCK*)(void*)mutex->opaque);
}

void zcsr_cond_init(zcsr_cond* cond)
{
    InitializeConditionVariable((CONDITION_VARIABLE*)(void*)cond->opaque);
}

void zcsr_cond_destroy(zcsr_cond* cond)
{
    (void)cond; /* CONDITION_VARIABLE has no destroy step. */
}

void zcsr_cond_wait(zcsr_cond* cond, zcsr_mutex* mutex)
{
    SleepConditionVariableSRW((CONDITION_VARIABLE*)(void*)cond->opaque,
                              (SRWLOCK*)(void*)mutex->opaque,
                              INFINITE, 0);
}

bool zcsr_cond_timedwait(zcsr_cond* cond,
                         zcsr_mutex* mutex,
                         uint32_t timeout_ms)
{
    return SleepConditionVariableSRW((CONDITION_VARIABLE*)(void*)cond->opaque,
                                     (SRWLOCK*)(void*)mutex->opaque,
                                     (DWORD)timeout_ms, 0) != 0;
}

void zcsr_cond_signal(zcsr_cond* cond)
{
    WakeConditionVariable((CONDITION_VARIABLE*)(void*)cond->opaque);
}

void zcsr_cond_broadcast(zcsr_cond* cond)
{
    WakeAllConditionVariable((CONDITION_VARIABLE*)(void*)cond->opaque);
}

static DWORD WINAPI win_thread_trampoline(LPVOID arg)
{
    zcsr_thread* thread = (zcsr_thread*)arg;
    zcsr_thread_fn fn = thread->fn;
    void* user = thread->arg;
    win_thread_id_store(&thread->opaque[2],
                        (uintptr_t)GetCurrentThreadId());
    fn(user);
    /* Clear the worker id before the thread exits; otherwise a recycled
     * thread id can make join see the owner as the worker and skip the wait. */
    win_thread_id_clear(&thread->opaque[2]);
    return 0;
}

bool zcsr_thread_start(zcsr_thread* thread,
                       zcsr_thread_fn fn,
                       void* arg)
{
    HANDLE handle;
    DWORD id = 0;

    if (thread == NULL || fn == NULL) {
        return false;
    }
    if (thread->opaque[0] != 0 || thread->opaque[1] != 0) {
        return false;
    }

    thread->fn = fn;
    thread->arg = arg;
    win_thread_id_clear(&thread->opaque[2]);
    thread->opaque[1] = 1;
    handle = CreateThread(NULL, 0, win_thread_trampoline, thread, 0, &id);
    if (handle == NULL) {
        thread->opaque[1] = 0;
        return false;
    }
    thread->opaque[0] = (uintptr_t)handle;
    return true;
}

void zcsr_thread_join(zcsr_thread* thread)
{
    HANDLE handle;
    if (thread == NULL) {
        return;
    }
    if (zcsr_thread_is_current(thread)) {
        return;
    }
    handle = (HANDLE)thread->opaque[0];
    if (handle != NULL) {
        if (WaitForSingleObject(handle, INFINITE) != WAIT_OBJECT_0) {
            /* Leave the handle and state in place; a failed wait is not a
             * completed join and must not be reported as one. */
            return;
        }
        if (!CloseHandle(handle)) {
            return;
        }
        thread->opaque[0] = 0;
        thread->opaque[1] = 0;
        win_thread_id_clear(&thread->opaque[2]);
        thread->fn = NULL;
        thread->arg = NULL;
    }
}

bool zcsr_thread_is_current(const zcsr_thread* thread)
{
    uintptr_t id;
    if (thread == NULL) {
        return false;
    }
    id = win_thread_id_load(&thread->opaque[2]);
    return id != 0 && (DWORD)id == GetCurrentThreadId();
}

static BOOL CALLBACK win_once_callback(PINIT_ONCE once, PVOID parameter,
                                       PVOID* context)
{
    void (*fn)(void) = (void (*)(void))parameter;
    (void)once;
    (void)context;
    fn();
    return TRUE;
}

void zcsr_once(zcsr_once_state* once, void (*fn)(void))
{
    if (once == NULL || fn == NULL) {
        return;
    }
    InitOnceExecuteOnce((INIT_ONCE*)(void*)once->opaque,
                        win_once_callback, (PVOID)fn, NULL);
}

void zcsr_thread_sleep_ms(uint32_t ms)
{
    Sleep((DWORD)ms);
}

#else /* non-Windows */

typedef int zcsr_thread_win32_unused_tu_;

#endif /* ZCSR_PLATFORM_IS_WINDOWS */
