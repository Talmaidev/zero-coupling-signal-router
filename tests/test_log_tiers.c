#include "log_capture.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    zcsr_log_config config;
    log_capture capture;
    zcsr_log_sink sink;

    assert((int)zcsr_log_mode() == ZCSR_EXPECT_LOG_MODE);
    assert(strcmp(zcsr_log_mode_name(),
                  ZCSR_EXPECT_LOG_MODE == 0 ? "inert" :
                  ZCSR_EXPECT_LOG_MODE == 1 ? "sync" :
                  ZCSR_EXPECT_LOG_MODE == 2 ? "mutex" : "async") == 0);

#if ZCSR_EXPECT_LOG_MODE == 0
    (void)capture;
    (void)sink;
    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    assert(zcsr_log_init(&config));
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "tier", "inert") ==
           ZCSR_LOG_STATUS_DISABLED);
    assert(zcsr_log_dropped() == 0);
    assert(zcsr_log_written() == 0);
    assert(zcsr_log_now_ns() == 0);
    zcsr_log_shutdown();
    puts("log_tiers: inert contract ok");
    return 0;
#else
    uint64_t t0;
    uint64_t t1;

#if ZCSR_EXPECT_LOG_MODE == 1
    /* Tier 1 rejects BLOCK.  A lazy default init runs first, so the failed
     * explicit init exercises the rollback path: the old sync configuration
     * must still accept records afterwards. */
    zcsr_log_level default_level;
    zcsr_log_config_init(&config);
    default_level = config.level;
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "lazy", "seed") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_config_init(&config);
    config.overflow = ZCSR_LOG_OVERFLOW_BLOCK;
    assert(!zcsr_log_init(&config));
    assert(zcsr_log_get_level() == default_level);
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "lazy", "restored") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_shutdown();
#endif

    zcsr_log_config_init(&config);
    config.level = ZCSR_LOG_LEVEL_TRACE;
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));

    log_capture_reset(&capture);
    zcsr_log_sink_init(&sink, "tier", log_capture_write,
                       log_capture_flush, &capture);
    assert(zcsr_log_sink_add(&sink));

    t0 = zcsr_log_now_ns();
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "tier", "hello") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_flush(5000);
    t1 = zcsr_log_now_ns();

    assert(capture.count == 1);
    assert(t1 >= t0);
    assert(zcsr_log_written() == 1);
    assert(zcsr_log_dropped() == 0);

    assert(zcsr_log_sink_remove("tier"));
    zcsr_log_shutdown();
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "tier", "after shutdown") ==
           ZCSR_LOG_STATUS_DISABLED);

    zcsr_log_config_init(&config);
    config.install_stderr_sink = false;
    config.enable_crash_ring = false;
    assert(zcsr_log_init(&config));
    assert(zcsr_log_write(ZCSR_LOG_LEVEL_INFO, "tier", "reinitialised") ==
           ZCSR_LOG_STATUS_ACCEPTED);
    zcsr_log_shutdown();
    printf("log_tiers: tier %d (%s) contract ok\n",
           (int)zcsr_log_mode(), zcsr_log_mode_name());
    return 0;
#endif
}
