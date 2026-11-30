/* ZCSR-0xx contract: a projection space is a bundle with declared pipeline
 * needs, and attachment is decided by a predicate, not by the caller's
 * optimism. Pure CPU: no GL, no window, no heap.
 *
 * The failure this pins: attaching the perspective space to a host that has a
 * depth attachment but draws in painter order must be refused with a reason,
 * instead of being loaded and drawn in the wrong space.
 *
 * It also pins the debt: every cpu_map slot is NULL today, so the table cannot
 * silently claim that the camera entry points are already wired. */
#include "zcsr/space.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond, name) do { \
    if (!(cond)) { printf("FAIL %s (line %d)\n", (name), __LINE__); ++failures; } \
} while (0)

static int reason_has(const zcsr_space_attach* a, const char* needle) {
    return (!a->ok) && a->reason != NULL && strstr(a->reason, needle) != NULL;
}

int main(void) {
    zcsr_space_host painter_host;
    zcsr_space_host flat_host;
    zcsr_space_host capable;
    zcsr_space_attach a;
    int i;

    memset(&painter_host, 0, sizeof(painter_host));
    memset(&flat_host, 0, sizeof(flat_host));
    memset(&capable, 0, sizeof(capable));

    /* 宿主 A：只有画家顺序，没有深度，也没有载体。 */
    painter_host.depth_attachment = 0u;
    painter_host.depth_sort = 0u;
    painter_host.clip_planes = 0u;
    painter_host.carriers = 0u;

    /* 宿主 B：有深度附件，但仍按画家顺序画（典型的 2D 管线）。 */
    flat_host.depth_attachment = 1u;
    flat_host.depth_sort = 0u;
    flat_host.clip_planes = 0u;
    flat_host.carriers = 0u;

    /* 宿主 C：全能力。 */
    capable.depth_attachment = 1u;
    capable.depth_sort = 1u;
    capable.clip_planes = 1u;
    capable.carriers = 0xFu;

    /* --- 表本身 --- */
    for (i = 0; i < 4; ++i) {
        const zcsr_space_bundle* b = zcsr_space_get((zcsr_space_id)i);
        CHECK(b != NULL, "bundle present");
        CHECK(b != NULL && (int)b->id == i, "bundle id matches index");
        CHECK(b != NULL && b->invariant_set_id != NULL, "invariant id set");
        CHECK(b != NULL && (unsigned)b->z_semantics != 0u, "z_semantics set");
        /* 未接线的三个槽位：钉住，直到适配器真的存在。 */
        CHECK(b != NULL && b->cpu_map.world_to_px == NULL, "cpu_map.world_to_px unwired");
        CHECK(b != NULL && b->cpu_map.px_to_world == NULL, "cpu_map.px_to_world unwired");
        CHECK(b != NULL && b->cpu_map.world_to_px_size == NULL, "cpu_map.size unwired");
    }
    CHECK(zcsr_space_get((zcsr_space_id)4) == NULL, "out-of-range id returns NULL");
    CHECK(strcmp(zcsr_space_id_name((zcsr_space_id)4), "unknown") == 0, "out-of-range name");
    CHECK(strcmp(zcsr_space_id_name(ZCSR_SPACE_2_5D_SHEAR), "2_5d_shear") == 0, "name 2_5d");

    /* 2D / 2.5D 不需要深度，也就不该声明深度需求。 */
    CHECK(!zcsr_space_get(ZCSR_SPACE_2D_ORTHO)->needs.depth, "2d does not need depth");
    CHECK(!zcsr_space_get(ZCSR_SPACE_2_5D_SHEAR)->needs.depth_sort, "2.5d does not need depth sort");
    CHECK(zcsr_space_get(ZCSR_SPACE_3D_ORTHO)->needs.depth, "3d ortho declares depth");
    CHECK(zcsr_space_get(ZCSR_SPACE_PERSPECTIVE)->needs.depth_sort, "perspective declares depth sort");

    /* 逆变换的能力声明：2D 只解地面；3D 正交还要竖直面；透视只有前向深度。 */
    CHECK(zcsr_space_get(ZCSR_SPACE_2D_ORTHO)->z_semantics == ZCSR_SPACE_Z_GROUND, "2d ground only");
    CHECK(((unsigned)zcsr_space_get(ZCSR_SPACE_3D_ORTHO)->z_semantics & (unsigned)ZCSR_SPACE_Z_PLANE) != 0u, "3d plane");
    CHECK(((unsigned)zcsr_space_get(ZCSR_SPACE_PERSPECTIVE)->z_semantics & (unsigned)ZCSR_SPACE_Z_DEPTH) != 0u, "perspective depth");

    /* --- 空指针 --- */
    a = zcsr_space_can_attach(NULL, &capable);
    CHECK(reason_has(&a, "bundle"), "NULL bundle refused");
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_2D_ORTHO), NULL);
    CHECK(reason_has(&a, "host"), "NULL host refused");

    /* --- 2D 挂在只有画家顺序的宿主上：允许 --- */
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_2D_ORTHO), &painter_host);
    CHECK(reason_has(&a, "carrier"), "2d without carrier is refused");
    painter_host.carriers = 1u << (unsigned)ZCSR_SPACE_2D_ORTHO;
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_2D_ORTHO), &painter_host);
    CHECK(a.ok, "2d on painter-order host is allowed");
    CHECK(a.reason == NULL, "ok implies NULL reason");

    /* --- 核心用例：透视挂到"有深度但按画家顺序画"的宿主 --- */
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_PERSPECTIVE), &flat_host);
    CHECK(!a.ok, "perspective on painter order is refused");
    CHECK(reason_has(&a, "sort"), "refusal names depth sorting");
    CHECK(reason_has(&a, "painter"), "refusal names painter order");

    /* 没有深度附件的宿主：先被深度挡下，而不是被排序挡下（顺序固定）。 */
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_PERSPECTIVE), &painter_host);
    CHECK(reason_has(&a, "depth attachment"), "missing depth reported first");

    /* 满足前置条件后，没有相机感知载体也可以挂（走投影四边形路径）。 */
    flat_host.depth_sort = 1u;
    a = zcsr_space_can_attach(zcsr_space_get(ZCSR_SPACE_PERSPECTIVE), &flat_host);
    CHECK(a.ok, "perspective allowed once depth sort exists");

    /* --- 第四步：裁剪面。深度与载体都满足，只剩 clip 不满足 --- */
    {
        zcsr_space_bundle need_clip = *zcsr_space_get(ZCSR_SPACE_2D_ORTHO);
        zcsr_space_host clip_host = capable;
        clip_host.clip_planes = 0u;
        need_clip.needs.clip = 1u;
        a = zcsr_space_can_attach(&need_clip, &clip_host);
        CHECK(reason_has(&a, "clip"), "missing clip planes is refused");
        a = zcsr_space_can_attach(&need_clip, &capable);
        CHECK(a.ok, "clip need satisfied when host has clip planes");
        CHECK(a.reason == NULL, "ok still implies NULL reason");
    }

    /* --- status：DECLARED 一律拒绝，哪怕宿主全能力 --- */
    {
        zcsr_space_bundle declared = *zcsr_space_get(ZCSR_SPACE_2D_ORTHO);
        declared.status = ZCSR_SPACE_DECLARED;
        a = zcsr_space_can_attach(&declared, &capable);
        CHECK(!a.ok, "declared space refused on capable host");
        CHECK(reason_has(&a, "declared"), "refusal names declared status");
        CHECK(zcsr_space_get(ZCSR_SPACE_2D_ORTHO)->status == ZCSR_SPACE_SHIPPED,
              "table entry itself stays shipped");
    }

    /* --- 全能力宿主：四个空间都能挂 --- */
    for (i = 0; i < 4; ++i) {
        a = zcsr_space_can_attach(zcsr_space_get((zcsr_space_id)i), &capable);
        CHECK(a.ok, "capable host accepts every space");
    }

    if (failures == 0) {
        printf("space_attach: all checks passed\n");
    }
    return failures == 0 ? 0 : 1;
}
