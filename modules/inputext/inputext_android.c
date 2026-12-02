#include "zcsr/platform_predicates.h"
/* inputext_android.c — Android inputext backend: AInputEvent + JNI KeyEvent.
 *
 * Compiles only on Android. The portable state and queues live in inputext.c;
 * this TU owns the NativeActivity event source, JNI bridge and single-primary
 * touch state.
 */
#if ZCSR_PLATFORM_IS_ANDROID

#include "zcsr/input_ext_android.h"
#include "inputext_internal.h"

#include <android/input.h>
#include <android/native_activity.h>
#include <jni.h>
#include <math.h>

#ifndef AMETA_CTRL_ON
#define AMETA_CTRL_ON 0x00001000
#endif
#ifndef AMETA_ALT_ON
#define AMETA_ALT_ON 0x00000002
#endif

static JNIEnv* zcsr_android_attach_env(zcsr_input_ext* in, bool* attached) {
    JavaVM* vm;
    JNIEnv* env = NULL;
    if (attached) *attached = false;
    if (!in || !in->java_vm) return NULL;
    vm = (JavaVM*)in->java_vm;
    if ((*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) return NULL;
        if (attached) *attached = true;
    }
    return env;
}

static void zcsr_android_release_jni(zcsr_input_ext* in) {
    bool attached = false;
    JNIEnv* env;
    if (!in || !in->java_vm) return;
    env = zcsr_android_attach_env(in, &attached);
    if (env && in->key_event_class) {
        (*env)->DeleteGlobalRef(env, (jobject)in->key_event_class);
    }
    if (attached && in->java_vm) {
        JavaVM* vm = (JavaVM*)in->java_vm;
        (*vm)->DetachCurrentThread(vm);
    }
    in->java_vm = NULL;
    in->key_event_class = NULL;
    in->key_event_ctor = NULL;
    in->key_event_unicode = NULL;
}

void zcsr_input_ext_android_bind_activity(
    zcsr_input_ext* in, ANativeActivity* activity) {
    JNIEnv* env;
    jclass local_class;
    bool attached = false;
    JavaVM* vm;
    if (!in || !activity || !activity->vm) return;
    zcsr_android_release_jni(in);

    /* android_main runs on the native_app_glue thread, not the Activity UI
     * thread. activity->env belongs to the UI thread and must never be used
     * here; attach the native thread and let JNI resolve KeyEvent there. */
    vm = activity->vm;
    in->java_vm = vm;
    env = zcsr_android_attach_env(in, &attached);
    if (!env) {
        in->java_vm = NULL;
        return;
    }
    local_class = (*env)->FindClass(env, "android/view/KeyEvent");
    if (!local_class) {
        (*env)->ExceptionClear(env);
        if (attached) (*vm)->DetachCurrentThread(vm);
        in->java_vm = NULL;
        return;
    }
    in->key_event_class = (*env)->NewGlobalRef(env, local_class);
    (*env)->DeleteLocalRef(env, local_class);
    if (!in->key_event_class) {
        if (attached) (*vm)->DetachCurrentThread(vm);
        in->java_vm = NULL;
        return;
    }
    in->key_event_ctor = (void*)(*env)->GetMethodID(
        env, (jclass)in->key_event_class, "<init>", "(II)V");
    in->key_event_unicode = (void*)(*env)->GetMethodID(
        env, (jclass)in->key_event_class, "getUnicodeChar", "(I)I");
    if (!in->key_event_ctor || !in->key_event_unicode) {
        (*env)->ExceptionClear(env);
        zcsr_android_release_jni(in);
    }
    if (attached) (*vm)->DetachCurrentThread(vm);
}

/* Real keymap-aware Unicode conversion: android.view.KeyEvent uses the
 * framework's active keymap, unlike a hand-written US ASCII table. This is the
 * only text source available to a NativeActivity physical keyboard. */
static uint32_t zcsr_android_key_unicode(
    zcsr_input_ext* in, int32_t keycode, int32_t meta, int32_t action) {
    bool attached = false;
    JNIEnv* env;
    jobject event;
    jint cp;
    if (!in || !in->java_vm || !in->key_event_class ||
        !in->key_event_ctor || !in->key_event_unicode) return 0u;
    env = zcsr_android_attach_env(in, &attached);
    if (!env) return 0u;
    event = (*env)->NewObject(
        env, (jclass)in->key_event_class, (jmethodID)in->key_event_ctor,
        action, keycode);
    if (!event) {
        (*env)->ExceptionClear(env);
        if (attached && in->java_vm) {
            JavaVM* vm = (JavaVM*)in->java_vm;
            (*vm)->DetachCurrentThread(vm);
        }
        return 0u;
    }
    cp = (*env)->CallIntMethod(
        env, event, (jmethodID)in->key_event_unicode, meta);
    (*env)->DeleteLocalRef(env, event);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        cp = 0;
    }
    if (attached && in->java_vm) {
        JavaVM* vm = (JavaVM*)in->java_vm;
        (*vm)->DetachCurrentThread(vm);
    }
    return cp > 0 ? (uint32_t)cp : 0u;
}

void zcsr_scan_gamepads(zcsr_input_ext* in) {
    int i;
    if (!in) return;
    in->touch_pointer_id = -1;
    for (i = 0; i < ZCSR_PAD_MAX; ++i) {
        in->pad_device_id[i] = -1;
        in->pads[i] = (zcsr_pad_state){ 0 };
    }
}

void zcsr_close_gamepads(zcsr_input_ext* in) {
    int i;
    if (!in) return;
    for (i = 0; i < ZCSR_PAD_MAX; ++i) {
        in->pad_device_id[i] = -1;
        in->pads[i] = (zcsr_pad_state){ 0 };
    }
}

void zcsr_select_mouse_events(zcsr_input_ext* in, zcsr_surface* window) { (void)in; (void)window; }

void zcsr_pump_mouse(zcsr_input_ext* in, zcsr_surface* window) {
    (void)window;
    if (!in) return;
    in->mouse.dx = 0;
    in->mouse.dy = 0;
    in->mouse.wheel = 0;
}

void zcsr_pump_gamepads(zcsr_input_ext* in) { (void)in; }

static int zcsr_android_pad_slot(zcsr_input_ext* in, int32_t device_id) {
    int i, free_slot = -1;
    for (i = 0; i < ZCSR_PAD_MAX; ++i) {
        if (in->pad_device_id[i] == device_id) return i;
        if (free_slot < 0 && in->pad_device_id[i] < 0) free_slot = i;
    }
    if (free_slot < 0) return -1;
    in->pad_device_id[free_slot] = device_id;
    in->pads[free_slot].connected = true;
    return free_slot;
}

static void zcsr_android_set_button(zcsr_pad_state* pad, zcsr_pad_button button, int down) {
    uint16_t bit;
    if (!pad || button < 0 || button >= ZCSR_PAD_BUTTON_COUNT) return;
    bit = (uint16_t)(1u << (unsigned)button);
    if (down) pad->buttons = (uint16_t)(pad->buttons | bit);
    else pad->buttons = (uint16_t)(pad->buttons & (uint16_t)~bit);
}

static float zcsr_android_clamp_axis(float v, float lo, float hi) {
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    return v;
}

int32_t zcsr_input_ext_android_event(
    zcsr_input_ext* in, AInputEvent* event) {
    int32_t type;
    int32_t source;
    if (!in || !event) return 0;
    type = AInputEvent_getType(event);
    source = AInputEvent_getSource(event);

    if (type == AINPUT_EVENT_TYPE_KEY) {
        int32_t device_id, keycode, action, slot;
        zcsr_pad_button button;
        action = AKeyEvent_getAction(event);
        if ((source & (AINPUT_SOURCE_GAMEPAD | AINPUT_SOURCE_JOYSTICK |
                       AINPUT_SOURCE_DPAD)) == 0) {
            /* Text producer for a physical keyboard. NativeActivity does not
             * expose a soft-keyboard InputConnection; that remains an explicit
             * Android limitation, not a silent no-op. */
            if (action == AKEY_EVENT_ACTION_DOWN &&
                (AKeyEvent_getMetaState(event) &
                 (AMETA_CTRL_ON | AMETA_ALT_ON)) == 0) {
                int32_t meta = AKeyEvent_getMetaState(event);
                uint32_t cp = zcsr_android_key_unicode(
                    in, AKeyEvent_getKeyCode(event), meta, action);
                if (cp != 0u) {
                    zcsr_input_text_push_codepoint(in, cp);
                    return 1;
                }
            }
            return 0;
        }
        device_id = AInputEvent_getDeviceId(event);
        slot = zcsr_android_pad_slot(in, device_id);
        if (slot < 0) return 0;
        keycode = AKeyEvent_getKeyCode(event);
        switch (keycode) {
        case AKEYCODE_BUTTON_A:      button = ZCSR_PAD_A; break;
        case AKEYCODE_BUTTON_B:      button = ZCSR_PAD_B; break;
        case AKEYCODE_BUTTON_X:      button = ZCSR_PAD_X; break;
        case AKEYCODE_BUTTON_Y:      button = ZCSR_PAD_Y; break;
        case AKEYCODE_BUTTON_L1:     button = ZCSR_PAD_LB; break;
        case AKEYCODE_BUTTON_R1:     button = ZCSR_PAD_RB; break;
        case AKEYCODE_BUTTON_SELECT: button = ZCSR_PAD_BACK; break;
        case AKEYCODE_BUTTON_START:  button = ZCSR_PAD_START; break;
        case AKEYCODE_BUTTON_THUMBL: button = ZCSR_PAD_LSTICK; break;
        case AKEYCODE_BUTTON_THUMBR: button = ZCSR_PAD_RSTICK; break;
        case AKEYCODE_DPAD_UP:       button = ZCSR_PAD_DUP; break;
        case AKEYCODE_DPAD_DOWN:     button = ZCSR_PAD_DDOWN; break;
        case AKEYCODE_DPAD_LEFT:     button = ZCSR_PAD_DLEFT; break;
        case AKEYCODE_DPAD_RIGHT:    button = ZCSR_PAD_DRIGHT; break;
        default: return 0;
        }
        zcsr_android_set_button(&in->pads[slot], button, action == AKEY_EVENT_ACTION_DOWN);
        return 1;
    }

    if (type == AINPUT_EVENT_TYPE_MOTION) {
        if ((source & AINPUT_SOURCE_TOUCHSCREEN) != 0) {
            int32_t action_full = AMotionEvent_getAction(event);
            int32_t action = action_full & AMOTION_EVENT_ACTION_MASK;
            int32_t ptr_index = (action_full & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                                >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
            switch (action) {
            case AMOTION_EVENT_ACTION_DOWN:
                in->touch_pointer_id = AMotionEvent_getPointerId(event, 0);
                in->touch_pending.x = AMotionEvent_getX(event, 0);
                in->touch_pending.y = AMotionEvent_getY(event, 0);
                in->touch_pending.active = true;
                in->touch_pending.pressed = true;
                break;
            case AMOTION_EVENT_ACTION_MOVE: {
                size_t count = AMotionEvent_getPointerCount(event);
                size_t i;
                for (i = 0; i < count; ++i) {
                    if (AMotionEvent_getPointerId(event, (int32_t)i) == in->touch_pointer_id) {
                        float nx = AMotionEvent_getX(event, (int32_t)i);
                        float ny = AMotionEvent_getY(event, (int32_t)i);
                        in->touch_pending.dx += nx - in->touch_pending.x;
                        in->touch_pending.dy += ny - in->touch_pending.y;
                        in->touch_pending.x = nx;
                        in->touch_pending.y = ny;
                        break;
                    }
                }
                break;
            }
            case AMOTION_EVENT_ACTION_POINTER_DOWN:
                break;
            case AMOTION_EVENT_ACTION_POINTER_UP:
                if (AMotionEvent_getPointerId(event, ptr_index) == in->touch_pointer_id) {
                    in->touch_pending.released = true;
                    in->touch_pending.active = false;
                    in->touch_pointer_id = -1;
                }
                break;
            case AMOTION_EVENT_ACTION_UP:
            case AMOTION_EVENT_ACTION_CANCEL:
                in->touch_pending.released = true;
                in->touch_pending.active = false;
                in->touch_pointer_id = -1;
                break;
            default:
                return 0;
            }
            return 1;
        }
        if ((source & (AINPUT_SOURCE_GAMEPAD | AINPUT_SOURCE_JOYSTICK)) != 0) {
            int32_t device_id = AInputEvent_getDeviceId(event);
            int slot = zcsr_android_pad_slot(in, device_id);
            zcsr_pad_state* pad;
            float lx, ly, rx, ry, lt, rt;
            if (slot < 0) return 0;
            pad = &in->pads[slot];
            lx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
            ly = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
            rx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0);
            ry = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0);
            lt = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0);
            rt = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0);
            /* Trigger fallback: some devices report triggers on Z/RZ. */
            if (lt <= 0.0f && rx > 0.0f) { lt = rx; rx = 0.0f; }
            if (rt <= 0.0f && ry > 0.0f) { rt = ry; ry = 0.0f; }
            if (fabsf(lx) < 0.15f) lx = 0.0f;
            if (fabsf(ly) < 0.15f) ly = 0.0f;
            if (fabsf(rx) < 0.15f) rx = 0.0f;
            if (fabsf(ry) < 0.15f) ry = 0.0f;
            pad->lx = zcsr_android_clamp_axis(lx, -1.0f, 1.0f);
            pad->ly = zcsr_android_clamp_axis(-ly, -1.0f, 1.0f);
            pad->rx = zcsr_android_clamp_axis(rx, -1.0f, 1.0f);
            pad->ry = zcsr_android_clamp_axis(-ry, -1.0f, 1.0f);
            pad->lt = zcsr_android_clamp_axis(lt, 0.0f, 1.0f);
            pad->rt = zcsr_android_clamp_axis(rt, 0.0f, 1.0f);
            return 1;
        }
        return 0;
    }
    return 0;
}

void zcsr_input_ext_android_reset(zcsr_input_ext* in) {
    int i;
    if (!in) return;
    in->touch_pending.active = false;
    in->touch_pending.pressed = false;
    in->touch_pending.released = true;
    in->touch_pointer_id = -1;
    for (i = 0; i < ZCSR_PAD_MAX; ++i) {
        in->pads[i].buttons = 0;
        in->pads[i].lx = in->pads[i].ly = in->pads[i].rx = in->pads[i].ry = 0.0f;
        in->pads[i].lt = in->pads[i].rt = 0.0f;
    }
}

/* ------------------------------------------------------------- hooks ---- */

unsigned zcsr_input_ext_backend_capabilities(void) {
    return ZCSR_TEXT_INPUT_PHYSICAL;
}

void zcsr_input_ext_backend_shutdown(zcsr_input_ext* in) {
    zcsr_android_release_jni(in);
}

void zcsr_input_ext_backend_pump_text(zcsr_input_ext* in, zcsr_surface* window) {
    (void)in; (void)window;
}

void zcsr_input_ext_backend_publish_touch(zcsr_input_ext* in) {
    if (!in) return;
    in->touch = in->touch_pending;
    in->touch_pending.pressed = false;
    in->touch_pending.released = false;
    in->touch_pending.dx = 0.0f;
    in->touch_pending.dy = 0.0f;
}

zcsr_touch_state zcsr_input_ext_backend_touch(const zcsr_input_ext* in) {
    return in ? in->touch : (zcsr_touch_state){ 0 };
}

#endif /* __ANDROID__ */

#if !ZCSR_PLATFORM_IS_ANDROID
/* Keep the translation unit non-empty off Android; MSVC C4206 is an error
 * under /WX when the guarded body is compiled out. */
typedef int zcsr_inputext_android_unused_tu_;
#endif
