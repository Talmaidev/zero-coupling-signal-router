#include "log_capture.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    zcsr_log_config config;

    zcsr_log_config_init(&config);
    assert(zcsr_log_init(&config));
    assert(!zcsr_log_sink_remove("stderr"));
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "t", "inert") ==
           ZCSR_LOG_STATUS_DISABLED);
    zcsr_log_shutdown();
    puts("log_default: tier 0 inert contract ok");
    return 0;
}

#else

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    char big[600];

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = true;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    assert(zcsr_log_sink_remove("stderr"));
    assert(!zcsr_log_sink_remove("stderr"));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "capture", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    memset(big, 'C', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "big", "%s", big) ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);

    assert(capture.count == 1);
    assert(strlen(capture.last_message) == ZCSR_LOG_MESSAGE_MAX);

    assert(zcsr_log_sink_remove("capture"));
    zcsr_log_shutdown();
    puts("log_default: default sink lifecycle/truncation contract ok");
    return 0;
}

#endif
