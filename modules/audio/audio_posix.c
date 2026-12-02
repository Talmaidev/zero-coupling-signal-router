#include "zcsr/platform_predicates.h"
/* audio_posix.c — POSIX audio leaf: playback backend only.
 *
 * Compiles on every non-Win32 target (Linux, Android, macOS). The Cocoa
 * NSSound shim is the macOS playback backend; other POSIX targets have no
 * dependency-free desktop audio backend, so playback is reported unavailable.
 * The portable queue/WAV/command logic and thread/sync primitives live in
 * audio.c; this TU is the only non-Windows file in the audio module that sees
 * <stdio.h> for the one-time advisory. */
#if !ZCSR_PLATFORM_IS_WINDOWS

#include <stdio.h>

#include "audio_internal.h"

#if ZCSR_PLATFORM_IS_MACOS
#include "audio_cocoa.h" /* same-module C-ABI shim over the Cocoa NSSound backend */
#endif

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

#endif /* !ZCSR_PLATFORM_IS_WINDOWS */

#if ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty on Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_audio_posix_unused_tu_;
#endif
