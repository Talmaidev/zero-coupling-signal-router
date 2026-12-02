#include "zcsr/platform_predicates.h"
/* audio_win32.c — Win32 audio leaf: PlaySound backend only.
 *
 * Compiles only on Windows. The portable queue/WAV/command logic and the
 * thread/sync primitives live in audio.c; this TU is the only one in the audio
 * module that sees <windows.h> and <mmsystem.h>. */
#if ZCSR_PLATFORM_IS_WINDOWS

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include "audio_internal.h"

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

#endif /* ZCSR_PLATFORM_IS_WINDOWS */

#if !ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty off Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_audio_win32_unused_tu_;
#endif
