/* Cocoa (macOS) audio backend via NSSound. Objective-C, compiled only on Apple.
 * Implements the C-ABI shim in audio_cocoa.h. Includes only the same-module shim header and the
 * system Cocoa framework — no cross-module includes (zero-coupling preserved).
 *
 * Single-stream (one current sound), matching the Win32 PlaySound behavior. The audio module
 * calls these under its engine mutex (one command thread), so the static current-sound reference
 * is serialized. ARC-managed (CMake compiles the .m files with -fobjc-arc).
 *
 * Status: this file is compiled only by the Apple CMake branch; the macOS CI
 * job compiles it. Real macOS audio acceptance follows the path recorded in
 * `docs/PLATFORM_VERIFICATION.md`; the Windows/Linux/Android checkout does not compile it.
 *
 * 通过 NSSound 实现的 Cocoa（macOS）音频后端。Objective-C，仅在 Apple 平台编译。
 * 实现 audio_cocoa.h 中的 C-ABI shim。仅包含同模块 shim 头和系统 Cocoa 框架——无
 * 跨模块 include（保持零耦合）。
 *
 * 单流（一个当前声音），匹配 Win32 PlaySound 行为。音频模块在引擎互斥锁下调用这些
 * 接口（一个命令线程），因此静态当前声音引用是序列化的。ARC 管理（CMake 用
 * -fobjc-arc 编译 .m 文件）。
 *
 * 状态：此文件仅由 Apple CMake 分支编译；macOS CI 作业编译它。真实 macOS 音频验收
 * 遵循 `docs/PLATFORM_VERIFICATION.md` 记录的路径；Windows/Linux/Android 检出不编译它。 */
#if defined(__APPLE__)
#import <Cocoa/Cocoa.h>
#include "audio_cocoa.h"

static NSSound* g_current_sound = nil; /* strong (ARC) / strong（ARC 强引用） */

void zcsr_cocoa_sound_play(const char* wav_path) {
    if (!wav_path) return;
    @autoreleasepool {
        NSString* path = [NSString stringWithUTF8String:wav_path];
        NSSound* sound = [[NSSound alloc] initWithContentsOfFile:path byReference:YES];
        if (!sound) return;
        if (g_current_sound) [g_current_sound stop];
        g_current_sound = sound; /* ARC releases the previous, retains the new / ARC 释放旧对象，持有新对象 */
        [g_current_sound play];
    }
}

void zcsr_cocoa_sound_stop(void) {
    @autoreleasepool {
        if (g_current_sound) {
            [g_current_sound stop];
            g_current_sound = nil;
        }
    }
}

#endif /* __APPLE__ */
