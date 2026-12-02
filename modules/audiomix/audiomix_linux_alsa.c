#include "zcsr/platform_predicates.h"
/* audiomix_linux_alsa.c — Real ALSA output for laptops without a PipeWire
 * session. 44.1 kHz stereo S16, four periods of 512 frames; a blocking write
 * is the mixer thread's pacing, so no extra sleep is added on success.
 *
 * This TU compiles to an empty translation unit off the ALSA Linux build
 * (kept non-empty below).
 */
#if ZCSR_PLATFORM_IS_LINUX && defined(ZCSR_AUDIO_BACKEND_ALSA)

#include <stdio.h>
#include <string.h>

#include "audiomix_internal.h"

void zcsr_mix_backend_open(zcsr_mix_backend* b) {
    snd_pcm_hw_params_t* hw = NULL;
    unsigned rate = ZCSR_MIX_RATE;
    snd_pcm_uframes_t period = ZCSR_MIX_PERIOD_FRAMES;
    unsigned periods = 4;
    int rc;
    if (!b) return;
    b->opened = false;
    b->alsa_pcm = NULL;
    rc = snd_pcm_open(&b->alsa_pcm, "default", SND_PCM_STREAM_PLAYBACK, 0);
    if (rc < 0) {
        fprintf(stderr, "[audiomix] ALSA open(default) failed: %s\n", snd_strerror(rc));
        b->alsa_pcm = NULL;
        return;
    }
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(b->alsa_pcm, hw);
    snd_pcm_hw_params_set_access(b->alsa_pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(b->alsa_pcm, hw, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(b->alsa_pcm, hw, 2);
    snd_pcm_hw_params_set_rate_near(b->alsa_pcm, hw, &rate, NULL);
    snd_pcm_hw_params_set_period_size_near(b->alsa_pcm, hw, &period, NULL);
    snd_pcm_hw_params_set_periods_near(b->alsa_pcm, hw, &periods, NULL);
    rc = snd_pcm_hw_params(b->alsa_pcm, hw);
    if (rc < 0) {
        fprintf(stderr, "[audiomix] ALSA hw_params failed: %s\n", snd_strerror(rc));
        snd_pcm_close(b->alsa_pcm);
        b->alsa_pcm = NULL;
        return;
    }
    rc = snd_pcm_prepare(b->alsa_pcm);
    if (rc < 0) {
        fprintf(stderr, "[audiomix] ALSA prepare failed: %s\n", snd_strerror(rc));
        snd_pcm_close(b->alsa_pcm);
        b->alsa_pcm = NULL;
        return;
    }
    b->opened = true;
}

void zcsr_mix_backend_close(zcsr_mix_backend* b) {
    zcsr_mixer* owner;
    if (!b) return;
    owner = b->owner;
    if (b->alsa_pcm) {
        snd_pcm_drop(b->alsa_pcm);
        snd_pcm_close(b->alsa_pcm);
    }
    *b = (zcsr_mix_backend){ 0 };
    b->owner = owner;
}

void zcsr_mix_backend_write(zcsr_mix_backend* b, const int16_t* pcm, unsigned frames) {
    unsigned done = 0;
    if (!b || !b->alsa_pcm || !pcm || frames == 0) {
        zcsr_mix_sleep_period();
        return;
    }
    while (done < frames) {
        snd_pcm_sframes_t wrote = snd_pcm_writei(
            b->alsa_pcm, pcm + (size_t)done * 2U, frames - done);
        if (wrote > 0) {
            done += (unsigned)wrote;
            continue;
        }
        if (wrote == -EPIPE) {
            snd_pcm_prepare(b->alsa_pcm);
            continue;
        }
        if (wrote == -ESTRPIPE) {
            while (snd_pcm_resume(b->alsa_pcm) == -EAGAIN) {
                zcsr_mix_sleep_period();
            }
            snd_pcm_prepare(b->alsa_pcm);
            continue;
        }
        fprintf(stderr, "[audiomix] ALSA write failed: %s\n", snd_strerror((int)wrote));
        zcsr_mix_sleep_period();
        return;
    }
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
    return !m->backend.opened && m->backend.alsa_pcm == NULL;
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
    return "alsa";
}

bool zcsr_mix_output_supported(void) {
    return true;
}

#endif /* defined(ZCSR_AUDIO_BACKEND_ALSA) */

/* Keep the translation unit non-empty on platforms where this backend is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef struct zcsr_audiomix_alsa_tu_anchor { int reserved; } zcsr_audiomix_alsa_tu_anchor;
