/*
 * Private interface between the portable audio core (audio.c) and the
 * platform leaves (audio_win32.c / audio_posix.c).
 *
 * This header includes NO OS header.  Thread/sync primitives and the playback
 * backend live behind the declarations below; the leaf TUs are the only files
 * that see <windows.h>, <mmsystem.h> or <pthread.h>.
 */
#ifndef ZCSR_AUDIO_INTERNAL_H
#define ZCSR_AUDIO_INTERNAL_H

#include "zcsr/audio.h"
#include "zcsr/thread.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    ZCSR_AUDIO_POOL = 2,
    ZCSR_AUDIO_MAX_SOUNDS = 16,
    ZCSR_AUDIO_CMD_CAP = 32,
    ZCSR_AUDIO_ID_CAP = 64,
    ZCSR_AUDIO_PATH_CAP = 260
};

typedef enum {
    ZCSR_AUDIO_CMD_PLAY = 1,
    ZCSR_AUDIO_CMD_STOP = 2
} zcsr_audio_cmd_type;

typedef struct {
    bool used;
    char id[ZCSR_AUDIO_ID_CAP];
    char path[ZCSR_AUDIO_PATH_CAP];
    uint16_t channels;
    uint16_t bits_per_sample;
    uint32_t sample_rate;
    uint32_t data_size;
} zcsr_audio_sound;

typedef struct {
    zcsr_audio_cmd_type type;
    char id[ZCSR_AUDIO_ID_CAP];
} zcsr_audio_cmd;

struct zcsr_audio {
    bool in_use;
    bool running;
    bool thread_started;
    zcsr_audio_sound sounds[ZCSR_AUDIO_MAX_SOUNDS];
    zcsr_audio_cmd queue[ZCSR_AUDIO_CMD_CAP];
    unsigned head;
    unsigned tail;
    char current_id[ZCSR_AUDIO_ID_CAP];
    /* Thread/sync primitives owned by the portable core; the platform leaves
     * provide only the playback backend. */
    zcsr_thread thread;
    zcsr_mutex mutex;
    zcsr_cond cond;
};

typedef void (*zcsr_audio_thread_fn)(void* arg);

/* ------------------------------------------------------- platform leaf API */

/* Backend playback. The thread and sync primitives live in the core. */
void zcsr_audio_platform_backend_play(const char* path);
void zcsr_audio_platform_backend_stop(void);
bool zcsr_audio_platform_playback_available(void);
/* One-time advisory message on platforms without a backend; a no-op where a
 * backend exists. */
void zcsr_audio_platform_report_unsupported(void);

#endif /* ZCSR_AUDIO_INTERNAL_H */
