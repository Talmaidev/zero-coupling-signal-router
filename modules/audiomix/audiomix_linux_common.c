/* audiomix_linux_common.c — Linux-only worker pacing and device-card polling
 * shared by the PipeWire and ALSA backends.
 *
 * PipeWire's backend_write only pushes PCM into an SPSC ring and returns (it
 * drops frames when the ring is full); unlike Win32 waveOut it does not block
 * until playback completes. The mixer worker therefore has to follow the
 * 512-frame / 44100 Hz wall-clock schedule itself, otherwise it would render
 * the whole song at CPU speed. A CLOCK_MONOTONIC absolute deadline avoids
 * accumulated drift; if the worker falls more than two periods behind the
 * deadline resets instead of trying to burst-catch up.
 *
 * This TU compiles to an empty translation unit off Linux (kept non-empty below).
 */
#if defined(__linux__) && !defined(__ANDROID__) \
    && (defined(ZCSR_AUDIO_BACKEND_PIPEWIRE) || defined(ZCSR_AUDIO_BACKEND_ALSA))

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "audiomix_internal.h"

static uint64_t zcsr_linux_monotonic_ms(void) {
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0U;

    return (uint64_t)now.tv_sec * 1000ULL +
           (uint64_t)now.tv_nsec / 1000000ULL;
}

static void zcsr_linux_pace_period(uint64_t* next_ns) {
    struct timespec ts;
    uint64_t now_ns;
    const uint64_t period_ns =
        (uint64_t)ZCSR_MIX_PERIOD_FRAMES * 1000000000ull / (uint64_t)ZCSR_MIX_RATE;

    if (!next_ns) return;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        zcsr_mix_sleep_period();
        return;
    }

    now_ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    if (*next_ns == 0ull || now_ns > *next_ns + period_ns * 2ull) {
        *next_ns = now_ns;
    }
    *next_ns += period_ns;

    ts.tv_sec = (time_t)(*next_ns / 1000000000ull);
    ts.tv_nsec = (long)(*next_ns % 1000000000ull);
    (void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
}

static void zcsr_linux_poll_cards(zcsr_mixer* m) {
    zcsr_mix_backend* b;
    char current[8192];
    size_t total = 0U;
    bool read_failed = false;
    bool read_complete = false;
    bool too_large = false;
    int fd;

    if (!m) return;
    b = &m->backend;

    fd = open("/proc/asound/cards", O_RDONLY);
    if (fd < 0) {
        return;
    }

    for (;;) {
        ssize_t n;

        if (total >= sizeof current) {
            too_large = true;
            break;
        }

        do {
            n = read(fd, current + total, sizeof current - total);
        } while (n < 0 && errno == EINTR);

        if (n < 0) {
            read_failed = true;
            break;
        }

        if (n == 0) {
            read_complete = true;
            break;
        }

        total += (size_t)n;

        if (total >= sizeof current) {
            too_large = true;
            break;
        }
    }

    (void)close(fd);

    if (read_failed) return;

    if (!too_large && !read_complete) return;

    if (too_large) {
        size_t cap = sizeof b->device_cards_snapshot;
        size_t clipped = cap - 1U;

        memcpy(b->device_cards_snapshot, current, clipped);
        b->device_cards_snapshot[clipped] = '\0';
        b->device_cards_snapshot_len = clipped;
        b->device_cards_snapshot_valid = false;

        return;
    }

    current[total] = '\0';

    if (!b->device_cards_snapshot_ever_succeeded) {
        memcpy(b->device_cards_snapshot, current, total + 1U);
        b->device_cards_snapshot_len = total;
        b->device_cards_snapshot_valid = true;
        b->device_cards_snapshot_ever_succeeded = true;
        return;
    }

    if (!b->device_cards_snapshot_valid) {
        memcpy(b->device_cards_snapshot, current, total + 1U);
        b->device_cards_snapshot_len = total;
        b->device_cards_snapshot_valid = true;
        zcsr_mix_device_set_pending(
            m, ZCSR_MIX_DEVICE_PENDING_CHANGED);
        return;
    }

    if (b->device_cards_snapshot_len == total &&
        memcmp(b->device_cards_snapshot, current, total) == 0) {
        return;
    }

    memcpy(b->device_cards_snapshot, current, total + 1U);
    b->device_cards_snapshot_len = total;
    b->device_cards_snapshot_valid = true;
    b->device_cards_snapshot_ever_succeeded = true;

    zcsr_mix_device_set_pending(
        m, ZCSR_MIX_DEVICE_PENDING_CHANGED);
}

void zcsr_mix_backend_period_tick(zcsr_mixer* m) {
    /* Single fixed pool (ZCSR_MIX_POOL == 1); worker-private pacing state can
     * live in static locals rather than thread-local storage. */
    static uint64_t next_period_ns = 0;
    static uint64_t next_cards_poll_ms = 2000U;
    static bool first_cards_poll_done = false;
    static bool cards_poll_deadline_valid = false;
    static uint64_t cards_poll_deadline_ms = 0U;

    if (!m) return;

    zcsr_linux_pace_period(&next_period_ns);

    if (!first_cards_poll_done) {
        first_cards_poll_done = true;
        zcsr_linux_poll_cards(m);
    } else {
        uint64_t now_ms = zcsr_linux_monotonic_ms();

        if (now_ms != 0U) {
            if (!cards_poll_deadline_valid) {
                cards_poll_deadline_valid = true;
                cards_poll_deadline_ms = now_ms;
            }
            if ((int64_t)now_ms >= (int64_t)cards_poll_deadline_ms) {
                zcsr_linux_poll_cards(m);
                cards_poll_deadline_ms = now_ms + next_cards_poll_ms;
            }
        }
    }
}

#endif /* defined(__linux__) && !defined(__ANDROID__) */

/* Keep the translation unit non-empty on platforms where this backend is
 * compiled out; MSVC C4206 is an error under /WX. */
typedef struct zcsr_audiomix_linux_common_tu_anchor { int reserved; } zcsr_audiomix_linux_common_tu_anchor;
