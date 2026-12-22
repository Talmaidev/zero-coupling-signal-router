#ifndef ZCSR_PLATFORM_COCOA_H
#define ZCSR_PLATFORM_COCOA_H
/* Thin C-ABI shim over the Cocoa (NSWindow) backend. Implemented in platform_cocoa.m.
 * Pure C signatures so platform.c stays C and no Objective-C leaks across the boundary.
 * Same-module header (no cross-module/relative include) — zero-coupling preserved.
 * 封装 Cocoa (NSWindow) 后端的薄 C-ABI shim，实现在 platform_cocoa.m。纯 C 签名使
 * platform.c 保持 C，不让 Objective-C 跨越边界泄漏。同模块头（无跨模块/相对 include）
 * ——保持零耦合。 */
#include "zcsr/platform.h"
#include <stdbool.h>

/* Create an NSWindow; return a retained NSWindow* as void*, or NULL on failure.
 * The initial style is borderless + transparent + always-on-top (overlay
 * semantics, matching the Win32 BORDERLESS default). To become a normal
 * application window, the caller must then call
 * zcsr_cocoa_window_set_mode(WINDOWED).
 *
 * 创建 NSWindow；返回 retained NSWindow* 作为 void*，失败返回 NULL。
 * 初始样式是 borderless + 透明 + 置顶（overlay 语义，与 Win32 的 BORDERLESS 默认一致）。
 * 要变成正常应用窗口，调用方必须再调 zcsr_cocoa_window_set_mode(WINDOWED)。 */
void* zcsr_cocoa_window_create(const char* title, int x, int y, int w, int h);
void  zcsr_cocoa_window_destroy(void* ns_window);
/* Take + clear the NSWindowDelegate close request recorded by
 * windowShouldClose: / applicationShouldTerminate:
 * 取出并清除由 windowShouldClose: / applicationShouldTerminate: 记录的
 * NSWindowDelegate 关闭请求。 */
bool  zcsr_platform_cocoa_take_close(zcsr_surface* s);
/* Drain pending Cocoa events for the app (non-blocking).
 * 排干应用待处理 Cocoa 事件（非阻塞）。 */
void  zcsr_cocoa_window_pump(void* ns_window);

/* Switch window style. mode values match zcsr_window_mode:
 *   0 = WINDOWED (title bar, resizable, normal layer)
 *   1 = BORDERLESS (borderless, transparent, always-on-top overlay)
 *   2 = FULLSCREEN (native fullscreen, physical resolution unchanged)
 * Returns false when the window handle is invalid or mode is out of range.
 *
 * 窗口样式切换。mode 取值与 zcsr_window_mode 一致：
 *   0 = WINDOWED（带标题栏、可缩放、普通层级）
 *   1 = BORDERLESS（无边框、透明、置顶 overlay）
 *   2 = FULLSCREEN（原生 fullscreen，不动物理分辨率）
 * 返回 false 表示窗口句柄无效或 mode 越界。 */
int   zcsr_cocoa_window_set_mode(void* ns_window, int mode);

/* Set client-area size (points). Returns false under FULLSCREEN.
 * 设置客户区尺寸（point）。在 FULLSCREEN 下返回 false。 */
int   zcsr_cocoa_window_set_content_size(void* ns_window, int w, int h);

/* Read client-area size (client pixels, already converted by backingScaleFactor)
 * and Retina backing scale. When the window is invalid, *w/*h are not written.
 *
 * 读客户区尺寸（client pixel，已按 backingScaleFactor 换算）与 Retina backing scale。
 * 窗口无效时 *w/*h 不写。 */
void  zcsr_cocoa_window_get_content_size(void* ns_window, int* w, int* h);
float zcsr_cocoa_window_backing_scale(void* ns_window);

/* Center the window on the index-th display (0 = primary). Returns 0 on failure.
 * 把窗口居中移到第 index 个显示器（0 = 主屏）。失败返回 0。 */
int   zcsr_cocoa_window_move_to_screen(void* ns_window, int index);

/* Display enumeration: count >= 1; returns false when index is out of range or
 * out==NULL.
 * 显示器枚举：count >= 1；index 越界或 out==NULL 返回 false。 */
int   zcsr_cocoa_screen_count(void);
int   zcsr_cocoa_screen_info(int index, int* out_id, char* out_name, int name_cap,
                             int* out_x, int* out_y, int* out_w, int* out_h,
                             int* out_refresh, float* out_scale, int* out_primary);

#endif /* ZCSR_PLATFORM_COCOA_H */
