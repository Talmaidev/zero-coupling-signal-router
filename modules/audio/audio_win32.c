#include "zcsr/platform_predicates.h"
/* audio_win32.c — Win32 audio leaf: PlaySound backend only.
 *
 * Compiles only on Windows. The portable queue/WAV/command logic and the
 * thread/sync primitives live in audio.c; this TU is the only one in the audio
 * module that sees <windows.h> and <mmsystem.h>.
 *
 * audio_win32.c — Win32 音频叶子：仅 PlaySound 后端。
 * 仅在 Windows 编译。可移植队列/WAV/命令逻辑和线程/同步原语位于 audio.c；本翻译单元
 * 是音频模块中唯一可见 <windows.h> 和 <mmsystem.h> 的文件。 */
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
    /* A real backend exists here; nothing to report. 此处存在真实后端，无需报告。 */
}

#endif /* ZCSR_PLATFORM_IS_WINDOWS */

#if !ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty off Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out.
 * 保持翻译单元在非 Windows 上非空；受保护主体被编译排除时，MSVC C4206 在 /WX 下是错误。 */
typedef int zcsr_audio_win32_unused_tu_;
#endif
