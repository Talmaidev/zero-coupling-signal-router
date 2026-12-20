/* Contract tests for the resource manager: handle/generation lifetime,
 * reference-count cap, dedupe by exact path, path/data-size limits, NULL
 * processor rejection, and slot exhaustion. Oracle is assert(); no heap is
 * retained by the manager — processor data lives in static buffers here. */
#include "zcsr/resource.h"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static char g_payload[64] = "resource-payload";
static size_t g_payload_size = sizeof(g_payload);
static int g_fail_next_load = 0;

static zcsr_resource_result_t dummy_processor(const char* path,
                                               void** out_data,
                                               size_t* out_size) {
    (void)path;
    if (g_fail_next_load) return ZCSR_RESOURCE_ERROR_LOAD_FAILED;
    *out_data = g_payload;
    *out_size = g_payload_size;
    return ZCSR_RESOURCE_OK;
}

static zcsr_resource_handle_t load_or_fail(const char* path,
                                          zcsr_resource_type_t type) {
    zcsr_resource_handle_t h = zcsr_resource_load(path, type);
    assert(h.id != 0);
    return h;
}

int main(void) {
    zcsr_resource_stats_t stats;
    zcsr_resource_metadata_t meta;
    zcsr_resource_handle_t h, h2, old;
    void* data;
    char long_path[ZCSR_RESOURCE_MAX_PATH_LEN + 2];
    int i;

    assert(zcsr_resource_init() == ZCSR_RESOURCE_OK);
    /* Re-init is idempotent. */
    assert(zcsr_resource_init() == ZCSR_RESOURCE_OK);

    /* NULL processor registration is rejected (static slot, no empty handler). */
    assert(zcsr_resource_register_processor(ZCSR_RESOURCE_TYPE_IMAGE, NULL) ==
           ZCSR_RESOURCE_ERROR_INVALID);
    assert(zcsr_resource_register_processor(ZCSR_RESOURCE_TYPE_IMAGE,
                                           dummy_processor) == ZCSR_RESOURCE_OK);

    /* Unknown type with no processor fails closed. */
    assert(zcsr_resource_load("no-processor", ZCSR_RESOURCE_TYPE_FONT).id == 0);
    /* Out-of-range type index fails closed before touching the processor table. */
    assert(zcsr_resource_load("bad-type",
                             (zcsr_resource_type_t)(ZCSR_RESOURCE_TYPE_OTHER + 1)).id == 0);
    assert(zcsr_resource_load("bad-type-neg", (zcsr_resource_type_t)-1).id == 0);

    /* First load: handle, data, metadata. */
    h = load_or_fail("tex/player.png", ZCSR_RESOURCE_TYPE_IMAGE);
    data = zcsr_resource_get_data(h);
    assert(data != NULL);
    assert(zcsr_resource_get_metadata(h, &meta) == ZCSR_RESOURCE_OK);
    assert(meta.type == ZCSR_RESOURCE_TYPE_IMAGE);
    assert(strcmp(meta.path, "tex/player.png") == 0);
    assert(meta.size == (uint32_t)g_payload_size);
    assert(meta.version == 1u);

    /* Dedupe: same path/type hits the cache and returns the same handle. */
    h2 = load_or_fail("tex/player.png", ZCSR_RESOURCE_TYPE_IMAGE);
    assert(h2.id == h.id && h2.generation == h.generation);
    zcsr_resource_get_stats(&stats);
    assert(stats.cache_hits >= 1u);

    /* Retain up to the cap; the retain at the cap is refused. */
    /* The dedupe load above raised ref_count to 2, so retain through the cap. */
    for (i = 2; i < (int)ZCSR_RESOURCE_MAX_REF_COUNT; ++i) {
        assert(zcsr_resource_retain(h) == ZCSR_RESOURCE_OK);
    }
    assert(zcsr_resource_retain(h) == ZCSR_RESOURCE_ERROR_OUT_OF_MEMORY);

    /* Unload down to zero; the second unload on the freed slot is a no-op. */
    for (i = 0; i < (int)ZCSR_RESOURCE_MAX_REF_COUNT; ++i) {
        zcsr_resource_unload(h);
    }
    assert(zcsr_resource_get_data(h) == NULL);
    zcsr_resource_unload(h); /* invalid handle: must not crash */

    /* Generation invalidation: a handle held after unload resolves to NULL. */
    old = h;
    assert(zcsr_resource_get_data(old) == NULL);
    assert(zcsr_resource_get_metadata(old, &meta) == ZCSR_RESOURCE_ERROR_NOT_FOUND);

    /* Path over the 255-char limit is rejected. */
    memset(long_path, 'a', sizeof(long_path) - 1);
    long_path[sizeof(long_path) - 1] = '\0';
    assert(strlen(long_path) > ZCSR_RESOURCE_MAX_PATH_LEN);
    assert(zcsr_resource_load(long_path, ZCSR_RESOURCE_TYPE_IMAGE).id == 0);

    /* Path at the exact limit is accepted (255 chars + NUL). */
    memset(long_path, 'b', ZCSR_RESOURCE_MAX_PATH_LEN);
    long_path[ZCSR_RESOURCE_MAX_PATH_LEN] = '\0';
    assert(strlen(long_path) == ZCSR_RESOURCE_MAX_PATH_LEN);
    h = load_or_fail(long_path, ZCSR_RESOURCE_TYPE_IMAGE);

    /* Oversized data (> UINT32_MAX) is discarded; the slot is not occupied. */
    g_payload_size = SIZE_MAX;
    assert(zcsr_resource_load("too/big.bin", ZCSR_RESOURCE_TYPE_IMAGE).id == 0);
    g_payload_size = sizeof(g_payload);

    /* Reload replaces the old pointer and bumps generation; the prior handle
     * from this slot then fails to resolve. A fresh load reopens the same entry
     * and observes the bumped version. */
    old = h;
    assert(zcsr_resource_reload(h) == ZCSR_RESOURCE_OK);
    assert(zcsr_resource_get_data(old) == NULL);
    assert(zcsr_resource_get_metadata(old, &meta) == ZCSR_RESOURCE_ERROR_NOT_FOUND);
    h2 = zcsr_resource_load(long_path, ZCSR_RESOURCE_TYPE_IMAGE);
    assert(h2.id != 0);
    assert(zcsr_resource_get_metadata(h2, &meta) == ZCSR_RESOURCE_OK);
    assert(meta.version == 2u);

    /* Processor failure leaves no entry behind. */
    g_fail_next_load = 1;
    assert(zcsr_resource_load("fail/me.png", ZCSR_RESOURCE_TYPE_IMAGE).id == 0);
    g_fail_next_load = 0;

    /* Reset so the exhaustion check starts from a clean slot table. */
    zcsr_resource_shutdown();
    assert(zcsr_resource_init() == ZCSR_RESOURCE_OK);
    assert(zcsr_resource_register_processor(ZCSR_RESOURCE_TYPE_IMAGE,
                                           dummy_processor) == ZCSR_RESOURCE_OK);

    /* Slot exhaustion: fill every static slot, the next load fails. */
    for (i = 0; i < (int)ZCSR_RESOURCE_MAX_SLOTS; ++i) {
        char slot_path[64];
        zcsr_resource_handle_t slot_h;
        snprintf(slot_path, sizeof(slot_path), "slot/%d.png", i);
        slot_h = zcsr_resource_load(slot_path, ZCSR_RESOURCE_TYPE_IMAGE);
        assert(slot_h.id != 0);
    }
    assert(zcsr_resource_load("overflow/next.png",
                              ZCSR_RESOURCE_TYPE_IMAGE).id == 0);

    zcsr_resource_get_stats(&stats);
    assert(stats.active_count == ZCSR_RESOURCE_MAX_SLOTS);

    /* Shutdown releases slots and invalidates every handle; it does not free
     * processor data (owned by the caller/processor). */
    zcsr_resource_shutdown();
    assert(zcsr_resource_get_data(h2) == NULL);

    printf("PASS: resource manager contract\n");
    return 0;
}
