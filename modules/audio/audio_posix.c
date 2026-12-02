#include "zcsr/platform_predicates.h"
/* audio_posix.c — POSIX audio leaf: pthread thread/sync primitives.
 *
 * Compiles on every non-Win32 target (Linux, Android, macOS). The Cocoa
 * NSSound shim is the macOS playback backend; other POSIX targets have no
 * dependency-free desktop audio backend, so playback is reported unavailable
 * while registration/thread state stays testable.
 *
 * The portable queue/WAV/command logic lives in audio.c; this TU is the only
 * non-Windows file in the audio module that sees <pthread.h>. */
#if !ZCSR_PLATFORM_IS_WINDOWS

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "audio_internal.h"

#if ZCSR_PLATFORM_IS_MACOS
#include "audio_cocoa.h" /* same-module C-ABI shim over the Cocoa NSSound backend */
#endif

_Static_assert(sizeof(pthread_t) <= sizeof(((zcsr_audio*)0)->thread),
               "audio thread slot cannot hold a pthread_t");
_Static_assert(sizeof(pthread_mutex_t) <= sizeof(((zcsr_audio*)0)->mutex),
               "audio mutex slot is too small for pthread_mutex_t");
_Static_assert(sizeof(pthread_cond_t) <= sizeof(((zcsr_audio*)0)->cond),
               "audio cond slot is too small for pthread_cond_t");

static pthread_mutex_t* audio_mutex(zcsr_audio* a) {
    return (pthread_mutex_t*)(void*)a->mutex;
}

static pthread_cond_t* audio_cond(zcsr_audio* a) {
    return (pthread_cond_t*)(void*)a->cond;
}

static void* zcsr_audio_posix_trampoline(void* arg) {
    zcsr_audio* a = (zcsr_audio*)arg;
    a->thread_fn(a->thread_arg);
    return NULL;
}

bool zcsr_audio_platform_start(zcsr_audio* a, zcsr_audio_thread_fn fn, void* arg) {
    if (!a) return false;
    if (pthread_mutex_init(audio_mutex(a), NULL) != 0) return false;
    if (pthread_cond_init(audio_cond(a), NULL) != 0) {
        pthread_mutex_destroy(audio_mutex(a));
        return false;
    }
    a->thread_fn = fn;
    a->thread_arg = arg;
    if (pthread_create((pthread_t*)(void*)a->thread, NULL,
                       zcsr_audio_posix_trampoline, a) != 0) {
        pthread_cond_destroy(audio_cond(a));
        pthread_mutex_destroy(audio_mutex(a));
        return false;
    }
    return true;
}

void zcsr_audio_platform_stop(zcsr_audio* a) {
    pthread_t thread;
    if (!a) return;
    memcpy(&thread, a->thread, sizeof(thread));
    pthread_join(thread, NULL);
    pthread_cond_destroy(audio_cond(a));
    pthread_mutex_destroy(audio_mutex(a));
}

void zcsr_audio_platform_lock(zcsr_audio* a) {
    pthread_mutex_lock(audio_mutex(a));
}

void zcsr_audio_platform_unlock(zcsr_audio* a) {
    pthread_mutex_unlock(audio_mutex(a));
}

void zcsr_audio_platform_signal(zcsr_audio* a) {
    pthread_cond_signal(audio_cond(a));
}

void zcsr_audio_platform_wait(zcsr_audio* a) {
    pthread_cond_wait(audio_cond(a), audio_mutex(a));
}

void zcsr_audio_platform_backend_play(const char* path) {
#if ZCSR_PLATFORM_IS_MACOS
    zcsr_cocoa_sound_play(path); /* NSSound, single-stream */
#else
    (void)path; /* No dependency-free POSIX desktop audio backend. */
#endif
}

void zcsr_audio_platform_backend_stop(void) {
#if ZCSR_PLATFORM_IS_MACOS
    zcsr_cocoa_sound_stop();
#endif
}

bool zcsr_audio_platform_playback_available(void) {
#if ZCSR_PLATFORM_IS_MACOS
    return true;
#else
    return false;
#endif
}

void zcsr_audio_platform_report_unsupported(void) {
#if !ZCSR_PLATFORM_IS_MACOS
    static bool reported;
    if (!reported) {
        reported = true;
        fprintf(stderr,
                "[audio] legacy zcsr_audio has no playback backend on this platform; "
                "use zcsr/audio_mix.h (PipeWire/AAudio). Registration/thread state remain available.\n");
    }
#else
    /* A real backend exists here; nothing to report. */
#endif
}

#endif /* !_WIN32 */

#if ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty on Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_audio_posix_unused_tu_;
#endif
