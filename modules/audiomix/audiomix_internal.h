#include "zcsr/platform_predicates.h"
/* audiomix_internal.h — shared private types for the audio mixer core and its
 * per-backend leaf translation units.
 *
 * The public contract lives in zcsr/audio_mix.h and is untouched here. This
 * header only carries module-private state and the core <-> backend leaf
 * contract. Exactly one backend leaf TU is linked per build; the core binds
 * the entry points at link time, so the mix hot path never consults a
 * dispatch table.
 */
#ifndef ZCSR_AUDIOMIX_INTERNAL_H
#define ZCSR_AUDIOMIX_INTERNAL_H

#include "zcsr/audio_mix.h"
#include "zcsr/thread.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if ZCSR_PLATFORM_IS_ANDROID
#include <aaudio/AAudio.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>

typedef aaudio_result_t (*zcsr_aaudio_create_builder_fn)(AAudioStreamBuilder**);
typedef void (*zcsr_aaudio_builder_direction_fn)(AAudioStreamBuilder*, aaudio_direction_t);
typedef void (*zcsr_aaudio_builder_format_fn)(AAudioStreamBuilder*, aaudio_format_t);
typedef void (*zcsr_aaudio_builder_int_fn)(AAudioStreamBuilder*, int32_t);
typedef void (*zcsr_aaudio_builder_performance_fn)(AAudioStreamBuilder*, aaudio_performance_mode_t);
typedef void (*zcsr_aaudio_builder_sharing_fn)(AAudioStreamBuilder*, aaudio_sharing_mode_t);
typedef void (*zcsr_aaudio_data_callback_set_fn)(
    AAudioStreamBuilder*, AAudioStream_dataCallback, void*);
typedef void (*zcsr_aaudio_error_callback_set_fn)(
    AAudioStreamBuilder*, AAudioStream_errorCallback, void*);
typedef aaudio_result_t (*zcsr_aaudio_open_stream_fn)(AAudioStreamBuilder*, AAudioStream**);
typedef void (*zcsr_aaudio_delete_builder_fn)(AAudioStreamBuilder*);
typedef aaudio_result_t (*zcsr_aaudio_stream_action_fn)(AAudioStream*);
typedef aaudio_result_t (*zcsr_aaudio_close_stream_fn)(AAudioStream*);
typedef union {
    void* obj;
    zcsr_aaudio_create_builder_fn create_builder;
    zcsr_aaudio_builder_direction_fn set_direction;
    zcsr_aaudio_builder_format_fn set_format;
    zcsr_aaudio_builder_int_fn set_channel_count;
    zcsr_aaudio_builder_int_fn set_sample_rate;
    zcsr_aaudio_builder_performance_fn set_performance_mode;
    zcsr_aaudio_builder_sharing_fn set_sharing_mode;
    zcsr_aaudio_data_callback_set_fn set_data_callback;
    zcsr_aaudio_error_callback_set_fn set_error_callback;
    zcsr_aaudio_open_stream_fn open_stream;
    zcsr_aaudio_delete_builder_fn delete_builder;
    zcsr_aaudio_stream_action_fn request_start;
    zcsr_aaudio_stream_action_fn request_stop;
    zcsr_aaudio_close_stream_fn close_stream;
} zcsr_aaudio_sym;
typedef struct {
    zcsr_aaudio_create_builder_fn create_builder;
    zcsr_aaudio_builder_direction_fn set_direction;
    zcsr_aaudio_builder_format_fn set_format;
    zcsr_aaudio_builder_int_fn set_channel_count;
    zcsr_aaudio_builder_int_fn set_sample_rate;
    zcsr_aaudio_builder_performance_fn set_performance_mode;
    zcsr_aaudio_builder_sharing_fn set_sharing_mode;
    zcsr_aaudio_data_callback_set_fn set_data_callback;
    zcsr_aaudio_error_callback_set_fn set_error_callback;
    zcsr_aaudio_open_stream_fn open_stream;
    zcsr_aaudio_delete_builder_fn delete_builder;
    zcsr_aaudio_stream_action_fn request_start;
    zcsr_aaudio_stream_action_fn request_stop;
    zcsr_aaudio_close_stream_fn close_stream;
} zcsr_aaudio_api;
#elif ZCSR_PLATFORM_IS_MACOS
#include <AudioToolbox/AudioToolbox.h>
#include <AudioUnit/AudioUnit.h>
#include <CoreAudio/CoreAudio.h>
#include <pthread.h>
#include <time.h>
#elif ZCSR_PLATFORM_IS_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define CINTERFACE
#include <initguid.h>
#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmsystem.h>
#include <limits.h>
#include <wchar.h>
#elif ZCSR_PLATFORM_IS_LINUX
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(ZCSR_AUDIO_BACKEND_PIPEWIRE)
#include <pipewire/pipewire.h>
#include <spa/utils/ringbuffer.h>

enum {
    ZCSR_PW_RING_FRAMES = 2048,   /* 4 periods of 512 frames */
    ZCSR_PW_RING_SAMPLES = 4096,  /* stereo int32 samples */
};

/* PipeWire backend state — embedded in zcsr_mix_backend (zero heap). */
typedef struct {
    struct pw_thread_loop* loop;
    struct pw_context* context;
    struct pw_core* core;
    struct pw_stream* stream;
    struct spa_hook stream_listener;

    /* SPSC ring: mixer thread writes, PipeWire process thread reads. */
    struct spa_ringbuffer ring;
    int32_t ring_data[ZCSR_PW_RING_SAMPLES];
    int32_t mix_scratch[1024];  /* PERIOD_FRAMES(512) * 2 channels */

    bool stream_connected;
    bool core_connected;
} zcsr_pw_backend;
#elif defined(ZCSR_AUDIO_BACKEND_ALSA)
#include <alsa/asoundlib.h>
#endif
#endif

enum {
    ZCSR_MIX_RATE = 44100,
    ZCSR_MIX_PERIOD_FRAMES = 512,
    ZCSR_MIX_POOL = 1,
    ZCSR_MIX_MAX_SOUNDS = 32,
    ZCSR_MIX_ID_CAP = 64,
    ZCSR_MIX_CMD_CAP = 128,
    ZCSR_MIX_FINISHED_CAP = 128,
    ZCSR_MIX_STREAM_FRAMES = 4096,  /* per-channel stream PCM ring capacity (frames, stereo) */
    ZCSR_MIX_SAMPLE_FRAMES = ZCSR_MIX_RATE * 20
};

enum {
    ZCSR_MIX_CH_FREE = 0,
    ZCSR_MIX_CH_RESERVED = 1,
    ZCSR_MIX_CH_ACTIVE = 2
};

enum {
    ZCSR_MIX_DEVICE_RUNNING = 0,
    ZCSR_MIX_DEVICE_CHANGE_PENDING = 1,
    ZCSR_MIX_DEVICE_REBUILDING = 2,
    ZCSR_MIX_DEVICE_RECOVERY_PENDING = 3
};

enum {
    ZCSR_MIX_DEVICE_PENDING_LOST = 1U << 0,
    ZCSR_MIX_DEVICE_PENDING_CHANGED = 1U << 1
};

#define ZCSR_MIX_DEVICE_PENDING_MASK \
    (ZCSR_MIX_DEVICE_PENDING_LOST | \
     ZCSR_MIX_DEVICE_PENDING_CHANGED)

typedef enum {
    ZCSR_MIX_CMD_PLAY = 1,
    ZCSR_MIX_CMD_STOP_CHANNEL = 2,
    ZCSR_MIX_CMD_STOP_ID = 3
} zcsr_mix_cmd_type;

typedef struct {
    bool used;
    char id[ZCSR_MIX_ID_CAP];
    uint32_t offset;
    uint32_t frames;
} zcsr_mix_sound;

typedef struct {
    atomic_int state;
    int sound;
    uint32_t frame;
    float volume;     /* public-facing, set from API */
    int32_t volume_q8; /* Q8 fixed-point (0..256), precomputed in apply_cmd for render hot path */
    int bus;          /* 0=SFX 1=Music 2=Voice */
    bool loop;
    /* ---- streaming PCM fields (additive) ---- */
    _Atomic bool is_stream;
    _Atomic bool stream_reserved;
    _Atomic bool stream_paused;
    _Atomic unsigned int stream_volume_q8;
    int16_t pcm_ring[ZCSR_MIX_STREAM_FRAMES * 2]; /* stream ring: ZCSR_MIX_STREAM_FRAMES frames * 2 channels */
    /* 64-bit monotonic frame counters: do not wrap across realistic session
     * lengths. Ring distance is write - read (mod 2^64); capacity is far below
     * the modulus so the unsigned subtraction stays correct. */
    _Atomic uint64_t stream_write;      /* monotonic write count (frames) */
    _Atomic uint64_t stream_read;        /* monotonic read count (frames) */
    _Atomic uint64_t stream_consumed;    /* frames consumed by mixer (monotonic) */
} zcsr_mix_channel;

typedef struct {
    zcsr_mix_cmd_type type;
    int channel;
    int sound;
    float volume;
    bool loop;
    int bus;            /* ZCSR_MIX_BUS_* for PLAY */
    char id[ZCSR_MIX_ID_CAP];
} zcsr_mix_cmd;

struct zcsr_mixer;
typedef struct zcsr_mixer zcsr_mixer;

/* Platform output backend.  Exactly one platform branch compiles per build.
 * All platform-private output state lives here so the core TU stays free of
 * platform headers and backend-specific fields. */
typedef struct {
#if ZCSR_PLATFORM_IS_ANDROID
    void* lib;
    AAudioStream* stream;
    zcsr_mixer* owner;
    zcsr_aaudio_api api;
    bool stream_started;
    /* SPSC PCM ring: mixer thread produces; platform output callback consumes. */
    atomic_uint pcm_head;
    atomic_uint pcm_tail;
    /* Used by Android startup only; macOS initializes it but does not gate start. */
    atomic_bool pcm_prefilled;
    atomic_uint pcm_underruns;
    int16_t pcm_ring[4096U * 2U];
#elif ZCSR_PLATFORM_IS_MACOS
    AudioComponentInstance output_unit;
    zcsr_mixer* owner;
    bool output_unit_initialized;
    bool output_unit_started;
    bool default_output_listener_registered;
    /* CoreAudio property-listener lifecycle; all storage stays in the mixer pool. */
    atomic_uint mac_listener_callbacks_active;
    atomic_bool mac_listener_accepting;
    atomic_bool mac_listener_removal_failed;
    /* SPSC PCM ring: mixer thread produces; platform output callback consumes. */
    atomic_uint pcm_head;
    atomic_uint pcm_tail;
    atomic_bool pcm_prefilled;
    atomic_uint pcm_underruns;
    int16_t pcm_ring[4096U * 2U];
#elif ZCSR_PLATFORM_IS_WINDOWS
    IMMDeviceEnumerator* enumerator;
    IAudioClient* audio_client;
    IAudioRenderClient* render_client;
    HANDLE event;
    UINT32 buffer_frame_count;
    bool com_initialized;
    DWORD retry_after_tick;
    unsigned timeout_count;
    HWAVEOUT wave_out;
    WAVEHDR wave_hdr;
    HANDLE wave_event;
    bool use_waveout;
    int16_t wave_buffer[ZCSR_MIX_PERIOD_FRAMES * 4 * 2];
    unsigned wave_buffer_frames;
    zcsr_mixer* owner;
    /* Registered IMMNotificationClient implementation; managed by the Win32 leaf. */
    IMMNotificationClient* device_notification_client;
#elif ZCSR_PLATFORM_IS_LINUX
#if defined(ZCSR_AUDIO_BACKEND_PIPEWIRE)
    /* PipeWire backend state embedded directly (zero heap). */
    zcsr_pw_backend pw;
#elif defined(ZCSR_AUDIO_BACKEND_ALSA)
    snd_pcm_t* alsa_pcm;
#endif
    zcsr_mixer* owner;
    /* Fixed-capacity snapshot of /proc/asound/cards; polling lives in the
     * Linux leaf. */
    char device_cards_snapshot[8192];
    size_t device_cards_snapshot_len;
    bool device_cards_snapshot_valid;
    bool device_cards_snapshot_ever_succeeded;
#endif
    bool opened;
} zcsr_mix_backend;

struct zcsr_mixer {
    bool in_use;
    atomic_bool running;
    bool thread_started;
    atomic_int master_gain_q8;
    atomic_int bus_gain_q8[ZCSR_MIX_BUS_COUNT];
    zcsr_mix_sound sounds[ZCSR_MIX_MAX_SOUNDS];
    zcsr_mix_channel channels[ZCSR_MIX_CHANNELS];
    int16_t samples[ZCSR_MIX_SAMPLE_FRAMES * 2];
    uint32_t sample_frames_used;
    /* Command ring: SPSC. The main-loop thread is the only producer (push via
     * the play/stop/slot/attach entry points); the mixer worker thread is the
     * only consumer (pop in drain_commands). Calling play/stop concurrently
     * from a second thread drops commands and can leave a channel stuck in
     * RESERVED. This ring does not cover the stream PCM data plane:
     * feed_stream/flush touch only atomic stream fields, never this ring. */
    zcsr_mix_cmd commands[ZCSR_MIX_CMD_CAP];
    atomic_uint cmd_head;
    atomic_uint cmd_tail;
    int finished[ZCSR_MIX_FINISHED_CAP];
    atomic_uint finished_head;
    atomic_uint finished_tail;
    int16_t mix_buffer[ZCSR_MIX_PERIOD_FRAMES * 2];

    zcsr_mix_backend backend;

    /* Settings-page Output Device: requested endpoint (UTF-8 endpoint ID, empty
     * = system default). backend_open calls GetDevice according to it; switching
     * goes through the device_pending rebuild flow.
     *
     * 设置页 Output Device：请求的端点（UTF-8 端点 ID，空 = 系统默认）。
     * backend_open 按它 GetDevice；切换时走 device_pending 重建流程。 */
    char output_device_id[ZCSR_MIX_DEVICE_ID_CAP];

    /* Device recovery state; platform callbacks only set pending flags. */
    atomic_int device_state;
    atomic_uint device_pending_flags;
    bool device_recovery_after_loss;

    /* Protects the callback/user pair only; never call user code while locked. */
    atomic_flag device_callback_lock;
    zcsr_audio_device_fn device_cb;
    void *device_user;

    zcsr_thread thread;
};

/* ------------------------------------------------------------------ */
/* Low-level backend entry points — exactly one implementation is linked:
 *   - Android:    audiomix_android.c
 *   - Win32:      audiomix_win32.c (WASAPI + waveOut fallback)
 *   - macOS:      audiomix_apple.c
 *   - Linux PW:   audiomix_pipewire.c
 *   - Linux ALSA: audiomix_linux_alsa.c
 *   - Silent:     audiomix_silent.c
 * ------------------------------------------------------------------ */
void zcsr_mix_backend_open(zcsr_mix_backend* b);
void zcsr_mix_backend_close(zcsr_mix_backend* b);
void zcsr_mix_backend_write(zcsr_mix_backend* b, const int16_t* pcm, unsigned frames);

/* Worker/lifecycle hooks bound to the linked backend leaf. Called only from
 * the mixer worker or start/stop paths, never on the render hot path. */
bool zcsr_mix_backend_prepare(zcsr_mixer* m);
bool zcsr_mix_backend_reopen(zcsr_mixer* m);
bool zcsr_mix_backend_released(zcsr_mixer* m);
void zcsr_mix_backend_period_tick(zcsr_mixer* m);
bool zcsr_mix_backend_after_spawn(zcsr_mixer* m);
void zcsr_mix_backend_spawn_failed(zcsr_mixer* m);
void zcsr_mix_backend_post_join(zcsr_mixer* m);
bool zcsr_mix_backend_quarantined(const zcsr_mixer* m);

/* Sleep for one period (~11.6ms at 44100/512).  Implemented in the core TU. */
void zcsr_mix_sleep_period(void);

/* Core recovery helper; backend callbacks publish pending flags through it. */
void zcsr_mix_device_set_pending(zcsr_mixer* m, unsigned int flags);

#endif /* ZCSR_AUDIOMIX_INTERNAL_H */
