/* signal/slot dispatch. No heap, no dynamic registry.
 * Runtime over a compile-time `static const zcsr_conn[]` table (declared via the
 * ZCSR_DEFINE_ROUTER X-macro in zcsr/signal.h). This TU holds the dispatch walk.
 *
 * Dispatch gates the string compare with a 32-bit FNV-1a hash of the query
 * signal: an entry's tag is only strcmp'd when its hash matches, so strcmp
 * stays the collision recheck rather than the per-entry primary probe. The
 * caller-owned table layout, the `zcsr_conn` struct, and the public header are
 * unchanged; dispatch still walks the fixed table in order, and every matching
 * slot (including duplicate registrations of the same signal) fires.
 *
 * signal/slot 派发。无堆、无动态注册表。
 * 基于编译期 `static const zcsr_conn[]` 表运行（通过 zcsr/signal.h 中
 * ZCSR_DEFINE_ROUTER X-macro 声明）。本翻译单元保存派发遍历。
 *
 * 派发用查询信号的 32 位 FNV-1a 哈希门控字符串比较：仅哈希匹配时才对条目标签做
 * strcmp，因此 strcmp 是碰撞复查，而不是每个条目的主探测。调用方拥有的表布局、
 * `zcsr_conn` 结构体和公共头不变；派发仍按顺序遍历固定表，每个匹配 slot（包括同一
 * 信号的重复注册）都会触发。 */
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
