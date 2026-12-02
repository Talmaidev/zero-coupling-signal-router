#include "zcsr/platform_predicates.h"
/* audiomix_android.c — Android AAudio output backend.
 *
 * AAudio is loaded dynamically from libaaudio.so; the mixer produces int16
 * stereo PCM into a fixed SPSC ring and the AAudio data callback consumes it.
 * This TU compiles to an empty translation unit off Android (kept non-empty
 * below so MSVC /WX does not reject it).
 */
#if ZCSR_PLATFORM_IS_ANDROID

#include <stdio.h>
#include <string.h>

#include "audiomix_internal.h"

enum { ZCSR_PCM_RING_FRAMES = 4096U, ZCSR_PCM_PREFILL_FRAMES = 2048U };

static zcsr_aaudio_sym zcsr_mix_aaudio_sym(void* lib, const char* name) {
    zcsr_aaudio_sym sym;
    sym.obj = lib ? dlsym(lib, name) : 0;
    return sym;
}

static aaudio_data_callback_result_t zcsr_mix_aaudio_callback(
    AAudioStream* stream, void* user_data, void* audio_data, int32_t num_frames) {
    zcsr_mixer* m = (zcsr_mixer*)user_data;
    zcsr_mix_backend* b;
    int16_t* out;
    unsigned head;
    unsigned tail;
    int32_t frame;
    bool underrun = false;
    (void)stream;
    if (!m || !audio_data || num_frames <= 0) return AAUDIO_CALLBACK_RESULT_STOP;

    b = &m->backend;
    out = (int16_t*)audio_data;

    head = atomic_load_explicit(&b->pcm_head, memory_order_relaxed);
    for (frame = 0; frame < num_frames; ++frame) {
        tail = atomic_load_explicit(&b->pcm_tail, memory_order_acquire);
        if (head != tail) {
            unsigned slot = head & (ZCSR_PCM_RING_FRAMES - 1U);
            out[(size_t)frame * 2U] = b->pcm_ring[(size_t)slot * 2U];
            out[(size_t)frame * 2U + 1U] = b->pcm_ring[(size_t)slot * 2U + 1U];
            ++head;
        } else {
            out[(size_t)frame * 2U] = 0;
            out[(size_t)frame * 2U + 1U] = 0;
            underrun = true;
        }
    }
    atomic_store_explicit(&b->pcm_head, head, memory_order_release);
    if (underrun) atomic_fetch_add_explicit(&b->pcm_underruns, 1U, memory_order_relaxed);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

/*
 * AAudio error callback.
 *
 * IMPORTANT:
 * - This callback must not block.
 * - Do not allocate memory, lock, sleep, stop/close the stream, reopen the
 *   backend, or call application callbacks here.
 * - Publish only an atomic pending flag. The mixer worker owns recovery.
 */
static void zcsr_mix_aaudio_error_callback(
    AAudioStream* stream,
    void* user_data,
    aaudio_result_t error) {
    zcsr_mixer* m = (zcsr_mixer*)user_data;

    (void)stream;

    if (!m) return;

    if (error == AAUDIO_ERROR_DISCONNECTED) {
        zcsr_mix_device_set_pending(
            m, ZCSR_MIX_DEVICE_PENDING_LOST);
    }

    /*
     * Other errors are intentionally ignored in this block.
     * AAudio can report timeout/internal errors too; they do not, by
     * themselves, prove that the output endpoint was disconnected.
     */
}

static bool zcsr_mix_android_open(zcsr_mixer* m) {
    zcsr_mix_backend* b;
    AAudioStreamBuilder* builder = 0;
    aaudio_result_t result;

    /*
     * Emit the optional-symbol warning at most once per process, even if
     * the backend is opened/reopened multiple times.
     */
    static atomic_bool warned_missing_error_callback =
        ATOMIC_VAR_INIT(false);

    if (!m) return false;

    b = &m->backend;
    *b = (zcsr_mix_backend){ 0 };

    b->lib = dlopen("libaaudio.so", RTLD_NOW | RTLD_LOCAL);
    if (!b->lib) return false;

#define ZCSR_LOAD_AAUDIO(field, symbol, member) \
    do { \
        b->api.field = zcsr_mix_aaudio_sym(b->lib, symbol).member; \
        if (!b->api.field) goto fail; \
    } while (0)

    /* All original required symbols remain mandatory. */
    ZCSR_LOAD_AAUDIO(
        create_builder,
        "AAudio_createStreamBuilder",
        create_builder);

    ZCSR_LOAD_AAUDIO(
        set_direction,
        "AAudioStreamBuilder_setDirection",
        set_direction);

    ZCSR_LOAD_AAUDIO(
        set_format,
        "AAudioStreamBuilder_setFormat",
        set_format);

    ZCSR_LOAD_AAUDIO(
        set_channel_count,
        "AAudioStreamBuilder_setChannelCount",
        set_channel_count);

    ZCSR_LOAD_AAUDIO(
        set_sample_rate,
        "AAudioStreamBuilder_setSampleRate",
        set_sample_rate);

    ZCSR_LOAD_AAUDIO(
        set_performance_mode,
        "AAudioStreamBuilder_setPerformanceMode",
        set_performance_mode);

    ZCSR_LOAD_AAUDIO(
        set_sharing_mode,
        "AAudioStreamBuilder_setSharingMode",
        set_sharing_mode);

    ZCSR_LOAD_AAUDIO(
        set_data_callback,
        "AAudioStreamBuilder_setDataCallback",
        set_data_callback);

    ZCSR_LOAD_AAUDIO(
        open_stream,
        "AAudioStreamBuilder_openStream",
        open_stream);

    ZCSR_LOAD_AAUDIO(
        delete_builder,
        "AAudioStreamBuilder_delete",
        delete_builder);

    ZCSR_LOAD_AAUDIO(
        request_start,
        "AAudioStream_requestStart",
        request_start);

    ZCSR_LOAD_AAUDIO(
        request_stop,
        "AAudioStream_requestStop",
        request_stop);

    ZCSR_LOAD_AAUDIO(
        close_stream,
        "AAudioStream_close",
        close_stream);

#undef ZCSR_LOAD_AAUDIO

    /*
     * Optional symbol:
     * it is intentionally NOT loaded through ZCSR_LOAD_AAUDIO because
     * absence must not jump to fail or prevent playback.
     */
    b->api.set_error_callback =
        zcsr_mix_aaudio_sym(
            b->lib,
            "AAudioStreamBuilder_setErrorCallback").set_error_callback;

    if (!b->api.set_error_callback) {
        bool already_warned = atomic_exchange_explicit(
            &warned_missing_error_callback,
            true,
            memory_order_relaxed);

        if (!already_warned) {
            (void)fprintf(
                stderr,
                "zcsr audio: AAudioStreamBuilder_setErrorCallback "
                "is unavailable; device-loss notifications are disabled\n");
        }
    }

    result = b->api.create_builder(&builder);
    if (result != AAUDIO_OK || !builder) goto fail;

    b->api.set_direction(builder, AAUDIO_DIRECTION_OUTPUT);
    b->api.set_format(builder, AAUDIO_FORMAT_PCM_I16);
    b->api.set_channel_count(builder, 2);
    b->api.set_sample_rate(builder, ZCSR_MIX_RATE);
    b->api.set_performance_mode(
        builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    b->api.set_sharing_mode(builder, AAUDIO_SHARING_MODE_SHARED);

    /* Existing PCM data callback remains unchanged. */
    b->api.set_data_callback(
        builder, zcsr_mix_aaudio_callback, m);

    /*
     * Register the error callback after set_data_callback and before
     * open_stream, as required by the block-6 contract.
     */
    if (b->api.set_error_callback) {
        b->api.set_error_callback(
            builder,
            zcsr_mix_aaudio_error_callback,
            m);
    }

    result = b->api.open_stream(builder, &b->stream);

    b->api.delete_builder(builder);
    builder = 0;

    if (result != AAUDIO_OK || !b->stream) goto fail;

    b->owner = m;
    b->opened = true;
    return true;

fail:
    if (builder && b->api.delete_builder) {
        b->api.delete_builder(builder);
    }

    if (b->stream && b->api.close_stream) {
        (void)b->api.close_stream(b->stream);
        b->stream = 0;
    }

    if (b->lib) {
        dlclose(b->lib);
    }

    *b = (zcsr_mix_backend){ 0 };
    return false;
}

void zcsr_mix_backend_close(zcsr_mix_backend* b) {
    if (!b) return;
    if (b->stream && b->stream_started && b->api.request_stop)
        (void)b->api.request_stop(b->stream);
    if (b->stream && b->api.close_stream)
        (void)b->api.close_stream(b->stream);
    b->stream = 0;
    if (b->lib) dlclose(b->lib);
    *b = (zcsr_mix_backend){ 0 };
}

void zcsr_mix_backend_open(zcsr_mix_backend* b) {
    /* AAudio stream is opened by zcsr_mix_start before the mixer thread is created. */
    (void)b;
}

void zcsr_mix_backend_write(zcsr_mix_backend* b, const int16_t* pcm, unsigned frames) {
    zcsr_mixer* m;
    unsigned done = 0;
    if (!b || !pcm || !(m = b->owner)) return;
    while (done < frames && atomic_load_explicit(&m->running, memory_order_acquire)) {
        unsigned head = atomic_load_explicit(&b->pcm_head, memory_order_acquire);
        unsigned tail = atomic_load_explicit(&b->pcm_tail, memory_order_relaxed);
        unsigned used = tail - head;
        unsigned free_frames = used < ZCSR_PCM_RING_FRAMES
            ? ZCSR_PCM_RING_FRAMES - used : 0U;
        unsigned chunk = frames - done;
        if (chunk > free_frames) chunk = free_frames;
        if (chunk == 0U) {
            struct timespec ts = { 0, 1000000L };
            (void)nanosleep(&ts, 0);
            continue;
        }
        for (unsigned i = 0; i < chunk; ++i) {
            unsigned slot = (tail + i) & (ZCSR_PCM_RING_FRAMES - 1U);
            b->pcm_ring[(size_t)slot * 2U] = pcm[(size_t)(done + i) * 2U];
            b->pcm_ring[(size_t)slot * 2U + 1U] = pcm[(size_t)(done + i) * 2U + 1U];
        }
        tail += chunk;
        atomic_store_explicit(&b->pcm_tail, tail, memory_order_release);
        done += chunk;
        if (tail - atomic_load_explicit(&b->pcm_head, memory_order_acquire)
                >= ZCSR_PCM_PREFILL_FRAMES) {
            atomic_store_explicit(&b->pcm_prefilled, true, memory_order_release);
        }
    }
}

bool zcsr_mix_backend_prepare(zcsr_mixer* m) {
    zcsr_mix_backend* b;
    if (!m) return false;
    b = &m->backend;

    atomic_init(&b->pcm_head, 0U);
    atomic_init(&b->pcm_tail, 0U);
    atomic_init(&b->pcm_prefilled, false);
    atomic_init(&b->pcm_underruns, 0U);

    for (int c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
        atomic_init(&m->channels[c].state, ZCSR_MIX_CH_FREE);
        m->channels[c].sound = -1;
    }

    if (!atomic_is_lock_free(&b->pcm_head) ||
        !atomic_is_lock_free(&b->pcm_tail) ||
        !atomic_is_lock_free(&b->pcm_prefilled) ||
        !atomic_is_lock_free(&b->pcm_underruns) ||
        !zcsr_mix_android_open(m)) {
        zcsr_mix_backend_close(b);
        return false;
    }

    return true;
}

bool zcsr_mix_backend_reopen(zcsr_mixer* m) {
    /* Android stream open/recovery is handled in the Android backend path. */
    return m->backend.opened && m->backend.stream != NULL;
}

bool zcsr_mix_backend_released(zcsr_mixer* m) {
    return !m->backend.opened &&
           m->backend.stream == NULL &&
           m->backend.lib == NULL;
}

void zcsr_mix_backend_period_tick(zcsr_mixer* m) {
    (void)m;
}

bool zcsr_mix_backend_after_spawn(zcsr_mixer* m) {
    zcsr_mix_backend* b;
    unsigned tries = 0;

    if (!m) return false;
    b = &m->backend;

    /*
     * Preserve the original startup ordering:
     * thread prefill -> request_start -> mark stream_started.
     */
    while (!atomic_load_explicit(
                &b->pcm_prefilled, memory_order_acquire) &&
           atomic_load_explicit(
               &m->running, memory_order_acquire) &&
           tries++ < 200U) {
        zcsr_mix_sleep_period();
    }

    if (!atomic_load_explicit(
            &b->pcm_prefilled, memory_order_acquire) ||
        !b->stream ||
        b->api.request_start(b->stream) != AAUDIO_OK) {
        atomic_store_explicit(
            &m->running, false, memory_order_release);
        zcsr_thread_join(&m->thread);
        m->thread_started = false;
        zcsr_mix_backend_close(b);
        return false;
    }

    b->stream_started = true;
    return true;
}

void zcsr_mix_backend_spawn_failed(zcsr_mixer* m) {
    if (!m) return;
    atomic_store_explicit(
        &m->running, false, memory_order_release);
    zcsr_mix_backend_close(&m->backend);
}

void zcsr_mix_backend_post_join(zcsr_mixer* m) {
    /*
     * Preserve existing lifecycle: the mixer thread is joined before
     * the AAudio stream is closed and the library is unloaded.
     */
    if (m) zcsr_mix_backend_close(&m->backend);
}

bool zcsr_mix_backend_quarantined(const zcsr_mixer* m) {
    (void)m;
    return false;
}

const char* zcsr_audiomix_backend_name(void) {
    return "aaudio";
}

bool zcsr_mix_output_supported(void) {
    return true;
}

#endif /* ZCSR_PLATFORM_IS_ANDROID */

/* Keep the translation unit non-empty on platforms where this backend is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef struct zcsr_audiomix_android_tu_anchor { int reserved; } zcsr_audiomix_android_tu_anchor;
