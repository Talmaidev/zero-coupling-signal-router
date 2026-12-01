#include "log_capture.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#if ZCSR_EXPECT_LOG_MODE == 0

int main(void)
{
    assert(zcsr_log_event(ZCSR_LOG_LEVEL_INFO, "event", 1, NULL, 0) ==
           ZCSR_LOG_STATUS_DISABLED);
    puts("log_event: skipped (tier 0)");
    return 0;
}

#else

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;
    zcsr_log_field fields[6];
    zcsr_log_field many[20];
    char long_text[120];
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

    memset(fields, 0, sizeof(fields));
    fields[0].key = "i";
    fields[0].type = ZCSR_LOG_FIELD_I64;
    fields[0].v.i64 = -5;
    fields[1].key = "u";
    fields[1].type = ZCSR_LOG_FIELD_U64;
    fields[1].v.u64 = 18446744073709551615ULL;
    fields[2].key = "f";
    fields[2].type = ZCSR_LOG_FIELD_F64;
    fields[2].v.f64 = 1.5;
    fields[3].key = "s";
    fields[3].type = ZCSR_LOG_FIELD_STR;
    fields[3].v.str = "a\"b\nc";
    fields[4].key = "b";
    fields[4].type = ZCSR_LOG_FIELD_BOOL;
    fields[4].v.b = true;
    fields[5].key = "p";
    fields[5].type = ZCSR_LOG_FIELD_PTR;
    fields[5].v.ptr = (void*)(uintptr_t)0x1234;

    assert(zcsr_log_event(ZCSR_LOG_LEVEL_INFO, "event", 7, fields, 6) ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);

    assert(capture.count == 1);
    assert(strstr(capture.last_message, "\"event\":7") != NULL);
    assert(strstr(capture.last_message, "\"i\":-5") != NULL);
    assert(strstr(capture.last_message,
                  "\"u\":18446744073709551615") != NULL);
    assert(strstr(capture.last_message, "\"f\":1.5") != NULL);
    assert(strstr(capture.last_message, "\"s\":\"a\\\"b\\nc\"") != NULL);
    assert(strstr(capture.last_message, "\"b\":true") != NULL);
    assert(strstr(capture.last_message, "\"p\":\"0x1234\"") != NULL);
    assert(strstr(capture.last_message, "\"truncated\":true") == NULL);
    assert(capture.last_message[0] == '{');
    assert(capture.last_message[strlen(capture.last_message) - 1] == '}');

    assert(zcsr_log_event(ZCSR_LOG_LEVEL_INFO, "event", 1, NULL, 1) ==
           ZCSR_LOG_STATUS_INVALID);

    memset(many, 0, sizeof(many));
    memset(long_text, 'x', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';
    for (i = 0; i < 20; ++i) {
        many[i].key = "long";
        many[i].type = ZCSR_LOG_FIELD_STR;
        many[i].v.str = long_text;
    }
    assert(zcsr_log_event(ZCSR_LOG_LEVEL_WARN, "event", 9, many, 20) ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);

    assert(capture.count == 2);
    assert(strlen(capture.last_message) <= ZCSR_LOG_MESSAGE_MAX);
    assert(strstr(capture.last_message, "\"truncated\":true}") != NULL);
    assert(capture.last_message[strlen(capture.last_message) - 1] == '}');

    assert(zcsr_log_sink_remove("capture"));
    zcsr_log_shutdown();
    puts("log_event: JSON/escaping/truncation contract ok");
    return 0;
}

#endif
