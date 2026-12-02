#include "zcsr/platform_predicates.h"
/* audio_win32.c — Win32 audio leaf: thread/sync primitives + PlaySound backend.
 *
 * Compiles only on Windows. The portable queue/WAV/command logic lives in
 * audio.c; this TU is the only one in the audio module that sees <windows.h>
 * and <mmsystem.h>. */
#if ZCSR_PLATFORM_IS_WINDOWS

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include "audio_internal.h"

_Static_assert(sizeof(HANDLE) <= sizeof(uintptr_t),
               "audio thread slot cannot hold a HANDLE");
_Static_assert(sizeof(CRITICAL_SECTION) <= sizeof(((zcsr_audio*)0)->mutex),
               "audio mutex slot is too small for CRITICAL_SECTION");
_Static_assert(sizeof(CONDITION_VARIABLE) <= sizeof(((zcsr_audio*)0)->cond),
               "audio cond slot is too small for CONDITION_VARIABLE");

static CRITICAL_SECTION* audio_cs(zcsr_audio* a) {
    return (CRITICAL_SECTION*)(void*)a->mutex;
}

static CONDITION_VARIABLE* audio_cv(zcsr_audio* a) {
    return (CONDITION_VARIABLE*)(void*)a->cond;
}

static DWORD WINAPI zcsr_audio_win32_trampoline(LPVOID arg) {
    zcsr_audio* a = (zcsr_audio*)arg;
    a->thread_fn(a->thread_arg);
    return 0;
}

bool zcsr_audio_platform_start(zcsr_audio* a, zcsr_audio_thread_fn fn, void* arg) {
    HANDLE handle;
    if (!a) return false;
    a->thread_fn = fn;
    a->thread_arg = arg;
    InitializeCriticalSection(audio_cs(a));
    InitializeConditionVariable(audio_cv(a));
    handle = CreateThread(NULL, 0, zcsr_audio_win32_trampoline, a, 0, NULL);
    if (!handle) {
        DeleteCriticalSection(audio_cs(a));
        return false;
    }
    a->thread[0] = (uintptr_t)handle;
    return true;
}

void zcsr_audio_platform_stop(zcsr_audio* a) {
    HANDLE handle;
    if (!a) return;
    handle = (HANDLE)a->thread[0];
    /* Stop async playback before joining the worker thread. */
    PlaySoundA(NULL, NULL, 0);
    WaitForSingleObject(handle, INFINITE);
    CloseHandle(handle);
    DeleteCriticalSection(audio_cs(a));
}

void zcsr_audio_platform_lock(zcsr_audio* a) {
    EnterCriticalSection(audio_cs(a));
}

void zcsr_audio_platform_unlock(zcsr_audio* a) {
    LeaveCriticalSection(audio_cs(a));
}

void zcsr_audio_platform_signal(zcsr_audio* a) {
    WakeConditionVariable(audio_cv(a));
}

void zcsr_audio_platform_wait(zcsr_audio* a) {
    SleepConditionVariableCS(audio_cv(a), audio_cs(a), INFINITE);
}

void zcsr_audio_platform_backend_play(const char* path) {
    if (path) PlaySoundA(path, NULL, SND_FILENAME | SND_ASYNC);
}

void zcsr_audio_platform_backend_stop(void) {
    PlaySoundA(NULL, NULL, 0);
}

bool zcsr_audio_platform_playback_available(void) {
    return true;
}

void zcsr_audio_platform_report_unsupported(void) {
    /* A real backend exists here; nothing to report. */
}

#endif /* _WIN32 */

#if !ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty off Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_audio_win32_unused_tu_;
#endif
