#include "zcsr/platform_predicates.h"
/* audiomix.c — mixer core.
 *
 * Pooled mixer state machine, command queue, WAV/streaming PCM rendering, and
 * the public streaming/playback API. Output backends live in per-platform
 * leaf translation units (see audiomix_internal.h); this core TU binds to
 * exactly one linked leaf through the backend entry points and lifecycle
 * hooks declared there. The mix hot path calls only the leaf's
 * zcsr_mix_backend_write(); open/close/rebuild/device-poll hooks run from
 * the worker or start/stop paths, never from a per-period dispatch table.
 *
 * Platform/backend selection itself is fixed at compile time by the linked
 * leaf. The few conditionals retained here thread the core worker thread
 * lifecycle (OS thread handle and join), which is entangled with the pool
 * state machine and cannot move to a leaf without changing startup ordering.
 */

/* fseeko/ftello are POSIX; request the feature macros before the system
 * headers so the 64-bit offset entry points are visible on glibc/Android. */
#if !ZCSR_PLATFORM_IS_WINDOWS && !defined(_POSIX_C_SOURCE)
#  define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

#include "zcsr/audio_mix.h"
#include "zcsr/diagnostics.h"
#include "audiomix_internal.h"

/* 64-bit file offset / seek wrappers: the WAV parser must not accumulate chunk
 * positions in a 32-bit long (Windows long is 32-bit; 32-bit POSIX off_t is
 * 32-bit too). Windows uses the _fseeki64/_ftelli64 family; POSIX uses
 * fseeko/ftello with off_t (arm64 Android and Linux with _FILE_OFFSET_BITS=64
 * carry 64-bit offsets here). */
#if ZCSR_PLATFORM_IS_WINDOWS
typedef int64_t zcsr_off64_t;
#define zcsr_seek64(f, off, whence) _fseeki64((f), (off), (whence))
#define zcsr_tell64(f)              _ftelli64((f))
#else
#include <sys/types.h>
typedef off_t zcsr_off64_t;
#define zcsr_seek64(f, off, whence) fseeko((f), (off), (whence))
#define zcsr_tell64(f)              ftello((f))
#endif

static zcsr_mixer g_mix_pool[ZCSR_MIX_POOL];
/* Module-owned active mixer for signal slots. Written by zcsr_mix_start /
 * zcsr_mix_stop on the main-loop thread; read by zcsr_mix_slot_play /
 * zcsr_mix_slot_stop on the main-loop thread. The mixer worker thread never
 * touches this pointer; it stays non-atomic under that ownership rule. */
static zcsr_mixer* g_active_mixer;

static bool zcsr_mix_copy(char* dst, size_t cap, const char* src) {
    size_t len;
    if (!dst || !src || cap == 0) return false;
    len = strlen(src);
    if (len == 0 || len >= cap) return false;
    memcpy(dst, src, len + 1);
    return true;
}

static bool zcsr_mix_eq(const char* a, const char* b) {
    return a && b && strcmp(a, b) == 0;
}

void zcsr_mix_sleep_period(void) {
#if ZCSR_PLATFORM_IS_WINDOWS
    Sleep(12);
#else
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 12000000L;
    nanosleep(&ts, 0);
#endif
}

static bool zcsr_mix_ring_push(zcsr_mixer* m, const zcsr_mix_cmd* cmd) {
    unsigned tail;
    unsigned next;
    unsigned head;
    if (!m || !cmd) return false;
    tail = atomic_load_explicit(&m->cmd_tail, memory_order_relaxed);
    next = (tail + 1U) % ZCSR_MIX_CMD_CAP;
    head = atomic_load_explicit(&m->cmd_head, memory_order_acquire);
    if (next == head) return false;
    m->commands[tail] = *cmd;
    atomic_store_explicit(&m->cmd_tail, next, memory_order_release);
    return true;
}

static bool zcsr_mix_ring_pop(zcsr_mixer* m, zcsr_mix_cmd* out) {
    unsigned head;
    unsigned tail;
    if (!m || !out) return false;
    head = atomic_load_explicit(&m->cmd_head, memory_order_relaxed);
    tail = atomic_load_explicit(&m->cmd_tail, memory_order_acquire);
    if (head == tail) return false;
    *out = m->commands[head];
    atomic_store_explicit(&m->cmd_head, (head + 1U) % ZCSR_MIX_CMD_CAP, memory_order_release);
    return true;
}

static void zcsr_mix_finished_push(zcsr_mixer* m, int channel) {
    unsigned tail;
    unsigned next;
    unsigned head;
    if (!m || channel < 0) return;
    tail = atomic_load_explicit(&m->finished_tail, memory_order_relaxed);
    next = (tail + 1U) % ZCSR_MIX_FINISHED_CAP;
    head = atomic_load_explicit(&m->finished_head, memory_order_acquire);
    if (next == head) return;
    m->finished[tail] = channel;
    atomic_store_explicit(&m->finished_tail, next, memory_order_release);
}

static int zcsr_mix_find_sound(const zcsr_mixer* m, const char* id) {
    if (!m || !id) return -1;
    for (int i = 0; i < ZCSR_MIX_MAX_SOUNDS; ++i) {
        if (m->sounds[i].used && zcsr_mix_eq(m->sounds[i].id, id)) return i;
    }
    return -1;
}

static int16_t zcsr_mix_read_i16le(FILE* f, bool* ok) {
    unsigned char b[2];
    if (!f || fread(b, 1, 2, f) != 2) {
        if (ok) *ok = false;
        return 0;
    }
    if (ok) *ok = true;
    return (int16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}

static bool zcsr_mix_read_exact(FILE* f, unsigned char* out, size_t n) {
    return f && out && fread(out, 1, n, f) == n;
}

static bool zcsr_mix_read_u16(FILE* f, uint16_t* out) {
    unsigned char b[2];
    if (!zcsr_mix_read_exact(f, b, sizeof b)) return false;
    *out = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
    return true;
}

static bool zcsr_mix_read_u32(FILE* f, uint32_t* out) {
    unsigned char b[4];
    if (!zcsr_mix_read_exact(f, b, sizeof b)) return false;
    *out = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return true;
}

static bool zcsr_mix_chunk_eq(const unsigned char id[4], const char* lit) {
    return id[0] == (unsigned char)lit[0] && id[1] == (unsigned char)lit[1] &&
           id[2] == (unsigned char)lit[2] && id[3] == (unsigned char)lit[3];
}

/* WAV container scan. Positions use the 64-bit zcsr_tell64/zcsr_seek64
 * wrappers so chunk walking does not overflow a 32-bit long past 2GiB.
 * Residual boundary: chunk sizes are still the 32-bit RIFF32 field; RIFF64
 * containers and a data chunk larger than 4GiB are not parsed. Decoded PCM
 * is additionally capped by the fixed sample pool (ZCSR_MIX_SAMPLE_FRAMES). */
static bool zcsr_mix_parse_wav(FILE* f, uint16_t* channels, uint32_t* rate, uint32_t* data_size, int64_t* data_at) {
    unsigned char riff[4];
    unsigned char wave[4];
    uint32_t riff_size;
    bool saw_fmt = false;
    bool saw_data = false;
    uint16_t format = 0;
    uint16_t bits = 0;
    if (!f || !channels || !rate || !data_size || !data_at) return false;
    if (!zcsr_mix_read_exact(f, riff, sizeof riff) || !zcsr_mix_read_u32(f, &riff_size) ||
        !zcsr_mix_read_exact(f, wave, sizeof wave) || !zcsr_mix_chunk_eq(riff, "RIFF") ||
        !zcsr_mix_chunk_eq(wave, "WAVE")) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: not a RIFF/WAVE file");
        return false;
    }
    (void)riff_size;
    for (;;) {
        unsigned char chunk[4];
        uint32_t size;
        zcsr_off64_t payload;
        zcsr_off64_t next;
        if (!zcsr_mix_read_exact(f, chunk, sizeof chunk)) break;
        if (!zcsr_mix_read_u32(f, &size)) return false;
        payload = zcsr_tell64(f);
        if (payload < 0) return false;
        if (zcsr_mix_chunk_eq(chunk, "fmt ")) {
            uint32_t byte_rate;
            uint16_t align;
            if (size < 16 || !zcsr_mix_read_u16(f, &format) || !zcsr_mix_read_u16(f, channels) ||
                !zcsr_mix_read_u32(f, rate) || !zcsr_mix_read_u32(f, &byte_rate) ||
                !zcsr_mix_read_u16(f, &align) || !zcsr_mix_read_u16(f, &bits)) {
                return false;
            }
            (void)byte_rate;
            (void)align;
            saw_fmt = true;
        } else if (zcsr_mix_chunk_eq(chunk, "data")) {
            *data_size = size;
            *data_at = (int64_t)payload;
            saw_data = true;
        }
        next = payload + (zcsr_off64_t)size + (zcsr_off64_t)(size & 1U);
        if (next < payload) return false; /* offset overflow */
        if (zcsr_seek64(f, next, SEEK_SET) != 0) return false;
    }
    if (!saw_fmt) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: missing fmt chunk");
        return false;
    }
    if (!saw_data) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: missing data chunk");
        return false;
    }
    if (*data_size == 0u) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: data chunk is empty");
        return false;
    }
    if (format != 1u) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: unsupported format %u (only PCM, format 1)",
                       (unsigned)format);
        return false;
    }
    if (bits != 16u) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: unsupported bit depth %u (only 16-bit)",
                       (unsigned)bits);
        return false;
    }
    if (*channels != 1u && *channels != 2u) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: unsupported channel count %u (mono/stereo only)",
                       (unsigned)*channels);
        return false;
    }
    if (*rate != (uint32_t)ZCSR_MIX_RATE) {
        ZCSR_LOG_ERROR("audiomix", "parse_wav: rate %u Hz rejected (mixer requires %d Hz)",
                       (unsigned)*rate, ZCSR_MIX_RATE);
        return false;
    }
    return true;
}

static bool zcsr_mix_load_wav(zcsr_mixer* m, zcsr_mix_sound* s, const char* path) {
    FILE* f;
    uint16_t channels = 0;
    uint32_t rate = 0;
    uint32_t data_size = 0;
    int64_t data_at = 0;
    uint32_t frames;
    uint32_t offset;
    if (!m || !s || !path) return false;
    f = fopen(path, "rb");
    if (!f) {
        ZCSR_LOG_ERROR("audiomix", "load_wav: cannot open '%s'", path);
        return false;
    }
    if (!zcsr_mix_parse_wav(f, &channels, &rate, &data_size, &data_at)) {
        fclose(f);
        return false;
    }
    frames = data_size / ((uint32_t)channels * 2U);
    if (frames == 0u) {
        ZCSR_LOG_ERROR("audiomix", "load_wav: '%s' decodes to 0 frames", path);
        fclose(f);
        return false;
    }
    if (frames > ZCSR_MIX_SAMPLE_FRAMES - m->sample_frames_used) {
        ZCSR_LOG_ERROR("audiomix", "load_wav: '%s' needs %u frames, sample pool has %u remaining",
                       path, (unsigned)frames,
                       (unsigned)(ZCSR_MIX_SAMPLE_FRAMES - m->sample_frames_used));
        fclose(f);
        return false;
    }
    if (zcsr_seek64(f, data_at, SEEK_SET) != 0) {
        ZCSR_LOG_ERROR("audiomix", "load_wav: '%s': seek to data chunk failed", path);
        fclose(f);
        return false;
    }
    offset = m->sample_frames_used;
    for (uint32_t i = 0; i < frames; ++i) {
        bool ok_l = false;
        bool ok_r = true;
        int16_t l = zcsr_mix_read_i16le(f, &ok_l);
        int16_t r = channels == 2 ? zcsr_mix_read_i16le(f, &ok_r) : l;
        if (!ok_l || !ok_r) {
            ZCSR_LOG_ERROR("audiomix", "load_wav: '%s': truncated sample data at frame %u",
                           path, (unsigned)i);
            fclose(f);
            return false;
        }
        m->samples[(offset + i) * 2U] = l;
        m->samples[(offset + i) * 2U + 1U] = r;
    }
    fclose(f);
    s->offset = offset;
    s->frames = frames;
    m->sample_frames_used += frames;
    (void)rate;
    return true;
}

/* === Device-recovery state machine helpers === */

static void zcsr_mix_device_callback_lock(zcsr_mixer *m)
{
    while (atomic_flag_test_and_set_explicit(
        &m->device_callback_lock,
        memory_order_acquire)) {
    }
}

static void zcsr_mix_device_callback_unlock(zcsr_mixer *m)
{
    atomic_flag_clear_explicit(
        &m->device_callback_lock,
        memory_order_release
    );
}

void zcsr_mix_set_device_callback(
    zcsr_mixer *m,
    zcsr_audio_device_fn callback,
    void *user
)
{
    if (m == NULL || !m->in_use) {
        return;
    }

    zcsr_mix_device_callback_lock(m);

    m->device_cb = callback;
    m->device_user = callback != NULL ? user : NULL;

    zcsr_mix_device_callback_unlock(m);
}

void zcsr_mix_device_set_pending(
    zcsr_mixer *m,
    unsigned int flags
)
{
    int expected;

    if (m == NULL ||
        !atomic_load_explicit(&m->running, memory_order_acquire)) {
        return;
    }

    flags &= ZCSR_MIX_DEVICE_PENDING_MASK;

    if (flags == 0U) {
        return;
    }

    (void)atomic_fetch_or_explicit(
        &m->device_pending_flags,
        flags,
        memory_order_release
    );

    expected = ZCSR_MIX_DEVICE_RUNNING;

    (void)atomic_compare_exchange_strong_explicit(
        &m->device_state,
        &expected,
        ZCSR_MIX_DEVICE_CHANGE_PENDING,
        memory_order_acq_rel,
        memory_order_acquire
    );
}

static unsigned int zcsr_mix_device_take_pending(zcsr_mixer *m)
{
    unsigned int flags;

    if (m == NULL) {
        return 0U;
    }

    flags = atomic_exchange_explicit(
        &m->device_pending_flags,
        0U,
        memory_order_acq_rel
    );

    return flags & ZCSR_MIX_DEVICE_PENDING_MASK;
}

static void zcsr_mix_device_notify_worker(
    zcsr_mixer *m,
    zcsr_audio_device_event event
)
{
    zcsr_audio_device_fn callback;
    void *user;

    if (m == NULL) {
        return;
    }

    if (event != ZCSR_AUDIO_DEVICE_LOST &&
        event != ZCSR_AUDIO_DEVICE_CHANGED &&
        event != ZCSR_AUDIO_DEVICE_RECOVERED) {
        return;
    }

    zcsr_mix_device_callback_lock(m);
    callback = m->device_cb;
    user = m->device_user;
    zcsr_mix_device_callback_unlock(m);

    if (callback != NULL) {
        callback(m, event, user);
    }
}

static bool zcsr_mix_device_begin_rebuild(
    zcsr_mixer *m,
    unsigned int pending_flags,
    bool retry
)
{
    int state;

    if (m == NULL) {
        return false;
    }

    state = atomic_load_explicit(
        &m->device_state,
        memory_order_acquire
    );

    if (state == ZCSR_MIX_DEVICE_REBUILDING) {
        return false;
    }

    if (retry) {
        if (state != ZCSR_MIX_DEVICE_RECOVERY_PENDING) {
            return false;
        }
    } else {
        if (state != ZCSR_MIX_DEVICE_CHANGE_PENDING ||
            (pending_flags & ZCSR_MIX_DEVICE_PENDING_MASK) == 0U) {
            return false;
        }
    }

    atomic_store_explicit(
        &m->device_state,
        ZCSR_MIX_DEVICE_REBUILDING,
        memory_order_release
    );

    if (!retry &&
        (pending_flags & ZCSR_MIX_DEVICE_PENDING_LOST) != 0U) {
        if (!m->device_recovery_after_loss) {
            m->device_recovery_after_loss = true;

            zcsr_mix_device_notify_worker(
                m,
                ZCSR_AUDIO_DEVICE_LOST
            );
        }
    }

    return true;
}

static void zcsr_mix_device_rebuild_succeeded(zcsr_mixer *m)
{
    bool recovered_after_loss;

    if (m == NULL) {
        return;
    }

    recovered_after_loss = m->device_recovery_after_loss;

    atomic_store_explicit(
        &m->device_state,
        ZCSR_MIX_DEVICE_RUNNING,
        memory_order_release
    );

    if (recovered_after_loss) {
        m->device_recovery_after_loss = false;

        zcsr_mix_device_notify_worker(
            m,
            ZCSR_AUDIO_DEVICE_RECOVERED
        );
    } else {
        zcsr_mix_device_notify_worker(
            m,
            ZCSR_AUDIO_DEVICE_CHANGED
        );
    }
}

static void zcsr_mix_device_rebuild_failed(zcsr_mixer *m)
{
    if (m == NULL) {
        return;
    }

    atomic_store_explicit(
        &m->device_state,
        ZCSR_MIX_DEVICE_RECOVERY_PENDING,
        memory_order_release
    );
}

/* === Backend close wrapper: close through the leaf, then verify the leaf
 * reports its platform resources released. === */

static bool zcsr_mix_backend_close_ex_core(zcsr_mixer* m) {
    if (!m) return false;
    zcsr_mix_backend_close(&m->backend);
    return zcsr_mix_backend_released(m);
}

enum {
    ZCSR_MIX_DEVICE_RETRY_BACKOFF_MS = 1000,
    ZCSR_MIX_DEVICE_RETRY_STEP_MS = 10
};

/*
 * Bounded, interruptible retry delay.
 * Stop is observed at least once per retry step rather than waiting out
 * the entire one-second delay.
 */
static bool zcsr_mix_device_retry_backoff(zcsr_mixer* m) {
    unsigned elapsed_ms = 0U;

    if (!m) return false;

    while (elapsed_ms < ZCSR_MIX_DEVICE_RETRY_BACKOFF_MS) {
        if (!atomic_load_explicit(&m->running, memory_order_acquire)) {
            return false;
        }

#if ZCSR_PLATFORM_IS_WINDOWS
        Sleep(ZCSR_MIX_DEVICE_RETRY_STEP_MS);
#else
        {
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec =
                (long)ZCSR_MIX_DEVICE_RETRY_STEP_MS * 1000000L;
            (void)nanosleep(&ts, 0);
        }
#endif
        elapsed_ms += ZCSR_MIX_DEVICE_RETRY_STEP_MS;
    }

    return atomic_load_explicit(&m->running, memory_order_acquire);
}

static int16_t zcsr_mix_clamp(int v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

/* Q8 fixed-point volume quantizer. Non-finite (NaN/Inf) out of range values
 * would make the `(int)(gain * 256.0f + 0.5f)` conversion undefined; this is
 * the last-line guard below the entry-point rejection, so the render hot path
 * never quantizes a non-finite gain even if a future caller bypasses the entry
 * checks. Finite out-of-range values are clamped to [0, 1]. */
static int32_t zcsr_mix_vol_to_q8(float v) {
    if (!isfinite(v)) v = 0.0f;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (int32_t)(v * 256.0f + 0.5f);
}

/* Full release of a stream reservation. This is the ONLY place stream
 * ownership (is_stream / reservation / pause / ring read/write position) is
 * dropped; it runs from zcsr_mix_stream_detach(), after the stream producer
 * thread has been joined. Stop paths must NOT call it: stopping only silences
 * the channel and keeps the stream ownership intact, so a stopped stream
 * channel cannot be reused by zcsr_mix_attach_stream until detach releases it. */
static void zcsr_mix_release_stream(zcsr_mix_channel* ch) {
    atomic_store_explicit(&ch->is_stream, false, memory_order_release);
    atomic_store_explicit(&ch->stream_reserved, false, memory_order_release);
    atomic_store_explicit(&ch->stream_paused, false, memory_order_release);
    atomic_store_explicit(&ch->stream_read, 0u, memory_order_release);
    atomic_store_explicit(&ch->stream_write, 0u, memory_order_release);
}

/* Stop sounding only: move the channel to FREE without touching stream
 * ownership. For a stream channel the is_stream flag and the stream
 * read/write position are preserved; the channel stays off-limits to
 * zcsr_mix_attach_stream until zcsr_mix_stream_detach() releases it after the
 * producer has joined. */
static void zcsr_mix_stop_sounding(zcsr_mix_channel* ch) {
    atomic_store_explicit(&ch->state, ZCSR_MIX_CH_FREE, memory_order_release);
}

static void zcsr_mix_apply_cmd(zcsr_mixer* m, const zcsr_mix_cmd* cmd) {
    if (!m || !cmd) return;
    if (cmd->type == ZCSR_MIX_CMD_PLAY && cmd->channel >= 0 && cmd->channel < ZCSR_MIX_CHANNELS) {
        zcsr_mix_channel* ch = &m->channels[cmd->channel];
        ch->sound = cmd->sound;
        ch->frame = 0;
        ch->volume = cmd->volume;
        ch->volume_q8 = zcsr_mix_vol_to_q8(cmd->volume);  /* Q8 fixed-point for render hot path */
        ch->bus = cmd->bus;
        ch->loop = cmd->loop;
        atomic_store_explicit(&ch->state, ZCSR_MIX_CH_ACTIVE, memory_order_release);
    } else if (cmd->type == ZCSR_MIX_CMD_STOP_CHANNEL && cmd->channel >= 0 && cmd->channel < ZCSR_MIX_CHANNELS) {
        zcsr_mix_channel* ch = &m->channels[cmd->channel];
        zcsr_mix_stop_sounding(ch);
        zcsr_mix_finished_push(m, cmd->channel);
    } else if (cmd->type == ZCSR_MIX_CMD_STOP_ID) {
        for (int i = 0; i < ZCSR_MIX_CHANNELS; ++i) {
            int state = atomic_load_explicit(&m->channels[i].state, memory_order_acquire);
            int sound = m->channels[i].sound;
            if (state == ZCSR_MIX_CH_ACTIVE && sound >= 0 && zcsr_mix_eq(m->sounds[sound].id, cmd->id)) {
                zcsr_mix_stop_sounding(&m->channels[i]);
                zcsr_mix_finished_push(m, i);
            }
        }
    }
}

static void zcsr_mix_drain_commands(zcsr_mixer* m) {
    zcsr_mix_cmd cmd;
    while (zcsr_mix_ring_pop(m, &cmd)) zcsr_mix_apply_cmd(m, &cmd);
}

static void zcsr_mix_render_period(zcsr_mixer* m) {
    /* Snapshot channel states once (16 atomic loads) instead of 8192 in the inner loop.
     * render_period runs single-threaded after drain_commands; only ACTIVE channels are
     * rendered. Concurrent FREE<->RESERVED transitions from zcsr_mix_play are irrelevant
     * because they never become ACTIVE within this period (that happens in the next drain). */
    int states[ZCSR_MIX_CHANNELS];
    for (int c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
        states[c] = atomic_load_explicit(&m->channels[c].state, memory_order_acquire);
    }
    for (unsigned frame = 0; frame < ZCSR_MIX_PERIOD_FRAMES; ++frame) {
        int left = 0;
        int right = 0;
        for (int c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
            zcsr_mix_channel* ch = &m->channels[c];
            /* ---- streaming PCM channels ---- */
            if (states[c] != ZCSR_MIX_CH_ACTIVE) continue;
            if (atomic_load_explicit(&ch->is_stream, memory_order_acquire)) {
                unsigned int w, r, avail, idx;
                int vol;
                if (atomic_load_explicit(&ch->stream_paused, memory_order_acquire)) continue;
                w = atomic_load_explicit(&ch->stream_write, memory_order_acquire);
                r = atomic_load_explicit(&ch->stream_read, memory_order_relaxed);
                avail = w - r;
                if (avail == 0) continue;  /* underrun: silence */
                idx = (r % ZCSR_MIX_STREAM_FRAMES) * 2u;
                vol = (int)atomic_load_explicit(&ch->stream_volume_q8, memory_order_acquire);
                {
                    int bus_q8 = atomic_load_explicit(&m->bus_gain_q8[ZCSR_MIX_BUS_MUSIC], memory_order_relaxed);
                    int master_q8 = atomic_load_explicit(&m->master_gain_q8, memory_order_relaxed);
                    vol = ((vol * bus_q8) >> 8) * master_q8 >> 8;
                }
                left += (ch->pcm_ring[idx] * vol) >> 8;
                right += (ch->pcm_ring[idx + 1] * vol) >> 8;
                atomic_store_explicit(&ch->stream_read, r + 1, memory_order_release);
                atomic_fetch_add_explicit(&ch->stream_consumed, 1u, memory_order_relaxed);
                continue;
            }
            /* ---- WAV channels ---- */
            zcsr_mix_sound* s;
            uint32_t sample;
            if (states[c] != ZCSR_MIX_CH_ACTIVE) continue;
            if (ch->sound < 0 || ch->sound >= ZCSR_MIX_MAX_SOUNDS) continue;
            s = &m->sounds[ch->sound];
            if (!s->used || s->frames == 0) {
                states[c] = ZCSR_MIX_CH_FREE;
                atomic_store_explicit(&ch->state, ZCSR_MIX_CH_FREE, memory_order_release);
                continue;
            }
            if (ch->frame >= s->frames) {
                if (ch->loop) {
                    ch->frame = 0;
                } else {
                    states[c] = ZCSR_MIX_CH_FREE;
                    atomic_store_explicit(&ch->state, ZCSR_MIX_CH_FREE, memory_order_release);
                    zcsr_mix_finished_push(m, c);
                    continue;
                }
            }
            sample = (s->offset + ch->frame) * 2U;
            {
                int bus_q8 = atomic_load_explicit(&m->bus_gain_q8[ch->bus], memory_order_relaxed);
                int master_q8 = atomic_load_explicit(&m->master_gain_q8, memory_order_relaxed);
                int eff = ((ch->volume_q8 * bus_q8) >> 8) * master_q8 >> 8;
                left  += (m->samples[sample] * eff) >> 8;
                right += (m->samples[sample + 1U] * eff) >> 8;
            }
            ++ch->frame;
        }
        m->mix_buffer[frame * 2U] = zcsr_mix_clamp(left);
        m->mix_buffer[frame * 2U + 1U] = zcsr_mix_clamp(right);
    }
}

#if ZCSR_PLATFORM_IS_WINDOWS
static DWORD WINAPI zcsr_mix_thread_main(LPVOID arg)
#else
static void* zcsr_mix_thread_main(void* arg)
#endif
{
    zcsr_mixer* m = (zcsr_mixer*)arg;

    if (!m) return 0;

    (void)zcsr_mix_backend_reopen(m);

    while (atomic_load_explicit(&m->running, memory_order_acquire)) {
        unsigned pending_flags;
        int state;
        bool retry;
        bool need_rebuild;

        pending_flags = zcsr_mix_device_take_pending(m);
        state = atomic_load_explicit(
            &m->device_state, memory_order_acquire);

        if (pending_flags != 0U &&
            state == ZCSR_MIX_DEVICE_RUNNING) {
            int expected = ZCSR_MIX_DEVICE_RUNNING;

            (void)atomic_compare_exchange_strong_explicit(
                &m->device_state,
                &expected,
                ZCSR_MIX_DEVICE_CHANGE_PENDING,
                memory_order_acq_rel,
                memory_order_acquire);

            state = atomic_load_explicit(
                &m->device_state, memory_order_acquire);
        }

        retry = (state == ZCSR_MIX_DEVICE_RECOVERY_PENDING);
        need_rebuild =
            retry ||
            (pending_flags != 0U &&
             state == ZCSR_MIX_DEVICE_CHANGE_PENDING);

        if (need_rebuild) {
            bool close_ok;
            bool open_ok = false;

            if (retry && !zcsr_mix_device_retry_backoff(m)) {
                break;
            }

            if (!atomic_load_explicit(
                    &m->running, memory_order_acquire)) {
                break;
            }

            if (!zcsr_mix_device_begin_rebuild(
                    m, pending_flags, retry)) {
                continue;
            }

            close_ok = zcsr_mix_backend_close_ex_core(m);

            if (close_ok &&
                atomic_load_explicit(
                    &m->running, memory_order_acquire)) {
                open_ok = zcsr_mix_backend_reopen(m);
            }

            if (!atomic_load_explicit(
                    &m->running, memory_order_acquire)) {
                break;
            }

            if (open_ok) {
                zcsr_mix_device_rebuild_succeeded(m);
            } else {
                zcsr_mix_device_rebuild_failed(m);
            }

            continue;
        }

        zcsr_mix_drain_commands(m);
        zcsr_mix_render_period(m);
        zcsr_mix_backend_write(
            &m->backend,
            m->mix_buffer,
            ZCSR_MIX_PERIOD_FRAMES);

        /* Per-period platform hook: Linux pacing and /proc/asound/cards poll;
         * a no-op on every other backend. */
        zcsr_mix_backend_period_tick(m);
    }

    zcsr_mix_drain_commands(m);

#if !ZCSR_PLATFORM_IS_ANDROID
    /* Android closes its AAudio stream after the join in zcsr_mix_stop;
     * other backends release resources at worker exit. */
    (void)zcsr_mix_backend_close_ex_core(m);
#endif

    return 0;
}

zcsr_mixer* zcsr_mix_start(void) {
    for (int i = 0; i < ZCSR_MIX_POOL; ++i) {
        zcsr_mixer* m = &g_mix_pool[i];

        if (m->in_use) continue;

        memset(m, 0, sizeof(*m));
        m->in_use = true;

        atomic_init(&m->running, true);
        atomic_init(&m->cmd_head, 0U);
        atomic_init(&m->cmd_tail, 0U);
        atomic_init(&m->finished_head, 0U);
        atomic_init(&m->finished_tail, 0U);
        atomic_init(&m->master_gain_q8, 256);
        for (int b = 0; b < ZCSR_MIX_BUS_COUNT; ++b) atomic_init(&m->bus_gain_q8[b], 256);

        /* New device-state atomics must be explicitly initialized. */
        atomic_init(&m->device_state, ZCSR_MIX_DEVICE_RUNNING);
        atomic_init(&m->device_pending_flags, 0U);
        atomic_flag_clear(&m->device_callback_lock);

        m->device_recovery_after_loss = false;
        m->device_cb = NULL;
        m->device_user = NULL;

        for (int c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
            atomic_store(&m->channels[c].state, ZCSR_MIX_CH_FREE);
            m->channels[c].sound = -1;
        }

        /* Per-backend slot preparation: ring/atomic init and any pre-thread
         * stream open. Returns false if the slot must be abandoned. */
        if (!zcsr_mix_backend_prepare(m)) {
            memset(m, 0, sizeof(*m));
            return 0;
        }

#if ZCSR_PLATFORM_IS_WINDOWS
        m->thread = CreateThread(0, 0, zcsr_mix_thread_main, m, 0, 0);
        m->thread_started = m->thread != 0;
#else
        m->thread_started =
            pthread_create(&m->thread, 0, zcsr_mix_thread_main, m) == 0;
#endif

        if (!m->thread_started) {
            zcsr_mix_backend_spawn_failed(m);
            memset(m, 0, sizeof(*m));
            return 0;
        }

        /* Post-spawn backend steps (Android prefill + request_start); the
         * hook joins and releases the stream itself on failure. */
        if (!zcsr_mix_backend_after_spawn(m)) {
            memset(m, 0, sizeof(*m));
            return 0;
        }

        g_active_mixer = m;
        return m;
    }

    return 0;
}

void zcsr_mix_stop(zcsr_mixer* m) {
    if (!m || !m->in_use) return;

    atomic_store_explicit(
        &m->running, false, memory_order_release);

    if (m->thread_started) {
#if ZCSR_PLATFORM_IS_WINDOWS
        WaitForSingleObject(m->thread, INFINITE);
        CloseHandle(m->thread);
#else
        pthread_join(m->thread, 0);
#endif
    }

    /* Backend teardown that must run after the worker has been joined
     * (Android stream/library release). */
    zcsr_mix_backend_post_join(m);

    if (g_active_mixer == m) {
        g_active_mixer = 0;
    }

    if (zcsr_mix_backend_quarantined(m)) {
        /*
         * A CoreAudio listener could not be unregistered. Do not allow this
         * mixer slot or its atomic callback context to be reused.
         * The slot deliberately remains in_use; the rest of the pool is
         * unaffected if another slot is available.
         */
        m->thread_started = false;
        zcsr_mix_set_device_callback(m, NULL, NULL);
        return;
    }

    /*
     * The worker has exited, so callback state, pending flags, platform
     * snapshot, and platform notification bookkeeping can now be cleared
     * along with the original mixer state.
     */
    memset(m, 0, sizeof(*m));
}

bool zcsr_mix_register_wav(zcsr_mixer* m, const char* id, const char* wav_path) {
    if (!m || !id || !wav_path) return false;
    if (zcsr_mix_find_sound(m, id) >= 0) {
        ZCSR_LOG_WARN("audiomix", "register_wav: id '%s' already registered", id);
        return false;
    }
    for (int i = 0; i < ZCSR_MIX_MAX_SOUNDS; ++i) {
        zcsr_mix_sound candidate = { 0 };
        if (m->sounds[i].used) continue;
        if (!zcsr_mix_copy(candidate.id, sizeof candidate.id, id)) {
            ZCSR_LOG_ERROR("audiomix", "register_wav: invalid id '%s'", id);
            return false;
        }
        if (!zcsr_mix_load_wav(m, &candidate, wav_path)) {
            ZCSR_LOG_ERROR("audiomix", "register_wav: load failed for id '%s' (%s)", id, wav_path);
            return false;
        }
        candidate.used = true;
        m->sounds[i] = candidate;
        return true;
    }
    ZCSR_LOG_ERROR("audiomix", "register_wav: sound pool full (max %d)", ZCSR_MIX_MAX_SOUNDS);
    return false;
}

bool zcsr_mix_set_master_gain(zcsr_mixer* m, float gain) {
    if (!m || !isfinite(gain) || gain < 0.0f || gain > 1.0f) return false;
    atomic_store_explicit(&m->master_gain_q8, zcsr_mix_vol_to_q8(gain), memory_order_release);
    return true;
}

bool zcsr_mix_set_bus_gain(zcsr_mixer* m, int bus, float gain) {
    if (!m || bus < 0 || bus >= ZCSR_MIX_BUS_COUNT) return false;
    if (!isfinite(gain) || gain < 0.0f || gain > 1.0f) return false;
    atomic_store_explicit(&m->bus_gain_q8[bus], zcsr_mix_vol_to_q8(gain), memory_order_release);
    return true;
}

int zcsr_mix_play(zcsr_mixer* m, const char* id, float volume, bool loop) {
    return zcsr_mix_play_ex(m, id, volume, loop, ZCSR_MIX_BUS_SFX);
}

int zcsr_mix_play_ex(zcsr_mixer* m, const char* id, float volume, bool loop, int bus) {
    int sound = zcsr_mix_find_sound(m, id);
    zcsr_mix_cmd cmd;
    if (!m || sound < 0) return -1;
    /* Reject non-finite volume up front: NaN/Inf must not reach the Q8
     * quantization, and must not leave any channel state touched. */
    if (!isfinite(volume)) return -1;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    if (bus < 0 || bus >= ZCSR_MIX_BUS_COUNT) bus = ZCSR_MIX_BUS_SFX;
    for (int c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
        int expected = ZCSR_MIX_CH_FREE;
        if (atomic_load_explicit(&m->channels[c].is_stream, memory_order_acquire)) continue;
        if (!atomic_compare_exchange_strong(&m->channels[c].state, &expected, ZCSR_MIX_CH_RESERVED)) continue;
        cmd = (zcsr_mix_cmd){ ZCSR_MIX_CMD_PLAY, c, sound, volume, loop, bus, { 0 } };
        if (!zcsr_mix_ring_push(m, &cmd)) {
            atomic_store(&m->channels[c].state, ZCSR_MIX_CH_FREE);
            return -1;
        }
        return c;
    }
    return -1;
}

bool zcsr_mix_stop_channel(zcsr_mixer* m, int channel) {
    zcsr_mix_cmd cmd;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return false;
    cmd = (zcsr_mix_cmd){ ZCSR_MIX_CMD_STOP_CHANNEL, channel, -1, 0.0f, false, ZCSR_MIX_BUS_SFX, { 0 } };
    return zcsr_mix_ring_push(m, &cmd);
}

bool zcsr_mix_slot_play(const char* payload) {
    return g_active_mixer && zcsr_mix_play(g_active_mixer, payload, 1.0f, false) >= 0;
}

bool zcsr_mix_slot_stop(const char* payload) {
    zcsr_mix_cmd cmd;
    if (!g_active_mixer || !zcsr_mix_copy(cmd.id, sizeof cmd.id, payload)) return false;
    cmd.type = ZCSR_MIX_CMD_STOP_ID;
    cmd.channel = -1;
    cmd.sound = -1;
    cmd.volume = 0.0f;
    cmd.loop = false;
    return zcsr_mix_ring_push(g_active_mixer, &cmd);
}

size_t zcsr_mix_poll_finished(zcsr_mixer* m, int* out, size_t cap) {
    size_t n = 0;
    if (!m || !out) return 0;
    while (n < cap) {
        unsigned head = atomic_load_explicit(&m->finished_head, memory_order_relaxed);
        unsigned tail = atomic_load_explicit(&m->finished_tail, memory_order_acquire);
        if (head == tail) break;
        out[n++] = m->finished[head];
        atomic_store_explicit(&m->finished_head, (head + 1U) % ZCSR_MIX_FINISHED_CAP, memory_order_release);
    }
    return n;
}

/* ===========================================================================================
 * Streaming PCM channel API (additive)
 * =========================================================================================== */

int zcsr_mix_attach_stream(zcsr_mixer* m) {
    int c;
    if (!m) return -1;
    for (c = 0; c < ZCSR_MIX_CHANNELS; ++c) {
        zcsr_mix_channel* ch = &m->channels[c];
        int expected = ZCSR_MIX_CH_FREE;
        /* A channel that still holds stream ownership (including one stopped
         * but not yet detached) stays reserved for its stream; only detach can
         * release it after the producer has joined. Never reuse it here. */
        if (atomic_load_explicit(&ch->is_stream, memory_order_acquire)) continue;
        if (!atomic_compare_exchange_strong_explicit(&ch->state, &expected, ZCSR_MIX_CH_RESERVED,
                                                      memory_order_acq_rel, memory_order_acquire))
            continue;
        atomic_store_explicit(&ch->is_stream, true, memory_order_release);
        atomic_store_explicit(&ch->stream_reserved, true, memory_order_release);
        atomic_store_explicit(&ch->stream_paused, false, memory_order_release);
        atomic_store_explicit(&ch->stream_volume_q8, 256u, memory_order_release);
        atomic_store_explicit(&ch->stream_write, 0u, memory_order_release);
        atomic_store_explicit(&ch->stream_read, 0u, memory_order_release);
        atomic_store_explicit(&ch->stream_consumed, 0u, memory_order_release);
        atomic_store_explicit(&ch->state, ZCSR_MIX_CH_ACTIVE, memory_order_release);
        return c;
    }
    return -1;
}

size_t zcsr_mix_feed_stream(zcsr_mixer* m, int channel,
                             const int16_t* pcm, size_t frames) {
    zcsr_mix_channel* ch;
    unsigned int w, r, space, n, i;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS || !pcm) return 0;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return 0;
    if (!atomic_load_explicit(&ch->stream_reserved, memory_order_acquire)) return 0;
    /* Hardening gate: a channel that has been stopped (state FREE) but still
     * holds stream ownership must not accept new PCM. This does NOT replace
     * the producer-join contract: the producer thread itself must still stop
     * and be joined before zcsr_mix_stream_detach(); this gate only refuses
     * writes into a parked channel and is not a quiesce/epoch synchronization. */
    if (atomic_load_explicit(&ch->state, memory_order_acquire) != ZCSR_MIX_CH_ACTIVE) return 0;
    w = atomic_load_explicit(&ch->stream_write, memory_order_relaxed);
    r = atomic_load_explicit(&ch->stream_read, memory_order_acquire);
    space = ZCSR_MIX_STREAM_FRAMES - (w - r);
    n = (unsigned int)(frames < space ? frames : space);
    for (i = 0; i < n; ++i) {
        unsigned idx = ((w + i) % ZCSR_MIX_STREAM_FRAMES) * 2u;
        ch->pcm_ring[idx + 0] = pcm[i * 2 + 0];
        ch->pcm_ring[idx + 1] = pcm[i * 2 + 1];
    }
    atomic_store_explicit(&ch->stream_write, w + n, memory_order_release);
    return n;
}

bool zcsr_mix_stream_set_volume(zcsr_mixer* m, int channel, float volume) {
    zcsr_mix_channel* ch;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return false;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return false;
    /* Non-finite volume is rejected without touching the stored Q8 gain. */
    if (!isfinite(volume)) return false;
    atomic_store_explicit(&ch->stream_volume_q8,
                           (unsigned int)zcsr_mix_vol_to_q8(volume),
                           memory_order_release);
    return true;
}

bool zcsr_mix_stream_set_paused(zcsr_mixer* m, int channel, bool paused) {
    zcsr_mix_channel* ch;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return false;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return false;
    atomic_store_explicit(&ch->stream_paused, paused, memory_order_release);
    return true;
}

uint64_t zcsr_mix_stream_consumed_frames(const zcsr_mixer* m, int channel) {
    const zcsr_mix_channel* ch;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return 0;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return 0;
    return (uint64_t)atomic_load_explicit(&ch->stream_consumed, memory_order_acquire);
}

bool zcsr_mix_stream_flush(zcsr_mixer* m, int channel) {
    zcsr_mix_channel* ch;
    unsigned int w;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return false;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return false;
    w = atomic_load_explicit(&ch->stream_write, memory_order_acquire);
    atomic_store_explicit(&ch->stream_read, w, memory_order_release);
    return true;
}

bool zcsr_mix_stream_detach(zcsr_mixer* m, int channel) {
    zcsr_mix_channel* ch;
    if (!m || channel < 0 || channel >= ZCSR_MIX_CHANNELS) return false;
    ch = &m->channels[channel];
    if (!atomic_load_explicit(&ch->is_stream, memory_order_acquire)) return false;
    /* Only detach releases stream ownership; the caller must already have
     * joined the stream producer thread. */
    zcsr_mix_release_stream(ch);
    atomic_store_explicit(&ch->state, ZCSR_MIX_CH_FREE, memory_order_release);
    ch->sound = -1;
    return true;
}
