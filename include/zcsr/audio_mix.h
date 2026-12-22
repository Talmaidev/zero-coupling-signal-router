#ifndef ZCSR_AUDIO_MIX_H
#define ZCSR_AUDIO_MIX_H
/* multi-channel WAV mixer. NEW module; COEXISTS with the single-stream
 * zcsr/audio.h (does not change/break it). 16 software channels, one dedicated audio thread,
 * lock-free command/PCM rings. Backend: Win WASAPI / Linux PipeWire or ALSA (whichever
 * CMake found at build time) / Android AAudio (API 26+, dynamically loaded). On Linux
 * without either, or on any other unsupported platform, the mixer keeps its contract
 * but opens no output device: start() succeeds and playback is consumed by the silent
 * fallback, so callers must treat the absence of audio as a known backend capability,
 * not as a mixer failure.
 * Implementer: modules/audiomix. Signals-friendly: audio_play / audio_finished.
 * Fixed pools; no runtime heap for mixer/sample/PCM storage. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { ZCSR_MIX_CHANNELS = 16 };

/*
 * Thread-affinity contract
 * ------------------------
 * The command ring behind this mixer is SPSC: the main-loop thread is the
 * sole producer and the mixer worker thread is the sole consumer. The entry
 * points are grouped below accordingly; calling a group from the wrong thread
 * is a contract violation, not a supported configuration.
 *
 * Main-loop control entry points (the command-ring producers among them push
 * onto the SPSC command ring): zcsr_mix_start, zcsr_mix_stop,
 * zcsr_mix_register_wav, zcsr_mix_play, zcsr_mix_play_ex,
 * zcsr_mix_stop_channel, zcsr_mix_slot_play, zcsr_mix_slot_stop,
 * zcsr_mix_attach_stream.
 *
 * Stream data plane (atomic channel fields; they do not touch the command
 * ring):
 *   - zcsr_mix_feed_stream: at most one producer thread at any time. In
 *     threaded mode that is the single decoder thread; in non-threaded mode
 *     it is the host main loop. Two threads must never feed the same channel
 *     concurrently.
 *   - zcsr_mix_stream_flush: resets only the stream read/write atomics. It
 *     may be called by the stream producer thread (decoder thread or host
 *     pump loop), or by the main-loop thread after the producer has been
 *     joined; it must not race the producer.
 *   - zcsr_mix_stream_set_volume, zcsr_mix_stream_set_paused,
 *     zcsr_mix_stream_consumed_frames: plain atomic read/write only; callable
 *     from either the main-loop thread or that single producer thread.
 *
 * Main-loop thread, and only after the stream producer has stopped:
 * zcsr_mix_stream_detach (releases the stream channel; call after the decoder
 * thread has exited), zcsr_mix_poll_finished (consumer side of the finished
 * ring).
 *
 * The gain/bus/device series (set_master_gain, set_bus_gain,
 * set_output_device, get_output_device, list_output_devices,
 * set_device_callback) are main-loop-thread entry points.
 */

typedef struct zcsr_mixer zcsr_mixer; /* opaque; owns the audio thread + device */

/* Name of the compiled output backend: "wasapi", "waveout", "pipewire",
 * "alsa", "aaudio", "audiounit", or "silent". Diagnostic only. */
const char* zcsr_audiomix_backend_name(void);

/* True when this build has a real output backend compiled in: Win WASAPI/waveOut,
 * macOS AudioUnit, Android AAudio, Linux PipeWire, or Linux ALSA. False means
 * zcsr_mix_start still runs the mixer/thread contract but consumes periods
 * silently. Query only; never required to enable audio. */
bool        zcsr_mix_output_supported(void);

zcsr_mixer* zcsr_mix_start(void);       /* spawn audio thread + open output device. NULL on fail. Main-loop thread. */
void        zcsr_mix_stop(zcsr_mixer*); /* stop playback + join thread + close device. Main-loop thread. */

/*
 * Audio output-device lifecycle events.
 *
 * Notifications are dispatched by the mixer worker, not by a platform
 * notification callback or a real-time audio callback.
 */
typedef enum {
    ZCSR_AUDIO_DEVICE_LOST = 0,
    ZCSR_AUDIO_DEVICE_CHANGED = 1,
    ZCSR_AUDIO_DEVICE_RECOVERED = 2
} zcsr_audio_device_event;

/*
 * Called on the mixer worker thread.
 *
 * LOST:
 *   The current output device/stream has been determined to be unavailable.
 *
 * CHANGED:
 *   The output-device configuration changed and the backend was reopened
 *   successfully, without an outstanding LOST recovery cycle.
 *
 * RECOVERED:
 *   The backend reopened successfully after a LOST event.
 *
 * The callback must not synchronously stop or destroy the same mixer,
 * because doing so may attempt to join the current worker thread.
 */
typedef void (*zcsr_audio_device_fn)(
    zcsr_mixer *mixer,
    zcsr_audio_device_event event,
    void *user
);

/*
 * Register, replace, or unregister the output-device callback.
 *
 * A later registration replaces the previous callback and user pointer.
 * Passing callback == NULL unregisters the callback and clears its user
 * pointer. Registration does not invoke the callback immediately.
 *
 * Events are dispatched synchronously on the mixer worker thread.
 */
void zcsr_mix_set_device_callback(
    zcsr_mixer *mixer,
    zcsr_audio_device_fn callback,
    void *user
);

/* Register a WAV (PCM 16-bit 44100 Hz mono/stereo) under an id (no path in play calls/signals).
 * Main-loop thread. */
bool        zcsr_mix_register_wav(zcsr_mixer*, const char* id, const char* wav_path);

/* Play a registered sound on a free channel. Returns channel 0..15, or -1 (no free channel /
 * unknown id). volume 0..1; loop repeats until stopped. Non-blocking (posts to the audio thread).
 * Main-loop thread. */
/* Volume bus: each channel belongs to one bus; at mix time, clip volume × bus
 * gain × master gain. There are three buses: SFX, Music, and Voice (see the
 * enum below); bus gain and master gain are controlled separately.
 *
 * 音量总线：每路通道属于一条总线，mix 时 clip volume × bus gain × master gain。
 * 共三条总线：SFX、Music、Voice（见下枚举）；总线增益与主增益分别控制。 */
typedef enum {
    ZCSR_MIX_BUS_SFX = 0,     /* sound effects, UI / 音效、UI */
    ZCSR_MIX_BUS_MUSIC = 1,   /* streamed music / 流式音乐 */
    ZCSR_MIX_BUS_VOICE = 2,   /* dialogue / voice / 对白 / 语音 */
    ZCSR_MIX_BUS_COUNT = 3
} zcsr_mix_bus;

int         zcsr_mix_play(zcsr_mixer*, const char* id, float volume, bool loop);
/* Play with bus assignment; zcsr_mix_play is equivalent to
 * bus=ZCSR_MIX_BUS_SFX.
 * 带总线归属的播放；zcsr_mix_play 等价于 bus=ZCSR_MIX_BUS_SFX。 */
int         zcsr_mix_play_ex(zcsr_mixer*, const char* id, float volume, bool loop, int bus);
/* 0..1; invalid arguments (including non-finite values such as NaN / Inf)
 * return false and do not change the existing value.
 * 0..1；非法入参（含 NaN / Inf 等非有限值）返回 false，不改已有值。 */
bool        zcsr_mix_set_master_gain(zcsr_mixer*, float gain);
bool        zcsr_mix_set_bus_gain(zcsr_mixer*, int bus, float gain);

/* Enumerate output devices (data source for the settings page Output Device).
 * id is an opaque endpoint ID, name is the system-friendly name, and is_default
 * marks the current default device. Returns the number written; backends without
 * enumeration support return 0.
 *
 * 输出设备枚举（设置页 Output Device 的数据源）。
 * id 是不透明端点 ID，name 是系统友好名；is_default 标记当前默认设备。
 * 返回写入条数；不支持枚举的后端返回 0。 */
#define ZCSR_MIX_DEVICE_ID_CAP   256
#define ZCSR_MIX_DEVICE_NAME_CAP 128
typedef struct {
    char id[ZCSR_MIX_DEVICE_ID_CAP];
    char name[ZCSR_MIX_DEVICE_NAME_CAP];
    int  is_default;
} zcsr_mix_device_info;

int         zcsr_mix_list_output_devices(zcsr_mix_device_info* out, int max);
/* Switch the output endpoint (id comes from zcsr_mix_list_output_devices;
 * NULL/"" restores the system default). A running mixer closes and rebuilds its
 * backend stream; on failure it retries on the next tick.
 *
 * 切换输出端点（id 来自 zcsr_mix_list_output_devices；NULL/"" 恢复系统默认）。
 * 已运行的 mixer 会关闭并重建后端流；失败下次 tick 会继续重试。 */
bool        zcsr_mix_set_output_device(zcsr_mixer*, const char* endpoint_id);
/* Currently requested endpoint id (empty string = system default), used for
 * settings-page echo.
 * 当前请求的端点 id（空串=系统默认），用于设置页回显。 */
const char* zcsr_mix_get_output_device(const zcsr_mixer*);
/* Stop one channel by index: this only stops sounding (silences the channel
 * and parks its state in FREE). It does NOT release a stream reservation: for
 * a stream channel the is_stream flag and the stream ring read/write position
 * are preserved, so the channel stays unavailable to zcsr_mix_attach_stream
 * until zcsr_mix_stream_detach() releases it after the producer has joined.
 * Returns false if the stop command could not be pushed onto the command ring;
 * callers may ignore the result. Main-loop thread. */
bool        zcsr_mix_stop_channel(zcsr_mixer*, int channel);

/* Slots to connect to a zcsr/signal.h router (zcsr_slot_fn shape). payload = sound id.
 * Operate on the module-owned active mixer (like zcsr_audio_slot_*). They read that
 * module-owned active mixer and may only be called on the main-loop thread. */
bool        zcsr_mix_slot_play(const char* payload);   /* connect to "PLAY_SOUND" */
bool        zcsr_mix_slot_stop(const char* payload);   /* connect to "STOP_SOUND" (by id) */

/* Drain channels that finished since the last call (the audio thread marks them). Returns the
 * count written into out[] (capped at cap) — lets the caller emit audio_finished(channel).
 * Main-loop thread; consumer side of the finished ring. */
size_t      zcsr_mix_poll_finished(zcsr_mixer*, int* out, size_t cap);

/* ---- Streaming PCM channels (additive) ----
 * A stream channel accepts raw int16 stereo PCM from the caller (e.g. a music decoder thread)
 * and mixes it alongside WAV channels. Stream and WAV modes are mutually exclusive per channel. */

/* Reserve a free channel for streaming. Returns channel 0..15, or -1 (none free).
 * Main-loop thread. */
int         zcsr_mix_attach_stream(zcsr_mixer*);

/* Feed PCM into a stream channel (non-blocking). Returns actual frames accepted.
 * pcm is interleaved stereo int16 (frames * 2 samples). At most one producer
 * thread at a time: the decoder thread in threaded mode, the host main loop in
 * non-threaded mode; never two threads feeding the same channel concurrently. */
size_t      zcsr_mix_feed_stream(zcsr_mixer*, int channel,
                                 const int16_t* pcm, size_t frames);

/* Atomic read/write only; callable from the main-loop thread or the single producer thread. */
bool        zcsr_mix_stream_set_volume(zcsr_mixer*, int channel, float volume);
/* Atomic read/write only; callable from the main-loop thread or the single producer thread. */
bool        zcsr_mix_stream_set_paused(zcsr_mixer*, int channel, bool paused);

/* Frames consumed by the mixer since attach (monotonic, 64-bit; does not wrap
 * across realistic session lengths). Atomic read only; callable from the
 * main-loop thread or the producer thread. */
uint64_t    zcsr_mix_stream_consumed_frames(const zcsr_mixer*, int channel);

/* Discard all buffered PCM in a stream channel. Touches only stream read/write
 * atomics; callable by the producer thread (decoder thread or host pump loop),
 * or by the main-loop thread after the producer has been joined; never race it. */
bool        zcsr_mix_stream_flush(zcsr_mixer*, int channel);

/* Release a stream channel back to the free pool. This is the ONLY release
 * point for stream ownership (is_stream / reservation / ring position);
 * zcsr_mix_stop_channel only silences and never releases.
 *
 * CALLER CONTRACT (this function does NOT verify or enforce it): before
 * calling zcsr_mix_stream_detach the stream producer thread MUST have stopped
 * and been joined. Detach trusts the caller's lifecycle; it does not wait for
 * or detect a still-running producer.
 *
 * Consequence of violating this contract: detaching while the producer is
 * still alive races the producer's feed/flush atomics and PCM-ring writes
 * against the ownership reset performed here. That is a data race and
 * undefined behavior — the producer may keep writing into a channel that has
 * already been handed back to zcsr_mix_attach_stream. There is no in-function
 * recovery for this; stop the producer, join it, and only then detach.
 * Main-loop thread. */
bool        zcsr_mix_stream_detach(zcsr_mixer*, int channel);

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_AUDIO_MIX_H */
