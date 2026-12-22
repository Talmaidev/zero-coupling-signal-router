#include "zcsr/platform_predicates.h"
/* inputext_x11.c — X11 mouse + XIM text inputext backend.
 *
 * Compiles only on Linux with the X11 backend selected. Gamepad entry points
 * live in inputext_linux_gamepad.c. The portable state and edge-merge logic
 * lives in inputext.c.
 */
#if ZCSR_PLATFORM_IS_LINUX && defined(ZCSR_LINUX_BACKEND_X11)

#include "inputext_internal.h"

/* platform_x11.c internal accessor: X11 pointer/key state is maintained by the
 * platform pump; this only reads the snapshot and takes the wheel once (same
 * semantics as the Win32 wheel_accum).
 *
 * platform_x11.c 内部访问器：X11 的指针/按键状态由平台泵维护，
 * 这里只读取快照并把滚轮一次性取走（与 Win32 的 wheel_accum 语义一致）。 */
extern bool zcsr_platform_x11_mouse_state(zcsr_surface* s, int* x, int* y,
                                          unsigned int* buttons, int* wheel,
                                          int* down_x, int* down_y, int* have_down,
                                          unsigned int* down_mods);
extern int  zcsr_platform_x11_take_wheel(zcsr_surface* s);
extern size_t zcsr_platform_x11_take_text(zcsr_surface* s, char* out, size_t capacity);

static uint8_t zcsr_mods_from_x11(unsigned int mask) {
    uint8_t mods = 0;
    /* X11 modifier masks: Shift=1<<0, Control=1<<2, Mod1=1<<3 (Alt), Mod4=1<<6 (Super). */
    if ((mask & (1u << 0)) != 0) mods |= ZCSR_MOD_SHIFT;
    if ((mask & (1u << 2)) != 0) mods |= ZCSR_MOD_CTRL;
    if ((mask & (1u << 3)) != 0) mods |= ZCSR_MOD_ALT;
    if ((mask & (1u << 6)) != 0) mods |= ZCSR_MOD_GUI;
    return mods;
}

void zcsr_select_mouse_events(zcsr_input_ext* in, zcsr_surface* window) { (void)in; (void)window; }

void zcsr_pump_mouse(zcsr_input_ext* in, zcsr_surface* window) {
    int mx = 0, my = 0, down_x = 0, down_y = 0, have_down = 0;
    unsigned int buttons = 0, down_mods = 0;
    int rim = 0;
    if (!in) return;

    if (!window || !zcsr_platform_x11_mouse_state(window, &mx, &my, &buttons, &rim,
                                                  &down_x, &down_y, &have_down,
                                                  &down_mods)) {
        in->mouse.dx = 0;
        in->mouse.dy = 0;
        in->mouse.wheel = 0;
        in->mouse.buttons = 0;
        in->mouse_have_pos = false;
        zcsr_mouse_clear_down(in);
        return;
    }

    if (!in->mouse_have_pos) {
        in->mouse.dx = 0;
        in->mouse.dy = 0;
        in->mouse_have_pos = true;
    } else {
        in->mouse.dx = mx - in->mouse.x;
        in->mouse.dy = my - in->mouse.y;
    }
    in->mouse.x = mx;
    in->mouse.y = my;

    /* The X11 platform stores masks as (1u << button_number), button 1/2/3 =
     * left/middle/right: 1<<1 = 2 -> left, 1<<2 = 4 -> middle, 1<<3 = 8 ->
     * right. The engine enum is LEFT=1 / RIGHT=2 / MIDDLE=4; this performs one
     * semantic mapping here.
     *
     * X11 平台用 (1u << button_number) 存掩码，button 1/2/3 = 左/中/右：
     *   1<<1 = 2 → 左键，1<<2 = 4 → 中键，1<<3 = 8 → 右键。
     * 引擎枚举是 LEFT=1 / RIGHT=2 / MIDDLE=4，这里做一次语义映射。 */
    in->mouse.buttons = (uint8_t)((buttons & 2u  ? ZCSR_MOUSE_LEFT   : 0)
                                | (buttons & 8u  ? ZCSR_MOUSE_RIGHT  : 0)
                                | (buttons & 4u  ? ZCSR_MOUSE_MIDDLE : 0));

    if (have_down) {
        in->mouse.down_x = down_x;
        in->mouse.down_y = down_y;
        in->mouse.down_mods = zcsr_mods_from_x11(down_mods);
        in->mouse.have_down = true;
    } else {
        zcsr_mouse_clear_down(in);
    }

    in->mouse.wheel = zcsr_platform_x11_take_wheel(window);
    (void)rim;
}

/* ------------------------------------------------------------- hooks ---- */

unsigned zcsr_input_ext_backend_capabilities(void) {
    return ZCSR_TEXT_INPUT_PHYSICAL | ZCSR_TEXT_INPUT_IME_COMMIT;
}

void zcsr_input_ext_backend_shutdown(zcsr_input_ext* in) {
    (void)in;
}

void zcsr_input_ext_backend_pump_text(zcsr_input_ext* in, zcsr_surface* window) {
    /* X11 produces text through XIM/XIC while pumping the platform event
     * queue. Move it into the same UTF-8 queue used by Win32/Android/Cocoa. */
    if (!in || !window) return;
    char text[64];
    size_t text_n;
    while ((text_n = zcsr_platform_x11_take_text(window, text, sizeof text)) > 0u) {
        zcsr_input_text_push_utf8(in, text, text_n);
    }
}

void zcsr_input_ext_backend_publish_touch(zcsr_input_ext* in) {
    (void)in;
}

zcsr_touch_state zcsr_input_ext_backend_touch(const zcsr_input_ext* in) {
    (void)in;
    return (zcsr_touch_state){ 0 };
}

#endif /* __linux__ && ZCSR_LINUX_BACKEND_X11 */

#if !(ZCSR_PLATFORM_IS_LINUX && defined(ZCSR_LINUX_BACKEND_X11))
/* Keep the translation unit non-empty on non-X11 targets; MSVC C4206 is an
 * error under /WX when the guarded body is compiled out. */
typedef int zcsr_inputext_x11_unused_tu_;
#endif
