/* signal/slot dispatch. No heap, no dynamic registry.
 * Runtime over a compile-time `static const zcsr_conn[]` table (declared via the
 * ZCSR_DEFINE_ROUTER X-macro in zcsr/signal.h). This TU holds the dispatch walk.
 *
 * Dispatch gates the string compare with a 32-bit FNV-1a hash of the query
 * signal: an entry's tag is only strcmp'd when its hash matches, so strcmp
 * stays the collision recheck rather than the per-entry primary probe. The
 * caller-owned table layout, the `zcsr_conn` struct, and the public header are
 * unchanged; dispatch still walks the fixed table in order, and every matching
 * slot (including duplicate registrations of the same signal) fires. */
#include "zcsr/signal.h"

#include <stdint.h>
#include <string.h>

#define ZCSR_FNV1A_OFFSET 2166136261u
#define ZCSR_FNV1A_PRIME   16777619u

static uint32_t zcsr_fnv1a(const char* s) {
    uint32_t hash = ZCSR_FNV1A_OFFSET;
    if (!s) return 0u;
    while (*s != '\0') {
        hash ^= (uint32_t)(unsigned char)*s++;
        hash *= ZCSR_FNV1A_PRIME;
    }
    return hash;
}

void zcsr_emit(const zcsr_conn* table, size_t count, const char* signal, const char* payload) {
    uint32_t sig_hash;
    if (!table || !signal) return;
    sig_hash = zcsr_fnv1a(signal);
    for (size_t k = 0; k < count; ++k) {
        if (!table[k].signal || !table[k].slot) continue;
        if (zcsr_fnv1a(table[k].signal) != sig_hash) continue;
        /* Hash match is necessary but not sufficient: recheck with strcmp
         * to rule out a 32-bit hash collision before firing the slot. */
        if (strcmp(table[k].signal, signal) == 0) {
            table[k].slot(payload);
        }
    }
}
