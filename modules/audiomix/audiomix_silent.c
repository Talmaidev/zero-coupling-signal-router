#include "zcsr/platform_predicates.h"
/* audiomix_silent.c — Headless / no-real-backend fallback.
 *
 * Keeps the mixer contract and consumes periods silently. This is a real
 * backend implementation, not a fake success path: output is not advertised
 * as supported and the backend never reports an opened stream.
 *
 * Compiles when none of the real backends (Win32, Apple, Android, PipeWire,
 * ALSA) is selected. Kept non-empty on real-backend builds so MSVC /WX does
 * not reject an empty translation unit.
 */
#if !ZCSR_PLATFORM_IS_WINDOWS && !ZCSR_PLATFORM_IS_MACOS && !ZCSR_PLATFORM_IS_ANDROID \
    && !(ZCSR_PLATFORM_IS_LINUX && defined(ZCSR_AUDIO_BACKEND_PIPEWIRE)) \
    && !(ZCSR_PLATFORM_IS_LINUX && defined(ZCSR_AUDIO_BACKEND_ALSA))

#include "audiomix_internal.h"

void zcsr_mix_backend_close(zcsr_mix_backend* b) {
    zcsr_mixer* owner;
    if (!b) return;
    owner = b->owner;
    *b = (zcsr_mix_backend){ 0 };
    b->owner = owner;
}

void zcsr_mix_backend_open(zcsr_mix_backend* b) {
    if (b) b->opened = false;
}

void zcsr_mix_backend_write(zcsr_mix_backend* b, const int16_t* pcm, unsigned frames) {
    (void)b; (void)pcm; (void)frames; zcsr_mix_sleep_period();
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
    return !m->backend.opened;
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
    return "silent";
}

bool zcsr_mix_output_supported(void) {
    return false;
}

#endif /* no real backend */

/* Keep the translation unit non-empty on builds where this fallback is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef struct zcsr_audiomix_silent_tu_anchor { int reserved; } zcsr_audiomix_silent_tu_anchor;
