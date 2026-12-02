/* Engine-ext universal input extension — portable core.
 *
 * Additive mouse/gamepad state beside the existing keyboard module. State and
 * queues live entirely in the caller buffer. Backend-specific event sources
 * (Win32 message subclassing + XInput, Android AInputEvent + JNI, X11 XIM,
 * Wayland, Cocoa, evdev gamepads) live in the per-backend leaf TUs; this TU
 * contains no OS conditional branches.
 */
#include "zcsr/input_ext.h"
#include "inputext_internal.h"

#include <stdint.h>
#include <string.h>

#define ZCSR_MOUSE_BUTTON_MASK ((uint8_t)(ZCSR_MOUSE_LEFT | ZCSR_MOUSE_RIGHT | ZCSR_MOUSE_MIDDLE))

void zcsr_mouse_state_update_edges(zcsr_mouse_state* state, uint8_t previous_buttons) {
    uint8_t current;
    if (!state) return;
    current = (uint8_t)(state->buttons & ZCSR_MOUSE_BUTTON_MASK);
    previous_buttons = (uint8_t)(previous_buttons & ZCSR_MOUSE_BUTTON_MASK);
    state->pressed = (uint8_t)(current & (uint8_t)~previous_buttons);
    state->released = (uint8_t)(previous_buttons & (uint8_t)~current);
}

void zcsr_mouse_state_merge_event_edges(zcsr_mouse_state* state,
                                        uint8_t pressed, uint8_t released) {
    if (!state) return;
    state->pressed = (uint8_t)((state->pressed | pressed) & ZCSR_MOUSE_BUTTON_MASK);
    state->released = (uint8_t)((state->released | released) & ZCSR_MOUSE_BUTTON_MASK);
}

void zcsr_mouse_record_left_down(zcsr_input_ext* in, int x, int y, uint8_t mods) {
    if (!in) return;
    in->mouse.down_x = x;
    in->mouse.down_y = y;
    in->mouse.x = x;
    in->mouse.y = y;
    in->mouse.down_mods = (uint8_t)(mods & (ZCSR_MOD_CTRL | ZCSR_MOD_SHIFT |
                                            ZCSR_MOD_ALT | ZCSR_MOD_GUI));
    in->mouse.have_down = true;
    in->mouse_have_pos = true;
}

void zcsr_mouse_clear_down(zcsr_input_ext* in) {
    if (!in) return;
    in->mouse.have_down = false;
    in->mouse.down_mods = 0u;
    in->mouse.down_x = 0;
    in->mouse.down_y = 0;
}

/* ---- UTF-8 text queue (common to every backend with a producer) ---- */
static void zcsr_input_text_push_byte(zcsr_input_ext* in, unsigned char b) {
    if (!in || in->text_count >= sizeof(in->text_buf)) return;
    in->text_buf[in->text_count++] = (char)b;
}

void zcsr_input_text_push_utf8(zcsr_input_ext* in, const char* bytes, size_t n) {
    size_t i;
    if (!in || !bytes || n == 0u) return;
    /* Drop the whole chunk rather than split a multi-byte sequence. */
    if (n > sizeof(in->text_buf) - in->text_count) return;
    for (i = 0; i < n; ++i) {
        zcsr_input_text_push_byte(in, (unsigned char)bytes[i]);
    }
}

void zcsr_input_text_push_codepoint(zcsr_input_ext* in, uint32_t cp) {
    char utf8[4];
    size_t n;
    if (!in) return;
    if (cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return;
    if (cp == '\r') cp = '\n';
    if (cp < 0x20u && cp != '\n' && cp != '\t') return;
    if (cp < 0x80u) {
        utf8[0] = (char)cp;
        n = 1;
    } else if (cp < 0x800u) {
        utf8[0] = (char)(0xC0u | (cp >> 6));
        utf8[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    } else if (cp < 0x10000u) {
        utf8[0] = (char)(0xE0u | (cp >> 12));
        utf8[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        utf8[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    } else {
        utf8[0] = (char)(0xF0u | (cp >> 18));
        utf8[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        utf8[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        utf8[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    }
    zcsr_input_text_push_utf8(in, utf8, n);
}

size_t zcsr_input_ext_take_text(zcsr_input_ext* in, char* out, size_t capacity) {
    size_t n = 0;
    size_t max;
    if (!in || !out || capacity == 0u) return 0u;
    max = capacity - 1u;
    while (n < in->text_count && n < max) {
        unsigned char c = (unsigned char)in->text_buf[n];
        size_t len;
        if (c < 0x80u) len = 1u;
        else if ((c & 0xE0u) == 0xC0u) len = 2u;
        else if ((c & 0xF0u) == 0xE0u) len = 3u;
        else if ((c & 0xF8u) == 0xF0u) len = 4u;
        else len = 1u; /* invalid lead byte: forward it, do not stall the queue */
        if (n + len > in->text_count) break;  /* incomplete tail: keep for next call */
        if (n + len > max) break;             /* would split a sequence */
        n += len;
    }
    if (n) memcpy(out, in->text_buf, n);
    out[n] = '\0';
    if (n < in->text_count) {
        memmove(in->text_buf, in->text_buf + n, in->text_count - n);
        in->text_count -= n;
    } else {
        in->text_count = 0u;
    }
    return n;
}

unsigned zcsr_input_ext_text_input_capabilities(void) {
    return zcsr_input_ext_backend_capabilities();
}

bool zcsr_input_ext_soft_keyboard_available(void) {
    /* No backend owns a soft keyboard today: Android has no Java editor,
     * Wayland has no text-input protocol, and desktop backends only receive
     * physical-key commits. Returning true would be a capability lie. */
    return false;
}

zcsr_input_ext* zcsr_input_ext_init(void* buffer, size_t bytes) {
    zcsr_input_ext* in;
    if (!buffer || bytes < sizeof(zcsr_input_ext)) return 0;
    in = (zcsr_input_ext*)buffer;
    *in = (zcsr_input_ext){ 0 };
    zcsr_scan_gamepads(in);
    return in;
}

void zcsr_input_ext_shutdown(zcsr_input_ext* in) {
    if (!in) return;

    /* Let every backend release its native listener objects before the caller
     * buffer is zeroed. Wayland/Cocoa own wl_pointer/wl_keyboard/NSEvent
     * monitors here; leaving them alive after shutdown dereferences freed
     * caller state on the next dispatch. */
    zcsr_select_mouse_events(in, NULL);
    zcsr_close_gamepads(in);
    zcsr_input_ext_backend_shutdown(in);
    *in = (zcsr_input_ext){ 0 };
}

void zcsr_input_ext_pump(
    zcsr_input_ext* in,
    zcsr_surface* window ) {
    if (!in) return;

    if (window && (!in->initialized || in->surface != window)) {
        zcsr_select_mouse_events(in, window);

        in->surface = window;
        in->initialized = true;
    }

    if (window) {
        zcsr_pump_mouse(in, window);
    } else {
        zcsr_select_mouse_events(in, NULL);
        in->surface = NULL;
        in->initialized = false;
        in->mouse.dx = 0;
        in->mouse.dy = 0;
        in->mouse.wheel = 0;
        in->mouse.buttons = 0;
    }

    zcsr_input_ext_backend_pump_text(in, window);

    /* One-frame edges are derived in the common wrapper so every backend
     * exposes the same pressed/released contract. Event-driven backends
     * queue edges that can arrive between two pumps; a fast down+up leaves
     * buttons=0, so those edges must be merged, not discarded. */
    zcsr_mouse_state_update_edges(&in->mouse, in->mouse_prev_buttons);
    zcsr_mouse_state_merge_event_edges(&in->mouse, in->mouse_btn_pressed,
                                       in->mouse_btn_released);
    in->mouse_btn_pressed = 0;
    in->mouse_btn_released = 0;
    in->mouse_prev_buttons = in->mouse.buttons;

    zcsr_pump_gamepads(in);
    zcsr_input_ext_backend_publish_touch(in);
}

zcsr_mouse_state zcsr_input_ext_mouse(const zcsr_input_ext* in) {
    return in ? in->mouse : (zcsr_mouse_state){ 0 };
}

zcsr_pad_state zcsr_input_ext_pad(const zcsr_input_ext* in, int index) {
    if (!in || index < 0 || index >= ZCSR_PAD_MAX) return (zcsr_pad_state){ 0 };
    return in->pads[index];
}

zcsr_touch_state zcsr_input_ext_touch(const zcsr_input_ext* in) {
    return zcsr_input_ext_backend_touch(in);
}
