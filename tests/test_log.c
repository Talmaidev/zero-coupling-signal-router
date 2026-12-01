#include "log_capture.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    zcsr_log_config config;

    assert(zcsr_log_mode() == 0);
    assert(strcmp(zcsr_log_mode_name(), "inert") == 0);
    assert(!zcsr_log_enabled(ZCSR_LOG_LEVEL_INFO, "t"));

    zcsr_log_config_init(&config);
    assert(zcsr_log_init(&config));
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "t", "inert") ==
           ZCSR_LOG_STATUS_DISABLED);
    assert(zcsr_log_sink_add(NULL) == false);
    assert(zcsr_log_file_open("inert.log", 0, 0) == false);
    assert(zcsr_log_crash_open("inert.crash") == false);
    zcsr_log_flush(10);
    zcsr_log_shutdown();

    puts("log: tier 0 inert contract ok");
    return 0;
}

#else

static void test_filter_and_tags(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    zcsr_log_level tag_level = ZCSR_LOG_LEVEL_FATAL;

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    assert(zcsr_log_mode() == (uint32_t)ZCSR_EXPECT_LOG_MODE);
    assert(strcmp(zcsr_log_mode_name(),
                  ZCSR_EXPECT_LOG_MODE == 1 ? "sync" :
                  ZCSR_EXPECT_LOG_MODE == 2 ? "mutex" : "async") == 0);

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "capture", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    zcsr_log_set_level(ZCSR_LOG_LEVEL_INFO);
    assert(zcsr_log_get_level() == ZCSR_LOG_LEVEL_INFO);

    assert(zcsr_log_write(ZCSR_LOG_LEVEL_DEBUG, "t", "filtered debug") ==
           ZCSR_LOG_STATUS_FILTERED);
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "t", "visible %d", 7) ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);

    assert(capture.count == 1);
    assert(capture.last_level == ZCSR_LOG_LEVEL_INFO);
    assert(strcmp(capture.last_tag, "t") == 0);
    assert(strcmp(capture.last_message, "visible 7") == 0);

    assert(zcsr_log_set_tag_level("audio", ZCSR_LOG_LEVEL_WARN));
    assert(zcsr_log_get_tag_level("audio", &tag_level));
    assert(tag_level == ZCSR_LOG_LEVEL_WARN);
    assert(!zcsr_log_enabled(ZCSR_LOG_LEVEL_INFO, "audio"));
    assert(zcsr_log_enabled(ZCSR_LOG_LEVEL_WARN, "audio"));
    assert(zcsr_log_enabled(ZCSR_LOG_LEVEL_INFO, "ui"));

    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "audio", "tag filtered") ==
           ZCSR_LOG_STATUS_FILTERED);
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_WARN, "audio", "tag visible") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);
    assert(capture.count == 2);
    assert(strcmp(capture.last_tag, "audio") == 0);
    assert(strcmp(capture.last_message, "tag visible") == 0);

    zcsr_log_reset_tag_levels();
    assert(!zcsr_log_get_tag_level("audio", &tag_level));
    assert(zcsr_log_enabled(ZCSR_LOG_LEVEL_INFO, "audio"));

    assert(zcsr_log_set_tag_level(NULL, ZCSR_LOG_LEVEL_INFO) == false);
    assert(zcsr_log_set_tag_level("this-tag-is-far-too-long-for-the-table",
                                  ZCSR_LOG_LEVEL_INFO) == false);

    assert(zcsr_log_sink_remove("capture"));
    assert(!zcsr_log_sink_remove("capture"));
    zcsr_log_shutdown();
}

static void test_edges_and_truncation(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    char big[600];

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "edges", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    assert(zcsr_log_write((zcsr_log_level)9, "t", "bad level") ==
           ZCSR_LOG_STATUS_INVALID);
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "t", NULL) ==
           ZCSR_LOG_STATUS_INVALID);

    memset(big, 'A', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "big", "%s", big) ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);

    assert(capture.count == 1);
    assert(strlen(capture.last_message) == ZCSR_LOG_MESSAGE_MAX);
    assert(capture.last_message[ZCSR_LOG_MESSAGE_MAX - 1] == 'A');
    assert(capture.last_message[ZCSR_LOG_MESSAGE_MAX] == '\0');

    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, NULL, "default tag") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);
    assert(capture.count == 2);
    assert(strcmp(capture.last_tag, "zcsr") == 0);

    assert(zcsr_log_sink_remove("edges"));
}

int main(void)
{
    test_filter_and_tags();
    test_edges_and_truncation();
    zcsr_log_shutdown();
    puts("log: filter/tag/truncation contract ok");
    return 0;
}

#endif
