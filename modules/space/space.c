/* modules/space/space.c — Projection-space bundles and attachment preconditions
 *
 * Implements the docs/SPACE_CONTRACT.md §1 table and §5 rejection semantics: the
 * table is compile-time read-only, the judgment is a pure function, and the
 * rejection reason is a static string. There are no GL calls, heap allocations, or
 * mutable global state here.
 *
 * 实现 docs/SPACE_CONTRACT.md 的 §1 表与 §5 拒绝语义：
 * 表是编译期只读的，判定是纯函数，拒绝原因是静态字符串。
 * 这里没有 GL 调用、没有堆、没有全局可变状态。
 */
#include "zcsr/space.h"

#include <stddef.h>

/* The three CPU slots are NULL today: the types land first, and wiring is the
 * next step. Tests pin NULL so this table does not claim to be wired.
 *
 * 三个 CPU 槽位今天都是 NULL：类型先落地，接线是下一步。
 * 测试把 NULL 钉住，避免这张表宣称自己已经接线。 */
#define ZCSR_SPACE_CPU_MAP_UNWIRED { NULL, NULL, NULL }

static const zcsr_space_bundle k_zcsr_space_bundles[] = {
    {
        ZCSR_SPACE_2D_ORTHO,
        ZCSR_SPACE_SHIPPED,
        ZCSR_SPACE_CPU_MAP_UNWIRED,
        ZCSR_SPACE_Z_GROUND,
        "space_2d_ortho",
        "inv_2d_ortho",
        { 0u, 0u, 0u },
    },
    {
        ZCSR_SPACE_2_5D_SHEAR,
        ZCSR_SPACE_SHIPPED,
        ZCSR_SPACE_CPU_MAP_UNWIRED,
        ZCSR_SPACE_Z_GROUND,
        "space_2_5d_shear",
        "inv_2_5d_shear",
        { 0u, 0u, 0u },
    },
    {
        ZCSR_SPACE_3D_ORTHO,
        ZCSR_SPACE_MATH_ONLY,
        ZCSR_SPACE_CPU_MAP_UNWIRED,
        (zcsr_space_z_semantics)(ZCSR_SPACE_Z_GROUND | ZCSR_SPACE_Z_PLANE),
        NULL, /* A standalone gl_render3d baseline is not registered here: the
               * existing scene path still packs projection quads into the clipping
               * shader. 独立 gl_render3d baseline 不在此注册：现有 scene path
               * 仍把投影四边形塞进剪切着色器 */
        "inv_3d_ortho",
        { 1u, 1u, 0u },
    },
    {
        ZCSR_SPACE_PERSPECTIVE,
        ZCSR_SPACE_MATH_ONLY,
        ZCSR_SPACE_CPU_MAP_UNWIRED,
        (zcsr_space_z_semantics)(ZCSR_SPACE_Z_GROUND | ZCSR_SPACE_Z_DEPTH),
        NULL, /* A standalone gl_render3d baseline is not registered; this
               * registry remains CPU point/billboard. 独立 gl_render3d baseline
               * 不在此注册；本 registry 仍是 CPU 点/公告板 */
        "inv_perspective",
        { 1u, 1u, 0u },
    },
};

static const size_t k_zcsr_space_count =
    sizeof(k_zcsr_space_bundles) / sizeof(k_zcsr_space_bundles[0]);

static const char* const k_zcsr_space_names[] = {
    "2d_ortho",
    "2_5d_shear",
    "3d_ortho",
    "perspective",
};

const zcsr_space_bundle* zcsr_space_get(zcsr_space_id id) {
    const int index = (int)id;
    if (index < 0 || (size_t)index >= k_zcsr_space_count) {
        return NULL;
    }
    return &k_zcsr_space_bundles[index];
}

const char* zcsr_space_id_name(zcsr_space_id id) {
    const int index = (int)id;
    if (index < 0 || (size_t)index >= k_zcsr_space_count) {
        return "unknown";
    }
    return k_zcsr_space_names[index];
}

zcsr_space_attach zcsr_space_can_attach(const zcsr_space_bundle* bundle,
                                        const zcsr_space_host* host) {
    zcsr_space_attach result;

    if (bundle == NULL) {
        result.ok = false;
        result.reason = "bundle is NULL";
        return result;
    }
    if (host == NULL) {
        result.ok = false;
        result.reason = "host is NULL";
        return result;
    }

    /* Order is fixed: status → depth → depth sorting → clipping plane → carrier.
     * The order enters the contract so rejection reasons are reproducible and do
     * not depend on call order.
     *
     * 顺序固定：status → 深度 → 深度排序 → 裁剪面 → 载体。
     * 顺序进契约，是为了让拒绝原因可复现，而不是取决于调用顺序。 */
    if (bundle->status == ZCSR_SPACE_DECLARED) {
        result.ok = false;
        result.reason = "space is declared, not implemented";
        return result;
    }
    if (bundle->needs.depth && host->depth_attachment == 0u) {
        result.ok = false;
        result.reason = "needs a depth attachment";
        return result;
    }
    if (bundle->needs.depth_sort && host->depth_sort == 0u) {
        result.ok = false;
        result.reason = "needs depth sorting; painter order is not admissible";
        return result;
    }
    if (bundle->needs.clip && host->clip_planes == 0u) {
        result.ok = false;
        result.reason = "needs clip planes";
        return result;
    }
    if (bundle->gpu_source_id != NULL) {
        const unsigned bit = 1u << (unsigned)bundle->id;
        if ((host->carriers & bit) == 0u) {
            result.ok = false;
            result.reason = "no GPU carrier compiled for this space";
            return result;
        }
    }

    result.ok = true;
    result.reason = NULL;
    return result;
}
