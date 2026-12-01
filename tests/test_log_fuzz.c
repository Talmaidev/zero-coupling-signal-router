#include "log_capture.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    puts("log_fuzz: skipped (tier 0)");
    return 0;
}

#else

static uint32_t rng_state = 0x12345678u;

static uint32_t rng_next(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    char text[700];
    zcsr_log_field field;
    int i;

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "capture", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    for (i = 0; i < 200; ++i) {
        size_t len = (size_t)(rng_next() % (sizeof(text) - 1));
        size_t j;
        for (j = 0; j < len; ++j) {
            uint32_t v = rng_next();
            text[j] = (char)(32 + (v % 95));
        }
        text[len] = '\0';

        (void)zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "fuzz", "%s", text);
        field.key = "value";
        field.type = ZCSR_LOG_FIELD_STR;
        field.v.str = text;
        (void)zcsr_log_event(ZCSR_LOG_LEVEL_WARN, "fuzz",
                             (uint32_t)i, &field, 1);
    }

    zcsr_log_flush(10000);
    assert(capture.count > 0);
    assert(strlen(capture.last_message) <= ZCSR_LOG_MESSAGE_MAX);
    assert(capture.last_message[0] != '\0');

    assert(zcsr_log_sink_remove("capture"));
    zcsr_log_shutdown();
    puts("log_fuzz: bounded formatting contract ok");
    return 0;
}

#endif
