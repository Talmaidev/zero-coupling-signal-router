#include "log_capture.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    assert(zcsr_log_file_open("tier0.log", 0, 0) == false);
    puts("log_file: skipped (tier 0)");
    return 0;
}

#else

static void remove_if_present(const char* path)
{
    (void)remove(path);
}

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    char line[160];
    char big[200];
    int i;

    remove_if_present("log_file_test.log");
    remove_if_present("log_file_test.log.1");
    remove_if_present("log_file_test.log.2");
    remove_if_present("log_file_test.log.3");

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "capture", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    assert(zcsr_log_file_open(NULL, 4096, 3) == false);
    assert(zcsr_log_file_open("log_file_test.log", 100, 3) == false);
    assert(zcsr_log_file_open("log_file_test.log", 4096, 17) == false);
    assert(zcsr_log_file_open("log_file_test.log", 4096, 3));

    for (i = 0; i < 10; ++i) {
        assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "file",
                              "line-%03d", i) ==
               ZCSR_LOG_STATUS_ACCEPTED);
    }
    zcsr_log_flush(5000);
    zcsr_log_file_close();

    assert(test_file_contains("log_file_test.log", "line-000"));
    assert(test_file_contains("log_file_test.log", "line-009"));

    memset(big, 'B', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    assert(zcsr_log_file_open("log_file_test.log", 4096, 3));
    for (i = 0; i < 100; ++i) {
        (void)snprintf(line, sizeof(line), "%03d-%s", i, big);
        assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "rotate", "%s", line) ==
               ZCSR_LOG_STATUS_ACCEPTED);
    }
    zcsr_log_flush(5000);
    zcsr_log_file_close();

    assert(test_file_contains("log_file_test.log.1", "rotate"));
    assert(test_file_contains("log_file_test.log", "099-"));

    assert(zcsr_log_file_open("log_file_test.log", 4096, 3));
    zcsr_log_file_close();
    assert(zcsr_log_sink_remove("capture"));

    zcsr_log_shutdown();
    puts("log_file: append/rotate/close contract ok");
    return 0;
}

#endif
