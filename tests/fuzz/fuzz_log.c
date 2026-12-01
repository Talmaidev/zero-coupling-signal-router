/* libFuzzer harness for zcsr_log_write / zcsr_log_event.
 *
 * Build with:
 *   cmake -DZCSR_BUILD_FUZZERS=ON -DCMAKE_C_COMPILER=clang ...
 * The default CTest suite also has a deterministic fuzz smoke test
 * (tests/test_log_fuzz.c) so this target is not required on every machine. */
#include "zcsr/log.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void discard_sink(void* user, const zcsr_log_record* record) {
    (void)user;
    (void)record;
}

int LLVMFuzzerInitialize(int* argc, char*** argv) {
    zcsr_log_config config;
    zcsr_log_sink sink;

    (void)argc;
    (void)argv;
    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    (void)zcsr_log_init(&config);
    zcsr_log_sink_init(&sink, "fuzz", discard_sink, NULL, NULL);
    (void)zcsr_log_sink_add(&sink);
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    char buf[8192];
    size_t n = size < sizeof(buf) - 1 ? size : sizeof(buf) - 1;
    if (n > 0) memcpy(buf, data, n);
    buf[n] = '\0';

    (void)zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "fuzz", "%s", buf);
    {
        zcsr_log_field field;
        memset(&field, 0, sizeof(field));
        field.key = "s";
        field.type = ZCSR_LOG_FIELD_STR;
        field.v.str = buf;
        (void)zcsr_log_event(ZCSR_LOG_LEVEL_INFO, "fuzz", 1, &field, 1);
    }
    return 0;
}
