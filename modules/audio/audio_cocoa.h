#ifndef ZCSR_AUDIO_COCOA_H
#define ZCSR_AUDIO_COCOA_H
/* Thin C-ABI shim over the Cocoa NSSound backend. Implemented in audio_cocoa.m.
 * Same-module header; pure C (no Objective-C, no cross-module include). Single-stream:
 * a new play replaces the current sound (matches the Win32 PlaySound behavior).
 *
 * Cocoa NSSound 后端的薄 C-ABI shim。实现在 audio_cocoa.m。同模块头；纯 C
 * （无 Objective-C、无跨模块 include）。单流：新播放替换当前声音（匹配 Win32
 * PlaySound 行为）。 */

void zcsr_cocoa_sound_play(const char* wav_path);
void zcsr_cocoa_sound_stop(void);

#endif /* ZCSR_AUDIO_COCOA_H */
