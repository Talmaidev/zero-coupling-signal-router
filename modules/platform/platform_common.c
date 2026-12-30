/* platform_common.c — shared pool, DPI, focus, display helpers.
 *
 * Portable core for the platform abstraction. Backend-specific surface
 * creation, display enumeration, cursor and refresh-rate behavior live in the
 * per-backend leaves (platform_win32.c / platform_android.c / platform_cocoa.m
 * / platform_x11.c / platform_wayland.c / platform_headless.c); this TU
 * contains no OS conditional branches.
 *
 * 共享池、DPI、焦点、显示辅助。
 * 平台抽象的可移植核心。后端特定的 surface 创建、显示枚举、光标和刷新率行为位于各后端
 * 叶子；本翻译单元不含 OS 条件分支。
 */
#include "zcsr/platform.h"
#include "platform_internal.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#include <math.h>
#include <string.h>

/* zcsr_surface struct, pool, acquire/release, dpi update live in
 * platform_internal.h (shared with per-backend files like platform_wayland.c). */

zcsr_surface zcsr_surfaces[ZCSR_SURFACE_POOL];

zcsr_surface* zcsr_surface_acquire(void) {
    for (size_t i = 0; i < ZCSR_SURFACE_POOL; ++i) {
        if (!zcsr_surfaces[i].in_use) {
            zcsr_surfaces[i].in_use = true;
            return &zcsr_surfaces[i];
        }
    }
    return 0;
}

void zcsr_surface_release(zcsr_surface* s) {
    if (!s) return;
    *s = (zcsr_surface){ 0 };
    s->dpi_scale = 1.0f;
}

void zcsr_surface_update_dpi_scale(
    zcsr_surface* s,
    float new_scale
) {
    float old_scale;
    zcsr_dpi_changed_fn callback;
    void* user;
    if (!s || !s->in_use) return;
    if (!isfinite(new_scale) || new_scale <= 0.0f) return;
    old_scale = s->dpi_scale;
    if (fabsf(new_scale - old_scale) < 0.01f) return;
    s->dpi_scale = new_scale;
    callback = s->dpi_cb;
    user = s->dpi_user;
    if (callback) {
        callback(s, new_scale, user);
    }
}

void zcsr_surface_set_dpi_callback(
    zcsr_surface* s,
    zcsr_dpi_changed_fn callback,
    void* user
) {
    if (!s || !s->in_use) return;
    s->dpi_cb = callback;
    s->dpi_user = callback ? user : NULL;
}

bool zcsr_platform_validate_size_limits(
    int min_w, int min_h,
    int max_w, int max_h
) {
    if (min_w < 0 || min_h < 0 || max_w < 0 || max_h < 0) return false;
    if ((min_w > 0 && max_w > 0 && min_w > max_w) ||
        (min_h > 0 && max_h > 0 && min_h > max_h)) return false;
    return true;
}

bool zcsr_platform_logical_min_size_to_physical(
    int logical_w, int logical_h,
    float dpi_scale,
    int* physical_w, int* physical_h
) {
    double scale;
    double scaled_w, scaled_h;
    int out_w, out_h;

    if (!physical_w || !physical_h) return false;
    if (logical_w < 0 || logical_h < 0) return false;

    /* A partially zero minimum cannot describe a rectangular client area.
     * Match the shell's clear semantics: 0 in either dimension clears both. */
    if (logical_w == 0 || logical_h == 0) {
        *physical_w = 0;
        *physical_h = 0;
        return true;
    }

    scale = (isfinite(dpi_scale) && dpi_scale > 0.0f) ? (double)dpi_scale : 1.0;
    scaled_w = floor((double)logical_w * scale + 0.5);
    scaled_h = floor((double)logical_h * scale + 0.5);
    if (scaled_w > (double)INT_MAX || scaled_h > (double)INT_MAX) return false;

    out_w = (int)scaled_w;
    out_h = (int)scaled_h;
    if (out_w < 1) out_w = 1;
    if (out_h < 1) out_h = 1;
    *physical_w = out_w;
    *physical_h = out_h;
    return true;
}

bool zcsr_surface_set_size_limits(
    zcsr_surface* s,
    int min_w, int min_h,
    int max_w, int max_h
) {
    if (!s || !s->in_use) return false;
    if (!zcsr_platform_validate_size_limits(min_w, min_h, max_w, max_h)) return false;
    /* Capability check is owned by the backend leaf: Android does not support
     * window size limits. */
    if (!zcsr_platform_supports_size_limits()) return false;
    s->min_w = min_w;
    s->min_h = min_h;
    s->max_w = max_w;
    s->max_h = max_h;
    zcsr_surface_apply_size_limits(s);
    return true;
}

void zcsr_surface_dispatch_focus(
    zcsr_surface* s,
    zcsr_focus_event event
) {
    zcsr_focus_fn callback;
    void* user;
    if (!s || !s->in_use) return;
    if (event != ZCSR_FOCUS_GAINED && event != ZCSR_FOCUS_LOST) return;
    callback = s->focus_cb;
    user = s->focus_user;
    if (callback) {
        callback(s, event, user);
    }
}

void zcsr_surface_set_focus_callback(
    zcsr_surface* s,
    zcsr_focus_fn callback,
    void* user
) {
    if (!s || !s->in_use) return;
    s->focus_cb = callback;
    s->focus_user = callback ? user : NULL;
}

void zcsr_surface_notify_focus(zcsr_surface* s, bool focused) {
    zcsr_surface_dispatch_focus(s, focused ? ZCSR_FOCUS_GAINED : ZCSR_FOCUS_LOST);
}

/* ===================================================================== */
/* A1 — display enumeration and window management                         */
/* ===================================================================== */

/* Copy at most cap-1 bytes, always NUL-terminated. */
void zcsr_copy_name(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (src) {
        for (; i + 1 < cap && src[i] != '\0'; ++i) {
            dst[i] = src[i];
        }
    }
    dst[i] = '\0';
}

/* Copy at most sizeof(out->name)-1 bytes, always NUL-terminated. */
void zcsr_display_set_name(zcsr_display_info* out, const char* name) {
    zcsr_copy_name(out->name, sizeof(out->name), name);
}

/* A conservative "unknown single display" fallback. Width/height/refresh are
 * 0 (unknown), dpi is 1.0; never fabricate a resolution or refresh rate. */
zcsr_display_info zcsr_unknown_display(int id) {
    zcsr_display_info info;
    memset(&info, 0, sizeof(info));
    info.id = id;
    info.dpi_scale = 1.0f;
    info.is_primary = 1;
    zcsr_display_set_name(&info, "Unknown");
    return info;
}
