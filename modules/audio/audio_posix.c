#include "zcsr/platform_predicates.h"
/* audio_posix.c — POSIX audio leaf: playback backend only.
 *
 * Compiles on every non-Win32 target (Linux, Android, macOS). The Cocoa
 * NSSound shim is the macOS playback backend; other POSIX targets have no
 * dependency-free desktop audio backend, so playback is reported unavailable.
 * The portable queue/WAV/command logic and thread/sync primitives live in
 * audio.c; this TU is the only non-Windows file in the audio module that sees
 * <stdio.h> for the one-time advisory.
 *
 * audio_posix.c — POSIX 音频叶子：仅播放后端。
 * 在所有非 Win32 目标（Linux、Android、macOS）编译。Cocoa NSSound shim 是 macOS
 * 播放后端；其他 POSIX 目标无免依赖桌面音频后端，因此播放报告为不可用。可移植队列/WAV/
 * 命令逻辑和线程/同步原语位于 audio.c；本翻译单元是音频模块中唯一为一次性提示而包含
 * <stdio.h> 的非 Windows 文件。 */
#if !ZCSR_PLATFORM_IS_WINDOWS

#include <stdio.h>

#include "audio_internal.h"

#if ZCSR_PLATFORM_IS_MACOS
#include "audio_cocoa.h" /* same-module C-ABI shim over the Cocoa NSSound backend / 封装 Cocoa NSSound 后端的同模块 C-ABI shim */
#endif

void zcsr_audio_platform_backend_play(const char* path) {
#if ZCSR_PLATFORM_IS_MACOS
    zcsr_cocoa_sound_play(path); /* NSSound, single-stream / NSSound，单流 */
#else
    (void)path; /* No dependency-free POSIX desktop audio backend. / 无免依赖 POSIX 桌面音频后端。 */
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
    /* A real backend exists here; nothing to report. 此处存在真实后端，无需报告。 */
#endif
}

#endif /* !ZCSR_PLATFORM_IS_WINDOWS */

#if ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty on Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out.
 * 保持翻译单元在 Windows 上非空；受保护主体被编译排除时，MSVC C4206 在 /WX 下是错误。 */
typedef int zcsr_audio_posix_unused_tu_;
#endif
