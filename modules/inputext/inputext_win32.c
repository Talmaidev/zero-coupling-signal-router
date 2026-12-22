#include "zcsr/platform_predicates.h"
/* inputext_win32.c — Win32 inputext backend: message subclassing + XInput.
 *
 * Compiles only on Windows. The portable state, queue and edge-merge logic
 * lives in inputext.c; this TU is the only inputext file that sees the Win32
 * message/XInput headers.
 */
#if ZCSR_PLATFORM_IS_WINDOWS

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <xinput.h>

#include "inputext_internal.h"

#include <limits.h>
#include <string.h>

static void zcsr_input_text_push_utf16(zcsr_input_ext* in, uint16_t ch) {
    if (!in) return;
    if (ch >= 0xD800u && ch <= 0xDBFFu) {
        in->text_high_surrogate = ch;
        return;
    }
    if (ch >= 0xDC00u && ch <= 0xDFFFu) {
        if (in->text_high_surrogate) {
            uint32_t cp = 0x10000u +
                (((uint32_t)in->text_high_surrogate - 0xD800u) << 10) +
                ((uint32_t)ch - 0xDC00u);
            in->text_high_surrogate = 0;
            zcsr_input_text_push_codepoint(in, cp);
        }
        return;
    }
    in->text_high_surrogate = 0;
    zcsr_input_text_push_codepoint(in, (uint32_t)ch);
}

static bool zcsr_window_has_focus(HWND hwnd) {
    HWND foreground;

    if (!hwnd) return false;

    foreground = GetForegroundWindow();

    return foreground == hwnd ||
        (foreground != NULL &&
         IsChild(hwnd, foreground) != FALSE);
}

static float zcsr_norm_thumb(SHORT value) {
    if (value < 0) {
        return (float)value / 32768.0f;
    }

    return (float)value / 32767.0f;
}

static float zcsr_norm_trigger(BYTE value) {
    return (float)value / 255.0f;
}

static void zcsr_set_button(
    zcsr_pad_state* pad,
    zcsr_pad_button button,
    bool down ) {
    uint16_t bit;

    if (!pad) return;

    if ((unsigned)button >= (unsigned)ZCSR_PAD_BUTTON_COUNT) {
        return;
    }

    bit = (uint16_t)(1U << (unsigned)button);

    if (down) {
        pad->buttons = (uint16_t)(pad->buttons | bit);
    } else {
        pad->buttons = (uint16_t)(
            pad->buttons & (uint16_t)~bit
        );
    }
}

void zcsr_scan_gamepads(zcsr_input_ext* in) {
    DWORD i;

    if (!in) return;

    for (i = 0; i < (DWORD)ZCSR_PAD_MAX; ++i) {
        XINPUT_STATE state;
        DWORD result;

        memset(&state, 0, sizeof(state));
        result = XInputGetState(i, &state);

        if (result != ERROR_SUCCESS) {
            in->pads[i] = (zcsr_pad_state){ 0 };
        } else {
            in->pads[i] = (zcsr_pad_state){ 0 };
            in->pads[i].connected = true;
        }
    }
}

void zcsr_close_gamepads(zcsr_input_ext* in) {
    DWORD i;

    if (!in) return;

    for (i = 0; i < (DWORD)ZCSR_PAD_MAX; ++i) {
        in->pads[i] = (zcsr_pad_state){ 0 };
    }
}

void zcsr_pump_gamepads(zcsr_input_ext* in) {
    DWORD i;

    if (!in) return;

    for (i = 0; i < (DWORD)ZCSR_PAD_MAX; ++i) {
        XINPUT_STATE state;
        zcsr_pad_state* pad = &in->pads[i];
        DWORD result;

        memset(&state, 0, sizeof(state));
        result = XInputGetState(i, &state);

        if (result != ERROR_SUCCESS) {
            *pad = (zcsr_pad_state){ 0 };
            continue;
        }

        pad->connected = true;
        pad->buttons = 0;

        pad->lx = zcsr_norm_thumb(state.Gamepad.sThumbLX);
        pad->ly = -zcsr_norm_thumb(state.Gamepad.sThumbLY);
        pad->rx = zcsr_norm_thumb(state.Gamepad.sThumbRX);
        pad->ry = -zcsr_norm_thumb(state.Gamepad.sThumbRY);

        pad->lt = zcsr_norm_trigger(state.Gamepad.bLeftTrigger);
        pad->rt = zcsr_norm_trigger(state.Gamepad.bRightTrigger);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_A) != 0)
            zcsr_set_button(pad, ZCSR_PAD_A, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_B) != 0)
            zcsr_set_button(pad, ZCSR_PAD_B, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_X) != 0)
            zcsr_set_button(pad, ZCSR_PAD_X, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_Y) != 0)
            zcsr_set_button(pad, ZCSR_PAD_Y, true);

        if ((state.Gamepad.wButtons &
            XINPUT_GAMEPAD_LEFT_SHOULDER) != 0)
            zcsr_set_button(pad, ZCSR_PAD_LB, true);

        if ((state.Gamepad.wButtons &
            XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0)
            zcsr_set_button(pad, ZCSR_PAD_RB, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_BACK) != 0)
            zcsr_set_button(pad, ZCSR_PAD_BACK, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_START) != 0)
            zcsr_set_button(pad, ZCSR_PAD_START, true);

        if ((state.Gamepad.wButtons &
            XINPUT_GAMEPAD_LEFT_THUMB) != 0)
            zcsr_set_button(pad, ZCSR_PAD_LSTICK, true);

        if ((state.Gamepad.wButtons &
            XINPUT_GAMEPAD_RIGHT_THUMB) != 0)
            zcsr_set_button(pad, ZCSR_PAD_RSTICK, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0)
            zcsr_set_button(pad, ZCSR_PAD_DUP, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0)
            zcsr_set_button(pad, ZCSR_PAD_DDOWN, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0)
            zcsr_set_button(pad, ZCSR_PAD_DLEFT, true);

        if ((state.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0)
            zcsr_set_button(pad, ZCSR_PAD_DRIGHT, true);
    }
}

static uint8_t zcsr_mouse_buttons(void) {
    uint8_t buttons = 0;
    SHORT state;

    /* 0x8000 = currently held, 0x0001 = pressed since the previous query. A
     * click can complete between two pumps, so honour both bits: otherwise a
     * fast right-click never reaches a menu that only opens on the press edge. */
    state = GetAsyncKeyState(VK_LBUTTON);
    if ((state & 0x8000) != 0) {
        buttons = (uint8_t)(buttons | (uint8_t)ZCSR_MOUSE_LEFT);
    }

    state = GetAsyncKeyState(VK_RBUTTON);
    if ((state & 0x8000) != 0) {
        buttons = (uint8_t)(buttons | (uint8_t)ZCSR_MOUSE_RIGHT);
    }

    state = GetAsyncKeyState(VK_MBUTTON);
    if ((state & 0x8000) != 0) {
        buttons = (uint8_t)(buttons | (uint8_t)ZCSR_MOUSE_MIDDLE);
    }

    return buttons;
}

static uint8_t zcsr_mouse_mods_win32(WPARAM wparam) {
    uint8_t mods = 0;
    if ((wparam & MK_CONTROL) != 0) mods |= ZCSR_MOD_CTRL;
    if ((wparam & MK_SHIFT) != 0) mods |= ZCSR_MOD_SHIFT;
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) mods |= ZCSR_MOD_ALT;
    if ((GetKeyState(VK_LWIN) & 0x8000) != 0 ||
        (GetKeyState(VK_RWIN) & 0x8000) != 0) mods |= ZCSR_MOD_GUI;
    return mods;
}

static int zcsr_clamp_mouse_x(int x, LONG width) {
    if (width <= 0) return 0;
    if (x < 0) return 0;
    if (x >= (int)width) return (int)width - 1;

    return x;
}

static int zcsr_clamp_mouse_y(int y, LONG height) {
    if (height <= 0) return 0;
    if (y < 0) return 0;
    if (y >= (int)height) return (int)height - 1;

    return y;
}

static void zcsr_accumulate_wheel(
    zcsr_input_ext* in,
    int delta ) {
    int total;
    int ticks;

    if (!in) return;

    total = in->wheel_remainder + delta;
    ticks = total / WHEEL_DELTA;
    in->wheel_remainder = total % WHEEL_DELTA;

    if (ticks > 0 && in->wheel_accum > INT_MAX - ticks) {
        in->wheel_accum = INT_MAX;
    } else if (ticks < 0 &&
               in->wheel_accum < INT_MIN - ticks) {
        in->wheel_accum = INT_MIN;
    } else {
        in->wheel_accum += ticks;
    }
}

static LRESULT CALLBACK zcsr_input_mouse_subclass_proc(
    HWND hwnd,
    UINT message,
    WPARAM wparam,
    LPARAM lparam,
    UINT_PTR subclass_id,
    DWORD_PTR ref_data ) {
    zcsr_input_ext* in =
        (zcsr_input_ext*)(uintptr_t)ref_data;

    (void)subclass_id;
    (void)wparam;

    /* --- mouse button events (event-driven edge detection) --- */
    if (in && in->mouse_subclass_hwnd == hwnd) {
        switch (message) {
            case WM_LBUTTONDOWN:
                in->mouse_btn_pressed |= ZCSR_MOUSE_LEFT;
                /* Record the press point and platform-independent modifiers
                 * before the cursor is allowed to move. */
                zcsr_mouse_record_left_down(
                    in,
                    (int)(short)LOWORD(lparam),
                    (int)(short)HIWORD(lparam),
                    zcsr_mouse_mods_win32(wparam));
                break;
            case WM_LBUTTONUP:
                in->mouse_btn_released |= ZCSR_MOUSE_LEFT;
                in->mouse.x = (int)(short)LOWORD(lparam);
                in->mouse.y = (int)(short)HIWORD(lparam);
                in->mouse_have_pos = true;
                /* The press origin is one gesture, not a permanent field: clear
                 * it on the matching release (and on focus loss below), so a
                 * consumer cannot mistake a stale press for a held drag. */
                zcsr_mouse_clear_down(in);
                break;
            case WM_RBUTTONDOWN:
                in->mouse_btn_pressed |= ZCSR_MOUSE_RIGHT;
                in->mouse.x = (int)(short)LOWORD(lparam);
                in->mouse.y = (int)(short)HIWORD(lparam);
                in->mouse_have_pos = true;
                break;
            case WM_RBUTTONUP:
                in->mouse_btn_released |= ZCSR_MOUSE_RIGHT;
                in->mouse.x = (int)(short)LOWORD(lparam);
                in->mouse.y = (int)(short)HIWORD(lparam);
                in->mouse_have_pos = true;
                break;
            case WM_MBUTTONDOWN:
                in->mouse_btn_pressed |= ZCSR_MOUSE_MIDDLE;
                in->mouse.x = (int)(short)LOWORD(lparam);
                in->mouse.y = (int)(short)HIWORD(lparam);
                in->mouse_have_pos = true;
                break;
            case WM_MBUTTONUP:
                in->mouse_btn_released |= ZCSR_MOUSE_MIDDLE;
                in->mouse.x = (int)(short)LOWORD(lparam);
                in->mouse.y = (int)(short)HIWORD(lparam);
                in->mouse_have_pos = true;
                break;
            case WM_CHAR:
            case WM_IME_CHAR:
                zcsr_input_text_push_utf16(in, (uint16_t)wparam);
                break;
            case WM_KILLFOCUS:
                in->mouse.buttons = 0;
                in->mouse_btn_pressed = 0;
                in->mouse_btn_released = 0;
                zcsr_mouse_clear_down(in);
                break;
            case WM_ACTIVATE:
                if (LOWORD(wparam) == WA_INACTIVE) {
                    in->mouse.buttons = 0;
                    in->mouse_btn_pressed = 0;
                    in->mouse_btn_released = 0;
                    zcsr_mouse_clear_down(in);
                }
                break;
        }
    }

    if (message == WM_MOUSEWHEEL &&
        in &&
        in->mouse_subclass_hwnd == hwnd &&
        zcsr_window_has_focus(hwnd)) {

        int delta = (int)(short)GET_WHEEL_DELTA_WPARAM(wparam);

        zcsr_accumulate_wheel(in, delta);
    }

    if (message == WM_NCDESTROY) {
        (void)RemoveWindowSubclass(
            hwnd,
            zcsr_input_mouse_subclass_proc,
            (UINT_PTR)(uintptr_t)in
        );

        if (in && in->mouse_subclass_hwnd == hwnd) {
            in->mouse_subclass_hwnd = NULL;
            in->mouse_inside = false;
            in->mouse_have_pos = false;
            in->mouse.have_down = false;
            in->wheel_accum = 0;
            in->wheel_remainder = 0;
        }
    }

    return DefSubclassProc(hwnd, message, wparam, lparam);
}

void zcsr_select_mouse_events(
    zcsr_input_ext* in,
    zcsr_surface* window ) {
    HWND hwnd = NULL;

    if (!in) return;

    if (window) {
        hwnd = (HWND)zcsr_surface_native_handle(window);
    }

    if (in->mouse_subclass_hwnd &&
        in->mouse_subclass_hwnd != hwnd) {

        (void)RemoveWindowSubclass(
            in->mouse_subclass_hwnd,
            zcsr_input_mouse_subclass_proc,
            (UINT_PTR)(uintptr_t)in
        );

        in->mouse_subclass_hwnd = NULL;
    }

    if (!hwnd) {
        in->mouse_inside = false;
        in->mouse_have_pos = false;
        in->mouse.buttons = 0;
        in->wheel_accum = 0;
        in->wheel_remainder = 0;
        return;
    }

    if (in->mouse_subclass_hwnd == hwnd) return;

    if (SetWindowSubclass(
            hwnd,
            zcsr_input_mouse_subclass_proc,
            (UINT_PTR)(uintptr_t)in,
            (DWORD_PTR)(uintptr_t)in)) {
        in->mouse_subclass_hwnd = hwnd;
    }
}

void zcsr_pump_mouse(
    zcsr_input_ext* in,
    zcsr_surface* window ) {
    HWND hwnd;
    POINT pt;
    RECT client;
    LONG width;
    LONG height;
    bool inside;
    int x;
    int y;

    if (!in) return;

    in->mouse.dx = 0;
    in->mouse.dy = 0;

    in->mouse.wheel = in->wheel_accum;
    in->wheel_accum = 0;

    in->mouse.buttons = 0;

    if (!window) {
        in->mouse_inside = false;
        in->mouse_btn_pressed = 0;
        in->mouse_btn_released = 0;
        return;
    }

    hwnd = (HWND)zcsr_surface_native_handle(window);
    if (!hwnd) {
        in->mouse_inside = false;
        in->mouse_btn_pressed = 0;
        in->mouse_btn_released = 0;
        return;
    }

    bool has_focus = zcsr_window_has_focus(hwnd);

    /* Always sample mouse position (even without focus) so hover tracking
     * works when the user clicks the window to focus it. */
    if (!GetClientRect(hwnd, &client)) {
        in->mouse_inside = false;
        return;
    }

    width = client.right - client.left;
    height = client.bottom - client.top;

    if (width <= 0 || height <= 0) {
        in->mouse_inside = false;
        in->mouse_have_pos = false;
        return;
    }

    if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt)) {
        in->mouse_inside = false;
        return;
    }

    inside = PtInRect(&client, pt) != FALSE;

    x = zcsr_clamp_mouse_x(pt.x, width);
    y = zcsr_clamp_mouse_y(pt.y, height);

    if (!in->mouse_have_pos) {
        in->mouse.x = x;
        in->mouse.y = y;
        in->mouse_have_pos = true;
        in->mouse_inside = inside;
    } else if ((in->mouse_btn_pressed | in->mouse_btn_released) == 0u) {
        /* Only overwrite with the system cursor position when there are no button
         * edges. The lparam in press/release messages is the real hit point for
         * this click; for synthesized input or when the cursor has not moved,
         * GetCursorPos may still return the previous frame position, and overwriting
         * would map the click to the previous row.
         *
         * 只有没有按钮边沿时才用系统光标位置覆盖。按下/松开消息里的
         * lparam 是这次点击的真实落点；合成输入或光标未移动时，
         * GetCursorPos 可能仍是上一帧的位置，覆盖会把点击判到上一行。 */
        if (inside && in->mouse_inside) {
            in->mouse.dx = x - in->mouse.x;
            in->mouse.dy = y - in->mouse.y;
        }
        in->mouse.x = x;
        in->mouse.y = y;
        in->mouse_inside = inside;
    } else {
        in->mouse_inside = inside;
    }

    /* Button state: only report when focused, but merge event-driven edges
     * so a click that focuses the window is not lost. */
    if (has_focus) {
        in->mouse.buttons = zcsr_mouse_buttons() | in->mouse_btn_pressed;
    } else {
        /* If a press event arrived while unfocused, the window is likely
         * being clicked to focus — report it so the UI can react. */
        if (in->mouse_btn_pressed != 0) {
            in->mouse.buttons = in->mouse_btn_pressed;
        }
    }

    /* Leave mouse_btn_pressed/released for zcsr_input_ext_pump's common
     * edge-merge step. They are event-driven edges that may arrive between
     * two pumps; clearing them here loses a fast click whose down+up both
     * happened before the next pump. The wrapper clears them after merging. */
}

/* ------------------------------------------------------------- hooks ---- */

unsigned zcsr_input_ext_backend_capabilities(void) {
    return ZCSR_TEXT_INPUT_PHYSICAL | ZCSR_TEXT_INPUT_IME_COMMIT;
}

void zcsr_input_ext_backend_shutdown(zcsr_input_ext* in) {
    (void)in;
}

void zcsr_input_ext_backend_pump_text(zcsr_input_ext* in, zcsr_surface* window) {
    (void)in; (void)window;
}

void zcsr_input_ext_backend_publish_touch(zcsr_input_ext* in) {
    (void)in;
}

zcsr_touch_state zcsr_input_ext_backend_touch(const zcsr_input_ext* in) {
    (void)in;
    return (zcsr_touch_state){ 0 };
}

#endif /* _WIN32 */

#if !ZCSR_PLATFORM_IS_WINDOWS
/* Keep the translation unit non-empty off Windows; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_inputext_win32_unused_tu_;
#endif
