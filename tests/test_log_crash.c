#include "log_capture.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    assert(zcsr_log_crash_open("tier0.crash") == false);
    puts("log_crash: skipped (tier 0)");
    return 0;
}

#else

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    int i;

    (void)remove("log_crash_test.log");

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = true;
    assert(zcsr_log_init(&config));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "capture", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    assert(zcsr_log_crash_open(NULL) == false);
    assert(zcsr_log_crash_open("") == false);
    assert(zcsr_log_crash_open("log_crash_test.log"));

    for (i = 0; i < 100; ++i) {
        assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "crash",
                              "ring-message-%03d", i) ==
               ZCSR_LOG_STATUS_ACCEPTED);
    }
    zcsr_log_flush(5000);
    zcsr_log_crash_flush();

    zcsr_log_crash_write("signal", "raw crash line");
    zcsr_log_crash_flush();
    zcsr_log_crash_close();

    assert(test_file_contains("log_crash_test.log", "ring-message-099"));
    assert(test_file_contains("log_crash_test.log", "raw crash line"));
    assert(!test_file_contains("log_crash_test.log", "ring-message-000"));

    assert(zcsr_log_sink_remove("capture"));
    zcsr_log_shutdown();
    puts("log_crash: ring/raw/flush contract ok");
    return 0;
}

#endif
