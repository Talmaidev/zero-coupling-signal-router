#include "zcsr/platform_predicates.h"
/* audiomix_win32.c — Windows WASAPI output backend with waveOut fallback.
 *
 * WASAPI (event-driven, shared mode) is the primary path; when Activate
 * fails the backend falls back to waveOut, skipping virtual drivers such as
 * FxSound. Device-arrival/removal arrives through an IMMNotificationClient
 * registered on a fixed pool slot; callbacks only publish pending flags and
 * the mixer worker owns every stream rebuild. This TU compiles to an empty
 * translation unit off Windows (kept non-empty below).
 */
#if ZCSR_PLATFORM_IS_WINDOWS

#include <stdio.h>
#include <string.h>

#include "zcsr/diagnostics.h"
#include "audiomix_internal.h"

DEFINE_GUID(CLSID_MMDeviceEnumerator, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);
DEFINE_GUID(IID_IMMDeviceEnumerator, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
DEFINE_GUID(IID_IAudioClient, 0x1CB9AD4C, 0xDBFA, 0x4C32, 0xB1, 0x78, 0x2A, 0x69, 0x72, 0x6B, 0x5C, 0x3F);
DEFINE_GUID(IID_IAudioRenderClient, 0xF294ACFC, 0x3146, 0x4483, 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2);
DEFINE_GUID(IID_IMMNotificationClient, 0x7991EEC9, 0x7E89, 0x4D85, 0x83, 0x90, 0x6C, 0x70, 0x3C, 0xEC, 0x60, 0xC0);

/* === Windows IMMNotificationClient === */

enum {
    ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP = 512
};

typedef struct zcsr_mix_notification_client {
    /* COM interface must be the first member. */
    IMMNotificationClient iface;

    /* ULONG-compatible storage for COM AddRef/Release. */
    atomic_ulong ref_count;

    /* Read by notification threads; cleared during backend teardown. */
    _Atomic(zcsr_mixer*) owner;

    /* Protects endpoint_id and endpoint_id_valid. */
    atomic_flag endpoint_id_lock;
    WCHAR endpoint_id[ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP];
    bool endpoint_id_valid;

    /* Prevents mixer destruction while a callback already in progress runs. */
    atomic_uint callbacks_active;

    /* Fixed-pool slot index; immutable while allocated. */
    size_t pool_index;
} zcsr_mix_notification_client;

static zcsr_mix_notification_client
    g_zcsr_mix_notification_pool[ZCSR_MIX_POOL] = {
        { .endpoint_id_lock = ATOMIC_FLAG_INIT }
    };

static atomic_bool
    g_zcsr_mix_notification_pool_used[ZCSR_MIX_POOL] = {
        false
    };

static zcsr_mix_notification_client* zcsr_mix_notification_from_iface(IMMNotificationClient* iface) {
    if (!iface) return NULL;
    return (zcsr_mix_notification_client*)iface;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_query_interface(
    IMMNotificationClient* This,
    REFIID riid,
    void** ppvObject);
static ULONG STDMETHODCALLTYPE zcsr_mix_notification_add_ref(IMMNotificationClient* This);
static ULONG STDMETHODCALLTYPE zcsr_mix_notification_release(IMMNotificationClient* This);
static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_state_changed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId,
    DWORD dwNewState);
static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_added(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId);
static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_removed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId);
static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_default_device_changed(
    IMMNotificationClient* This,
    EDataFlow flow,
    ERole role,
    LPCWSTR pwstrDefaultDeviceId);
static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_property_value_changed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId,
    const PROPERTYKEY key);

static IMMNotificationClientVtbl g_zcsr_mix_notification_vtbl = {
    zcsr_mix_notification_query_interface,
    zcsr_mix_notification_add_ref,
    zcsr_mix_notification_release,
    zcsr_mix_notification_on_device_state_changed,
    zcsr_mix_notification_on_device_added,
    zcsr_mix_notification_on_device_removed,
    zcsr_mix_notification_on_default_device_changed,
    zcsr_mix_notification_on_property_value_changed
};

/* ---------- Pool allocation and reference counting ---------- */

static zcsr_mix_notification_client* zcsr_mix_notification_create(zcsr_mixer* owner) {
    if (!owner) return NULL;

    for (size_t i = 0; i < ZCSR_MIX_POOL; ++i) {
        bool expected = false;

        if (!atomic_compare_exchange_strong_explicit(
                &g_zcsr_mix_notification_pool_used[i],
                &expected,
                true,
                memory_order_acq_rel,
                memory_order_acquire)) {
            continue;
        }

        zcsr_mix_notification_client* client =
            &g_zcsr_mix_notification_pool[i];

        client->iface.lpVtbl = &g_zcsr_mix_notification_vtbl;
        atomic_init(&client->ref_count, 1UL);
        atomic_init(&client->owner, owner);
        atomic_init(&client->callbacks_active, 0U);

        atomic_flag_clear_explicit(
            &client->endpoint_id_lock, memory_order_release);

        client->endpoint_id[0] = L'\0';
        client->endpoint_id_valid = false;
        client->pool_index = i;

        return client;
    }

    return NULL;
}

static ULONG STDMETHODCALLTYPE zcsr_mix_notification_add_ref(IMMNotificationClient* This) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);
    unsigned long current;

    if (!client) return 0UL;

    current = atomic_load_explicit(
        &client->ref_count, memory_order_relaxed);

    for (;;) {
        if (current == 0UL) return 0UL;
        if (current == ULONG_MAX) return (ULONG)current;

        if (atomic_compare_exchange_weak_explicit(
                &client->ref_count,
                &current,
                current + 1UL,
                memory_order_relaxed,
                memory_order_relaxed)) {
            return (ULONG)(current + 1UL);
        }
    }
}

static ULONG STDMETHODCALLTYPE zcsr_mix_notification_release(IMMNotificationClient* This) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);
    unsigned long current;
    unsigned long next;

    if (!client) return 0UL;

    current = atomic_load_explicit(
        &client->ref_count, memory_order_acquire);

    for (;;) {
        if (current == 0UL) return 0UL;

        next = current - 1UL;

        if (atomic_compare_exchange_weak_explicit(
                &client->ref_count,
                &current,
                next,
                memory_order_acq_rel,
                memory_order_acquire)) {
            break;
        }
    }

    if (next != 0UL) return (ULONG)next;

    /*
     * Final reference: this slot can only reach zero after successful
     * unregistration or failed registration cleanup.
     */
    atomic_store_explicit(&client->owner, NULL, memory_order_release);
    client->endpoint_id_valid = false;
    client->endpoint_id[0] = L'\0';

    /*
     * Publish the vacant slot only after all object fields above have
     * been finalized. Do not touch client after releasing the slot.
     */
    atomic_store_explicit(
        &g_zcsr_mix_notification_pool_used[client->pool_index],
        false,
        memory_order_release);

    return 0UL;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_query_interface(
    IMMNotificationClient* This,
    REFIID riid,
    void** ppvObject) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);

    if (!ppvObject) return E_POINTER;
    *ppvObject = NULL;

    if (!client || !riid) return E_POINTER;

    if (IsEqualIID(riid, &IID_IUnknown) ||
        IsEqualIID(riid, &IID_IMMNotificationClient)) {
        *ppvObject = &client->iface;
        (void)zcsr_mix_notification_add_ref(&client->iface);
        return S_OK;
    }

    return E_NOINTERFACE;
}

/* ---------- Callback lifetime and endpoint-ID cache ---------- */

static zcsr_mixer* zcsr_mix_notification_callback_begin(
    zcsr_mix_notification_client* client) {
    if (!client) return NULL;

    atomic_fetch_add_explicit(
        &client->callbacks_active, 1U, memory_order_acq_rel);

    return atomic_load_explicit(
        &client->owner, memory_order_acquire);
}

static void zcsr_mix_notification_callback_end(
    zcsr_mix_notification_client* client) {
    if (!client) return;

    atomic_fetch_sub_explicit(
        &client->callbacks_active, 1U, memory_order_release);
}

static void zcsr_mix_notification_wait_callbacks(
    zcsr_mix_notification_client* client) {
    if (!client) return;

    while (atomic_load_explicit(
                &client->callbacks_active, memory_order_acquire) != 0U) {
        /* Teardown path only; callbacks themselves never wait here. */
        Sleep(0);
    }
}

/*
 * Writer: mixer worker only.
 * It may yield while waiting for the short reader critical section.
 *
 * Policy:
 *   id == NULL       -> invalid cache, empty string
 *   length <= 511    -> complete valid ID
 *   length > 511     -> truncate to 511, but mark invalid
 */
static void zcsr_mix_notification_update_endpoint_id(
    zcsr_mix_notification_client* client,
    LPCWSTR id) {
    size_t length = 0U;
    size_t copy_length = 0U;

    if (!client) return;

    while (atomic_flag_test_and_set_explicit(
                &client->endpoint_id_lock, memory_order_acquire)) {
        Sleep(0);
    }

    if (!id) {
        client->endpoint_id[0] = L'\0';
        client->endpoint_id_valid = false;
        atomic_flag_clear_explicit(
            &client->endpoint_id_lock, memory_order_release);
        return;
    }

    length = wcslen(id);
    copy_length = length;

    if (copy_length >= ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP) {
        copy_length = ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP - 1U;
    }

    wmemcpy(client->endpoint_id, id, copy_length);
    client->endpoint_id[copy_length] = L'\0';

    client->endpoint_id_valid =
        (length < ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP);

    atomic_flag_clear_explicit(
        &client->endpoint_id_lock, memory_order_release);
}

/*
 * Reader: COM notification thread.
 * This is strictly trylock: if another thread owns the lock, return false
 * immediately and let the caller publish CHANGED conservatively.
 */
static bool zcsr_mix_notification_read_endpoint_id(
    zcsr_mix_notification_client* client,
    WCHAR out_id[ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP],
    bool* out_valid) {
    if (!client || !out_id || !out_valid) return false;

    out_id[0] = L'\0';
    *out_valid = false;

    if (atomic_flag_test_and_set_explicit(
            &client->endpoint_id_lock, memory_order_acquire)) {
        return false;
    }

    *out_valid = client->endpoint_id_valid;

    if (*out_valid) {
        wmemcpy(
            out_id,
            client->endpoint_id,
            ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP);
    } else {
        out_id[0] = L'\0';
    }

    atomic_flag_clear_explicit(
        &client->endpoint_id_lock, memory_order_release);

    return true;
}

static bool zcsr_mix_notification_endpoint_matches(
    zcsr_mix_notification_client* client,
    LPCWSTR device_id,
    bool* out_cache_valid) {
    WCHAR cached_id[ZCSR_MIX_NOTIFICATION_ENDPOINT_CAP];
    bool cache_valid = false;
    bool lock_acquired;

    if (out_cache_valid) *out_cache_valid = false;
    if (!client || !device_id) return false;

    lock_acquired = zcsr_mix_notification_read_endpoint_id(
        client, cached_id, &cache_valid);

    if (!lock_acquired || !cache_valid) {
        return false;
    }

    if (out_cache_valid) *out_cache_valid = true;

    /* Endpoint IDs are compared as complete, case-insensitive strings. */
    return _wcsicmp(cached_id, device_id) == 0;
}

/* ---------- Registration and unregistration ---------- */

static bool zcsr_mix_notification_register(
    zcsr_mixer* owner,
    IMMDeviceEnumerator* enumerator) {
    HRESULT hr;
    zcsr_mix_notification_client* client;

    if (!owner || !enumerator) return false;
    if (owner->backend.device_notification_client) return true;

    client = zcsr_mix_notification_create(owner);
    if (!client) return false;

    /*
     * Initial ref_count == 1 is the creator reference.
     *
     * RegisterEndpointNotificationCallback does not AddRef this object.
     * Keep the creator reference across Register so that even an immediate
     * callback cannot observe freed storage.
     */
    hr = enumerator->lpVtbl->RegisterEndpointNotificationCallback(
        enumerator, &client->iface);

    if (FAILED(hr)) {
        atomic_store_explicit(
            &client->owner, NULL, memory_order_release);
        zcsr_mix_notification_wait_callbacks(client);
        (void)client->iface.lpVtbl->Release(&client->iface);
        return false;
    }

    /*
     * The registration reference is distinct from the creator reference.
     * It is released only after UnregisterEndpointNotificationCallback
     * succeeds.
     */
    (void)client->iface.lpVtbl->AddRef(&client->iface);
    owner->backend.device_notification_client = &client->iface;

    return true;
}

/*
 * Returns true for successful/no-op cleanup.
 *
 * If unregister fails, do NOT release the registration reference:
 * pin the static-pool slot, null the owner, and release only the creator
 * reference. This deliberately trades one permanently occupied fixed-pool
 * slot for avoiding use-after-free if the COM system keeps the callback.
 */
static bool zcsr_mix_notification_unregister(
    zcsr_mixer* owner,
    IMMDeviceEnumerator* enumerator) {
    IMMNotificationClient* iface;
    zcsr_mix_notification_client* client;
    HRESULT hr = E_FAIL;
    bool unregistered = false;

    if (!owner || !owner->backend.device_notification_client) return true;

    iface = owner->backend.device_notification_client;
    client = zcsr_mix_notification_from_iface(iface);

    if (!client) {
        owner->backend.device_notification_client = NULL;
        return false;
    }

    if (enumerator) {
        hr = enumerator->lpVtbl->UnregisterEndpointNotificationCallback(
            enumerator, iface);
        unregistered = SUCCEEDED(hr);
    }

    /*
     * From here on, callbacks must see owner == NULL.
     * Wait for callbacks already in progress before the mixer may be reset.
     */
    atomic_store_explicit(
        &client->owner, NULL, memory_order_release);

    owner->backend.device_notification_client = NULL;

    zcsr_mix_notification_wait_callbacks(client);

    if (unregistered) {
        /* Drop the registered-lifetime reference, then creator reference. */
        (void)iface->lpVtbl->Release(iface);
        (void)iface->lpVtbl->Release(iface);
        return true;
    }

    /*
     * Failed/unavailable unregistration: leave the registration reference
     * pinned. The owner's pointer is cleared and future callbacks will
     * return without touching the mixer.
     */
    (void)iface->lpVtbl->Release(iface);
    return false;
}

/* ---------- IMMNotificationClient methods ---------- */

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_state_changed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId,
    DWORD dwNewState) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);
    zcsr_mixer* owner;
    bool cache_valid = false;
    bool matches;

    if (!client) return E_POINTER;

    owner = zcsr_mix_notification_callback_begin(client);
    if (!owner) {
        zcsr_mix_notification_callback_end(client);
        return S_OK;
    }

    if (!pwstrDeviceId) {
        /* Unknown identity: don't assert that the current device was lost. */
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
        zcsr_mix_notification_callback_end(client);
        return S_OK;
    }

    matches = zcsr_mix_notification_endpoint_matches(
        client, pwstrDeviceId, &cache_valid);

    if (!cache_valid) {
        /* Invalid/contended cache: conservative rebuild request. */
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
    } else if (matches && dwNewState != DEVICE_STATE_ACTIVE) {
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_LOST);
    } else if (matches && dwNewState == DEVICE_STATE_ACTIVE) {
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
    }

    zcsr_mix_notification_callback_end(client);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_added(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId) {
    (void)This;
    (void)pwstrDeviceId;

    /*
     * M3 decision: no CHANGED for every added endpoint.
     * Unopened-backend retry remains the responsibility of block 9.
     */
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_device_removed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);
    zcsr_mixer* owner;
    bool cache_valid = false;
    bool matches;

    if (!client) return E_POINTER;

    owner = zcsr_mix_notification_callback_begin(client);
    if (!owner) {
        zcsr_mix_notification_callback_end(client);
        return S_OK;
    }

    if (!pwstrDeviceId) {
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
        zcsr_mix_notification_callback_end(client);
        return S_OK;
    }

    matches = zcsr_mix_notification_endpoint_matches(
        client, pwstrDeviceId, &cache_valid);

    if (!cache_valid) {
        /*
         * M4: GetId failure, truncation, or failed trylock means identity
         * cannot be trusted; publish CHANGED instead of asserting LOST.
         */
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
    } else if (matches) {
        zcsr_mix_device_set_pending(
            owner, ZCSR_MIX_DEVICE_PENDING_LOST);
    }

    /* A valid cached ID that differs from the removed ID is ignored. */
    zcsr_mix_notification_callback_end(client);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_default_device_changed(
    IMMNotificationClient* This,
    EDataFlow flow,
    ERole role,
    LPCWSTR pwstrDefaultDeviceId) {
    zcsr_mix_notification_client* client =
        zcsr_mix_notification_from_iface(This);
    zcsr_mixer* owner;

    if (!client) return E_POINTER;

    owner = zcsr_mix_notification_callback_begin(client);
    if (!owner) {
        zcsr_mix_notification_callback_end(client);
        return S_OK;
    }

    /*
     * This backend opens eRender + eConsole. Ignore capture and other roles.
     * A NULL new default ID means no default endpoint is currently available.
     */
    if (flow == eRender && role == eConsole) {
        if (!pwstrDefaultDeviceId) {
            zcsr_mix_device_set_pending(
                owner, ZCSR_MIX_DEVICE_PENDING_LOST);
        } else {
            zcsr_mix_device_set_pending(
                owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
        }
    }

    zcsr_mix_notification_callback_end(client);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE zcsr_mix_notification_on_property_value_changed(
    IMMNotificationClient* This,
    LPCWSTR pwstrDeviceId,
    const PROPERTYKEY key) {
    (void)This;
    (void)pwstrDeviceId;
    (void)key;

    /* Property changes do not necessarily require rebuilding an audio stream. */
    return S_OK;
}

void zcsr_mix_backend_close(zcsr_mix_backend* b) {
    zcsr_mixer* owner;

    if (!b) return;

    /*
     * M1: preserve owner across the final structure reset. This is required
     * because a rebuild may close the backend and reopen it through the
     * core reopen hook.
     */
    owner = b->owner;

    /*
     * COM notification cleanup must happen before the enumerator is released.
     * On success: unregister, null owner, wait for in-flight callbacks,
     * release registration reference, then release creator reference.
     *
     * On failure: helper pins the registration reference and pool slot,
     * so an unexpectedly late notification cannot reference freed storage.
     */
    if (owner && owner->backend.device_notification_client) {
        (void)zcsr_mix_notification_unregister(owner, b->enumerator);
    }

    /* Existing backend teardown continues below. */
    if (b->opened && b->audio_client) {
        (void)b->audio_client->lpVtbl->Stop(b->audio_client);
    }

    if (b->render_client) {
        b->render_client->lpVtbl->Release(b->render_client);
        b->render_client = NULL;
    }

    if (b->audio_client) {
        b->audio_client->lpVtbl->Release(b->audio_client);
        b->audio_client = NULL;
    }

    if (b->enumerator) {
        b->enumerator->lpVtbl->Release(b->enumerator);
        b->enumerator = NULL;
    }

    if (b->event) {
        CloseHandle(b->event);
        b->event = NULL;
    }

    if (b->com_initialized) {
        CoUninitialize();
        b->com_initialized = false;
    }

    /* waveOut fallback cleanup */
    if (b->wave_out) {
        waveOutReset(b->wave_out);
        if (b->wave_hdr.lpData) {
            waveOutUnprepareHeader(b->wave_out, &b->wave_hdr, sizeof(WAVEHDR));
        }
        waveOutClose(b->wave_out);
        b->wave_out = NULL;
    }
    if (b->wave_event) {
        CloseHandle(b->wave_event);
        b->wave_event = NULL;
    }

    *b = (zcsr_mix_backend){ 0 };

    /* Keep ownership available for the next open/retry. */
    b->owner = owner;
}

void zcsr_mix_backend_open(zcsr_mix_backend* b) {
    HRESULT hr;
    HRESULT id_hr;
    IMMDevice* device = NULL;
    WAVEFORMATEX wfx = { 0 };
    zcsr_mixer* owner;
    LPWSTR endpoint_id = NULL;

    if (!b) return;

    /*
     * M1: backend_open resets resource fields but must preserve the
     * owning mixer so notification registration and cleanup can find it.
     */
    owner = b->owner;
    *b = (zcsr_mix_backend){ 0 };
    b->owner = owner;

    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        b->retry_after_tick = GetTickCount() + (DWORD)1000;
        return;
    }
    b->com_initialized = true;

    hr = CoCreateInstance(
        &CLSID_MMDeviceEnumerator,
        NULL,
        CLSCTX_ALL,
        &IID_IMMDeviceEnumerator,
        (void**)&b->enumerator
    );
    if (FAILED(hr) || !b->enumerator) goto fail;

    /*
     * M2: register as soon as the enumerator exists, before resolving the
     * current default endpoint. Registration is best-effort: if notification
     * registration fails, audio can still open and block 9 can recover from
     * write/open failures. Any later open failure follows the normal close
     * path and unregisters this callback.
     */
    if (owner) {
        (void)zcsr_mix_notification_register(owner, b->enumerator);
    }

    /* Prefer the endpoint selected on the settings page; fall back to the system
     * default if it is missing, to avoid silence after switching to the wrong
     * endpoint.
     * 优先使用设置页选择的端点；找不到再退回系统默认，避免切错后静音。 */
    if (owner && owner->output_device_id[0]) {
        WCHAR wid[ZCSR_MIX_DEVICE_ID_CAP * 2];
        if (MultiByteToWideChar(CP_UTF8, 0, owner->output_device_id, -1,
                                wid, (int)(sizeof(wid) / sizeof(wid[0]))) > 0) {
            hr = b->enumerator->lpVtbl->GetDevice(b->enumerator, wid, &device);
        }
    }
    if (!device) {
        hr = b->enumerator->lpVtbl->GetDefaultAudioEndpoint(
            b->enumerator,
            eRender,
            eConsole,
            &device
        );
    }
    if (FAILED(hr) || !device) goto fail;

    /*
     * Capture the endpoint ID now, but publish it to the notification
     * cache only after every backend initialization step succeeds.
     *
     * GetId's result is allocated by COM and must be freed with
     * CoTaskMemFree, including error/cleanup paths.
     */
    id_hr = device->lpVtbl->GetId(device, &endpoint_id);
    if (FAILED(id_hr) || !endpoint_id) {
        if (endpoint_id) {
            CoTaskMemFree(endpoint_id);
            endpoint_id = NULL;
        }
    }

    /* Use local IID to rule out global symbol conflict */
    static const GUID local_iid_iaudioclient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0x2A, 0x69, 0x72, 0x6B, 0x5C, 0x3F}};
    hr = device->lpVtbl->Activate(
        device,
        &local_iid_iaudioclient,
        CLSCTX_INPROC_SERVER,
        NULL,
        (void**)&b->audio_client
    );

    device->lpVtbl->Release(device);
    device = NULL;

    if (FAILED(hr) || !b->audio_client) {
        /* WASAPI Activate failed — fall back to waveOut (works around FxSound virtual driver) */
        zcsr_mix_backend_close(b);
        b->owner = owner;

        b->wave_event = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (!b->wave_event) goto fail;

        WAVEFORMATEX wfx2 = { 0 };
        wfx2.wFormatTag = WAVE_FORMAT_PCM;
        wfx2.nChannels = 2;
        wfx2.nSamplesPerSec = ZCSR_MIX_RATE;
        wfx2.wBitsPerSample = 16;
        wfx2.nBlockAlign = (WORD)(wfx2.nChannels * wfx2.wBitsPerSample / 8);
        wfx2.nAvgBytesPerSec = wfx2.nSamplesPerSec * wfx2.nBlockAlign;
        wfx2.cbSize = 0;

        /* Find a real physical device, skip virtual drivers like FxSound */
        UINT dev_count = waveOutGetNumDevs();
        UINT chosen_device = WAVE_MAPPER;
        for (UINT i = 0; i < dev_count; i++) {
            WAVEOUTCAPSA caps;
            memset(&caps, 0, sizeof(caps));
            if (waveOutGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                if (strstr(caps.szPname, "FxSound") == NULL &&
                    strstr(caps.szPname, "Virtual") == NULL) {
                    chosen_device = i;
                    break;
                }
            }
        }

        /* The waveOut fallback path also respects the endpoint selected on the
         * settings page: endpoint ID -> friendly name -> waveOut index.
         * waveOut 回退路径也要尊重设置页选的端点：端点 ID -> 友好名 -> waveOut 索引。 */
        if (owner && owner->output_device_id[0]) {
            WCHAR wid[ZCSR_MIX_DEVICE_ID_CAP * 2];
            IMMDevice* sel = NULL;
            IMMDeviceEnumerator* en2 = NULL;
            if (MultiByteToWideChar(CP_UTF8, 0, owner->output_device_id, -1,
                                    wid, (int)(sizeof(wid) / sizeof(wid[0]))) > 0 &&
                SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                           &IID_IMMDeviceEnumerator, (void**)&en2)) && en2) {
                (void)en2->lpVtbl->GetDevice(en2, wid, &sel);
                en2->lpVtbl->Release(en2);
            }
            if (sel) {
                IPropertyStore* ps = NULL;
                PROPERTYKEY fkey = {
                    { 0xa45c254e, 0xdf1c, 0x4efd,
                      { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
                if (SUCCEEDED(sel->lpVtbl->OpenPropertyStore(sel, STGM_READ, &ps)) && ps) {
                    PROPVARIANT pv;
                    PropVariantInit(&pv);
                    if (SUCCEEDED(ps->lpVtbl->GetValue(ps, &fkey, &pv)) &&
                        pv.vt == VT_LPWSTR && pv.pwszVal) {
                        int matched = 0;
                        for (UINT wi = 0; wi < dev_count; ++wi) {
                            WAVEOUTCAPSA wc;
                            WCHAR wname[MAXPNAMELEN];
                            memset(&wc, 0, sizeof(wc));
                            if (waveOutGetDevCapsA(wi, &wc, sizeof(wc)) == MMSYSERR_NOERROR &&
                                MultiByteToWideChar(CP_ACP, 0, wc.szPname, -1,
                                                    wname, MAXPNAMELEN) > 0 &&
                                (wcsstr(wname, pv.pwszVal) || wcsstr(pv.pwszVal, wname))) {
                                chosen_device = wi;
                                matched = 1;
                                ZCSR_LOG_INFO("audiomix", "waveout selected endpoint (%u)", wi);
                                break;
                            }
                        }
                        if (!matched)
                            ZCSR_LOG_INFO("audiomix",
                                          "waveout selected endpoint: no name match, fallback");
                    }
                    PropVariantClear(&pv);
                    ps->lpVtbl->Release(ps);
                }
                sel->lpVtbl->Release(sel);
            }
        }

        MMRESULT mr = waveOutOpen(&b->wave_out, chosen_device, &wfx2, (DWORD_PTR)b->wave_event, 0, CALLBACK_EVENT);
        if (mr != MMSYSERR_NOERROR || !b->wave_out) {
            /* Fall back to WAVE_MAPPER if physical device fails */
            if (chosen_device != WAVE_MAPPER) {
                mr = waveOutOpen(&b->wave_out, WAVE_MAPPER, &wfx2, (DWORD_PTR)b->wave_event, 0, CALLBACK_EVENT);
            }
            if (mr != MMSYSERR_NOERROR || !b->wave_out) {
                b->wave_out = NULL;
                goto fail;
            }
        }

        b->wave_buffer_frames = ZCSR_MIX_PERIOD_FRAMES * 4;

        b->use_waveout = true;
        b->opened = true;
        b->timeout_count = 0;
        b->retry_after_tick = 0;
        return;
    }

    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = ZCSR_MIX_RATE;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign =
        (WORD)(wfx.nChannels * wfx.wBitsPerSample / 8);
    wfx.nAvgBytesPerSec =
        wfx.nSamplesPerSec * wfx.nBlockAlign;
    wfx.cbSize = 0;

    hr = b->audio_client->lpVtbl->Initialize(
        b->audio_client,
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
        1000000,
        0,
        &wfx,
        NULL
    );
    if (FAILED(hr)) goto fail;

    b->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!b->event) goto fail;

    hr = b->audio_client->lpVtbl->SetEventHandle(
        b->audio_client,
        b->event
    );
    if (FAILED(hr)) goto fail;

    hr = b->audio_client->lpVtbl->GetBufferSize(
        b->audio_client,
        &b->buffer_frame_count
    );
    if (FAILED(hr) || b->buffer_frame_count == 0) goto fail;

    hr = b->audio_client->lpVtbl->GetService(
        b->audio_client,
        &IID_IAudioRenderClient,
        (void**)&b->render_client
    );
    if (FAILED(hr) || !b->render_client) goto fail;

    hr = b->audio_client->lpVtbl->Start(b->audio_client);
    if (FAILED(hr)) goto fail;

    ZCSR_LOG_INFO("audiomix", "backend opened endpoint '%s'",
                  (owner && owner->output_device_id[0]) ? owner->output_device_id
                                                        : "system-default");
    b->opened = true;
    b->timeout_count = 0;
    b->retry_after_tick = 0;

    /*
     * M4: cache only after backend startup succeeds.
     * A NULL endpoint_id invalidates the cache without failing audio open.
     * An overlong ID is truncated to 511 WCHAR and also marked invalid.
     */
    if (owner && owner->backend.device_notification_client) {
        zcsr_mix_notification_update_endpoint_id(
            zcsr_mix_notification_from_iface(
                owner->backend.device_notification_client),
            endpoint_id);
    }

    if (endpoint_id) {
        CoTaskMemFree(endpoint_id);
        endpoint_id = NULL;
    }

    return;

fail:
    if (endpoint_id) {
        CoTaskMemFree(endpoint_id);
        endpoint_id = NULL;
    }

    if (device) {
        device->lpVtbl->Release(device);
        device = NULL;
    }

    zcsr_mix_backend_close(b);

    /*
     * backend_close preserves owner; keep the existing backoff behavior.
     */
    b->retry_after_tick = GetTickCount() + (DWORD)1000;
}

void zcsr_mix_backend_write(
    zcsr_mix_backend* b,
    const int16_t* pcm,
    unsigned frames ) {
    unsigned done = 0U;

    if (!b || !pcm || frames == 0U) {
        zcsr_mix_sleep_period();
        return;
    }

    /*
     * Initial open failures used to call backend_open() directly from the
     * write path. Route that retry through the worker state machine too.
     *
     * CHANGED is used here because no preceding LOST event has necessarily
     * been published. If open later succeeds, the state machine reports
     * CHANGED rather than RECOVERED.
     */
    if (!b->opened) {
        DWORD now = GetTickCount();

        if ((LONG)(now - b->retry_after_tick) >= 0) {
            if (b->owner) {
                zcsr_mix_device_set_pending(
                    b->owner, ZCSR_MIX_DEVICE_PENDING_CHANGED);
                return;
            }
        }

        zcsr_mix_sleep_period();
        return;
    }

    /* waveOut fallback path */
    if (b->use_waveout) {
        unsigned bytes = frames * 2 * sizeof(int16_t);
        if (bytes > b->wave_buffer_frames * 2 * sizeof(int16_t)) {
            bytes = b->wave_buffer_frames * 2 * sizeof(int16_t);
        }
        memcpy(b->wave_buffer, pcm, bytes);

        memset(&b->wave_hdr, 0, sizeof(WAVEHDR));
        b->wave_hdr.lpData = (LPSTR)b->wave_buffer;
        b->wave_hdr.dwBufferLength = bytes;
        b->wave_hdr.dwFlags = 0;

        MMRESULT mr = waveOutPrepareHeader(b->wave_out, &b->wave_hdr, sizeof(WAVEHDR));
        if (mr != MMSYSERR_NOERROR) {
            zcsr_mix_sleep_period();
            return;
        }

        ResetEvent(b->wave_event);
        mr = waveOutWrite(b->wave_out, &b->wave_hdr, sizeof(WAVEHDR));
        if (mr != MMSYSERR_NOERROR) {
            waveOutUnprepareHeader(b->wave_out, &b->wave_hdr, sizeof(WAVEHDR));
            zcsr_mix_sleep_period();
            return;
        }

        /* Wait for playback to complete */
        WaitForSingleObject(b->wave_event, 1000);
        waveOutUnprepareHeader(b->wave_out, &b->wave_hdr, sizeof(WAVEHDR));
        return;
    }

    while (done < frames) {
        DWORD wait_result;
        HRESULT hr;
        UINT32 padding = 0U;
        UINT32 available;
        UINT32 chunk;
        BYTE* dst = NULL;

        wait_result = WaitForSingleObject(b->event, 20);

        if (wait_result == WAIT_TIMEOUT) {
            ++b->timeout_count;

            /*
             * Keep the existing policy: one timeout is not device loss.
             * Five consecutive timeouts trigger the same failure path that
             * previously attempted a backend reopen.
             */
            if (b->timeout_count >= 5U) {
                b->timeout_count = 0U;

                if (b->owner) {
                    zcsr_mix_device_set_pending(
                        b->owner, ZCSR_MIX_DEVICE_PENDING_LOST);
                }

                /*
                 * Whether owner is valid or NULL, stop writing this period.
                 * The next backend operation must not continue here.
                 */
                return;
            }

            continue;
        }

        if (wait_result != WAIT_OBJECT_0) {
            if (b->owner) {
                zcsr_mix_device_set_pending(
                    b->owner, ZCSR_MIX_DEVICE_PENDING_LOST);
            }

            return;
        }

        b->timeout_count = 0U;

        hr = b->audio_client->lpVtbl->GetCurrentPadding(
            b->audio_client,
            &padding
        );

        if (FAILED(hr)) {
            if (b->owner) {
                zcsr_mix_device_set_pending(
                    b->owner, ZCSR_MIX_DEVICE_PENDING_LOST);
            }

            return;
        }

        if (padding >= b->buffer_frame_count) {
            continue;
        }

        available = b->buffer_frame_count - padding;
        chunk = (UINT32)(frames - done);

        if (chunk > available) {
            chunk = available;
        }

        if (chunk == 0U) {
            continue;
        }

        hr = b->render_client->lpVtbl->GetBuffer(
            b->render_client,
            chunk,
            &dst
        );

        if (FAILED(hr) || !dst) {
            if (b->owner) {
                zcsr_mix_device_set_pending(
                    b->owner, ZCSR_MIX_DEVICE_PENDING_LOST);
            }

            return;
        }

        memcpy(
            dst,
            pcm + (size_t)done * 2U,
            (size_t)chunk * 2U * sizeof(int16_t)
        );

        hr = b->render_client->lpVtbl->ReleaseBuffer(
            b->render_client,
            chunk,
            0
        );

        if (FAILED(hr)) {
            if (b->owner) {
                zcsr_mix_device_set_pending(
                    b->owner, ZCSR_MIX_DEVICE_PENDING_LOST);
            }

            return;
        }

        done += (unsigned)chunk;
    }
}

/* ---------- Output-device selection and enumeration (Win32) ---------- */

static int zcsr_mix_wide_to_utf8(const wchar_t* w, char* out, int cap);
int zcsr_mix_list_output_devices(zcsr_mix_device_info* out, int max);

static int zcsr_mix_wide_to_utf8(const wchar_t* w, char* out, int cap) {
    int n;
    if (!w || !out || cap <= 1) return 0;
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap - 1, NULL, NULL);
    if (n <= 0) { out[0] = '\0'; return 0; }
    out[n] = '\0';
    return n;
}

/* Enumerate the currently active render endpoints. It does not switch devices;
 * it only gives the UI a real list.
 * 枚举当前活动的渲染端点。不做设备切换，只给 UI 一个真实列表。 */
bool zcsr_mix_set_output_device(zcsr_mixer* m, const char* endpoint_id) {
    zcsr_mix_device_info devices[16];
    int count;
    int i;
    bool found = false;
    if (!m) return false;
    if (!endpoint_id) endpoint_id = "";
    if (strlen(endpoint_id) >= sizeof(m->output_device_id)) return false;
    if (endpoint_id[0] == '\0') {
        found = true;  /* empty = system default */
    } else {
        count = zcsr_mix_list_output_devices(devices, (int)(sizeof(devices) / sizeof(devices[0])));
        for (i = 0; i < count; ++i) {
            if (strcmp(devices[i].id, endpoint_id) == 0) { found = true; break; }
        }
    }
    if (!found) return false;  /* unknown id: keep the current endpoint */
    snprintf(m->output_device_id, sizeof(m->output_device_id), "%s", endpoint_id);
    /* The requesting thread only writes the string + pending flag; closing and
     * reopening the stream are done by the worker.
     * 请求线程只写字符串 + pending 标志；关流/重开由 worker 做。 */
    zcsr_mix_device_set_pending(m, ZCSR_MIX_DEVICE_PENDING_CHANGED);
    return true;
}

const char* zcsr_mix_get_output_device(const zcsr_mixer* m) {
    return m ? m->output_device_id : "";
}

int zcsr_mix_list_output_devices(zcsr_mix_device_info* out, int max) {
    zcsr_mix_device_info* list = out;
    int count = 0;
    HRESULT hr;
    IMMDeviceEnumerator* en = NULL;
    IMMDeviceCollection* col = NULL;
    IMMDevice* def = NULL;
    char default_id[ZCSR_MIX_DEVICE_ID_CAP];
    bool com_ok;
    UINT i, n;
    if (!out || max <= 0) return 0;
    default_id[0] = '\0';
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    com_ok = SUCCEEDED(hr);
    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void**)&en);
    if (FAILED(hr) || !en) goto done;
    (void)en->lpVtbl->GetDefaultAudioEndpoint(en, eRender, eConsole, &def);
    if (def) {
        LPWSTR wid = NULL;
        if (SUCCEEDED(def->lpVtbl->GetId(def, &wid)) && wid) {
            (void)zcsr_mix_wide_to_utf8(wid, default_id, sizeof(default_id));
            CoTaskMemFree(wid);
        }
        def->lpVtbl->Release(def);
        def = NULL;
    }
    hr = en->lpVtbl->EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr) || !col) goto done;
    if (FAILED(col->lpVtbl->GetCount(col, &n))) goto done;
    for (i = 0; i < n && count < max; ++i) {
        IMMDevice* dev = NULL;
        IPropertyStore* store = NULL;
        PROPVARIANT pv;
        LPWSTR wid = NULL;
        zcsr_mix_device_info* slot = &list[count];
        memset(slot, 0, sizeof(*slot));
        if (FAILED(col->lpVtbl->Item(col, i, &dev)) || !dev) continue;
        if (FAILED(dev->lpVtbl->GetId(dev, &wid)) || !wid) {
            dev->lpVtbl->Release(dev);
            continue;
        }
        (void)zcsr_mix_wide_to_utf8(wid, slot->id, sizeof(slot->id));
        CoTaskMemFree(wid);
        slot->is_default = (default_id[0] && strcmp(slot->id, default_id) == 0);
        if (SUCCEEDED(dev->lpVtbl->OpenPropertyStore(dev, STGM_READ, &store)) && store) {
            static const PROPERTYKEY k_friendly = {
                { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } },
                14
            };
            PropVariantInit(&pv);
            if (SUCCEEDED(store->lpVtbl->GetValue(store, &k_friendly, &pv)) &&
                pv.vt == VT_LPWSTR && pv.pwszVal) {
                (void)zcsr_mix_wide_to_utf8(pv.pwszVal, slot->name, sizeof(slot->name));
            }
            PropVariantClear(&pv);
            store->lpVtbl->Release(store);
        }
        if (slot->name[0] == '\0') {
            strncpy(slot->name, slot->id, sizeof(slot->name) - 1);
            slot->name[sizeof(slot->name) - 1] = '\0';
        }
        dev->lpVtbl->Release(dev);
        ++count;
    }
done:
    if (col) col->lpVtbl->Release(col);
    if (en) en->lpVtbl->Release(en);
    if (com_ok) CoUninitialize();
    return count;
}

bool zcsr_mix_backend_prepare(zcsr_mixer* m) {
    (void)m;
    return true;
}

bool zcsr_mix_backend_reopen(zcsr_mixer* m) {
    m->backend.owner = m;
    zcsr_mix_backend_open(&m->backend);
    return m->backend.opened;
}

bool zcsr_mix_backend_released(zcsr_mixer* m) {
    zcsr_mix_backend* b = &m->backend;
    return !b->opened &&
           b->enumerator == NULL &&
           b->audio_client == NULL &&
           b->render_client == NULL &&
           b->event == NULL &&
           !b->com_initialized;
}

void zcsr_mix_backend_period_tick(zcsr_mixer* m) {
    (void)m;
}

bool zcsr_mix_backend_after_spawn(zcsr_mixer* m) {
    (void)m;
    return true;
}

void zcsr_mix_backend_spawn_failed(zcsr_mixer* m) {
    (void)m;
}

void zcsr_mix_backend_post_join(zcsr_mixer* m) {
    (void)m;
}

bool zcsr_mix_backend_quarantined(const zcsr_mixer* m) {
    (void)m;
    return false;
}

const char* zcsr_audiomix_backend_name(void) {
    return "wasapi";
}

bool zcsr_mix_output_supported(void) {
    return true;
}

#endif /* ZCSR_PLATFORM_IS_WINDOWS */

/* Keep the translation unit non-empty on platforms where this backend is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef struct zcsr_audiomix_win32_tu_anchor { int reserved; } zcsr_audiomix_win32_tu_anchor;
