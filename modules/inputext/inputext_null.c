#include "zcsr/platform_predicates.h"
/* inputext_null.c — fallback backend for targets with no native inputext
 * backend selected (unknown platform, or Linux built without X11/Wayland).
 *
 * Every entry point is an honest no-op or zero state; registration/state
 * handling in inputext.c remains available. Compiles only when no other
 * backend TU provides the entry points.
 */
#if !ZCSR_PLATFORM_IS_WINDOWS && !ZCSR_PLATFORM_IS_ANDROID && !ZCSR_PLATFORM_IS_MACOS && \
    (!ZCSR_PLATFORM_IS_LINUX || (!defined(ZCSR_LINUX_BACKEND_X11) && !defined(ZCSR_LINUX_BACKEND_WAYLAND)))

#include "inputext_internal.h"

void zcsr_scan_gamepads(zcsr_input_ext* in) { (void)in; }
void zcsr_close_gamepads(zcsr_input_ext* in) { (void)in; }
void zcsr_select_mouse_events(zcsr_input_ext* in, zcsr_surface* window) { (void)in; (void)window; }
void zcsr_pump_gamepads(zcsr_input_ext* in) { (void)in; }
void zcsr_pump_mouse(zcsr_input_ext* in, zcsr_surface* window) {
    if (in) {
        in->mouse.dx = 0;
        in->mouse.dy = 0;
        in->mouse.wheel = 0;
    }
    (void)window;
}

/* ------------------------------------------------------------- hooks ---- */

unsigned zcsr_input_ext_backend_capabilities(void) {
    return ZCSR_TEXT_INPUT_PHYSICAL;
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

#endif /* null / headless backend */

#if ZCSR_PLATFORM_IS_WINDOWS || ZCSR_PLATFORM_IS_ANDROID || ZCSR_PLATFORM_IS_MACOS || \
    (ZCSR_PLATFORM_IS_LINUX && (defined(ZCSR_LINUX_BACKEND_X11) || defined(ZCSR_LINUX_BACKEND_WAYLAND)))
/* Keep the translation unit non-empty on targets where a real backend is
 * compiled; MSVC C4206 is an error under /WX when the guarded body drops out. */
typedef int zcsr_inputext_null_unused_tu_;
#endif
