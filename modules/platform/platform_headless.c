#include "zcsr/platform_predicates.h"
/* platform_headless.c — window-less / unknown-platform backend.
 *
 * Compiles only on targets with no native surface backend: non-Win32,
 * non-Apple, non-Android, and on Linux only when neither X11 nor Wayland was
 * selected (ZCSR_LINUX_WINDOW_BACKEND=none). The API stays linkable and
 * callers (glrender smoke, platform tests) skip gracefully.
 *
 * This TU owns the headless capability answers: size limits are stored but
 * applied to nothing; every other window/display/cursor/refresh call is an
 * honest no-op or false.
 *
 * 无窗口/未知平台后端。
 * 仅在无原生 surface 后端的目标上编译：非 Win32、非 Apple、非 Android；Linux 上仅当未选择
 * X11 或 Wayland（ZCSR_LINUX_WINDOW_BACKEND=none）时编译。API 保持可链接，调用方
 * （glrender smoke、平台测试）会优雅跳过。
 *
 * 本翻译单元负责 headless 能力回答：尺寸限制会存储但不应用于任何对象；其他窗口/显示/光标/
 * 刷新率调用均为诚实的空操作或 false。
 */
#if !ZCSR_PLATFORM_IS_WINDOWS && !ZCSR_PLATFORM_IS_MACOS && !ZCSR_PLATFORM_IS_ANDROID && \
    (!ZCSR_PLATFORM_IS_LINUX || (!defined(ZCSR_LINUX_BACKEND_X11) && !defined(ZCSR_LINUX_BACKEND_WAYLAND)))

#include "zcsr/platform.h"
#include "platform_internal.h"

bool zcsr_platform_supports_size_limits(void) {
    /* The limits are stored on the surface; there is no native window to
     * apply them to. Keeping the capability true preserves the previous
     * behavior of accepting and recording the limits. */
    return true;
}

zcsr_surface* zcsr_surface_create(const char* title, zcsr_rect bounds) {
    (void)title; (void)bounds; return 0;
}

zcsr_surface* zcsr_surface_create_opaque(const char* title, zcsr_rect bounds) {
    (void)title; (void)bounds; return 0;
}

void zcsr_surface_destroy(zcsr_surface* s) {
    zcsr_surface_release(s);
}

void* zcsr_surface_native_handle(const zcsr_surface* s) {
    (void)s; return 0;
}

void* zcsr_surface_native_display(const zcsr_surface* s) {
    (void)s; return 0;
}

void zcsr_surface_pump_events(zcsr_surface* s) {
    (void)s;
}

bool zcsr_surface_attach_native(zcsr_surface* s, void* nw) {
    (void)s; (void)nw; return false;
}

void zcsr_surface_detach_native(zcsr_surface* s) {
    (void)s;
}

/* Normally implemented by the window backend (win32/x11/wayland); in a
 * window-less build there is nothing to re-query. */
void zcsr_surface_apply_size_limits(zcsr_surface* s) {
    (void)s;
}

int zcsr_display_count(void) {
    return 1;
}

bool zcsr_display_get(int index, zcsr_display_info* out) {
    if (!out || index != 0) return false;
    *out = zcsr_unknown_display(0);
    return true;
}

bool zcsr_surface_set_mode(zcsr_surface* s, zcsr_window_mode mode) {
    (void)s; (void)mode; return false;
}

bool zcsr_surface_set_client_size(zcsr_surface* s, int w, int h) {
    (void)s; (void)w; (void)h; return false;
}

bool zcsr_surface_set_drag_region(zcsr_surface* s, int x, int y, int w, int h) {
    (void)s; (void)x; (void)y; (void)w; (void)h; return false;
}

bool zcsr_surface_move_to_display(zcsr_surface* s, int display_id) {
    (void)s; (void)display_id; return false;
}

void zcsr_surface_get_client_size(const zcsr_surface* s, int* w, int* h) {
    (void)s; (void)w; (void)h;
}

float zcsr_surface_get_dpi_scale(const zcsr_surface* s) {
    (void)s; return 1.0f;
}

bool zcsr_surface_set_cursor_shape(zcsr_surface* s, zcsr_cursor_shape shape) {
    (void)s; (void)shape; return false;
}

bool zcsr_surface_set_cursor_visible(zcsr_surface* s, bool visible) {
    (void)s; (void)visible; return false;
}

bool zcsr_surface_set_cursor_bitmap(zcsr_surface* s, const unsigned char* rgba, int w, int h,
                                    int hot_x, int hot_y) {
    (void)s; (void)rgba; (void)w; (void)h; (void)hot_x; (void)hot_y; return false;
}

bool zcsr_surface_reset_cursor(zcsr_surface* s) {
    (void)s; return false;
}

/* No protocol to request an output mode; report the capability as false
 * instead of pretending the compositor changed refresh. */
bool zcsr_surface_set_refresh_hz(zcsr_surface* s, int hz) {
    (void)s; (void)hz;
    return false;
}

#endif /* headless / unknown platform */

#if ZCSR_PLATFORM_IS_WINDOWS || ZCSR_PLATFORM_IS_MACOS || ZCSR_PLATFORM_IS_ANDROID || \
    (ZCSR_PLATFORM_IS_LINUX && (defined(ZCSR_LINUX_BACKEND_X11) || defined(ZCSR_LINUX_BACKEND_WAYLAND)))
/* Keep the translation unit non-empty on targets where this backend is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef int zcsr_platform_headless_unused_tu_;
#endif
