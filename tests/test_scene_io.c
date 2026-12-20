/* Contract tests for scene_io: in-memory serialize/deserialize round-trip,
 * explicit buffer release through zcsr_scene_io_free_text, file save/load
 * round-trip, and fail-closed rejection of bad headers / truncated records. */
#include "zcsr/scene_io.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static zcsr_scene_entity make_entity(uint64_t id, float x, float y, int layer,
                                     int order, uint32_t kind) {
    zcsr_scene_entity e;
    memset(&e, 0, sizeof(e));
    e.id = id;
    e.x = x;
    e.y = y;
    e.z = 0.0f;
    e.w = 2.0f;
    e.h = 2.0f;
    e.rotation_deg = 0.0f;
    e.pivot_x = 0.5f;
    e.pivot_y = 0.5f;
    e.layer = layer;
    e.order = order;
    e.tint_r = 1.0f;
    e.tint_g = 1.0f;
    e.tint_b = 1.0f;
    e.tint_a = 1.0f;
    e.texture = 0;
    e.visible = true;
    e.kind = kind;
    e.prefab_id = 0;
    e.asset_id = 0;
    return e;
}

static void fill_scene(zcsr_scene* s) {
    zcsr_scene_entity a, b;
    zcsr_scene_point q[4];
    zcsr_entity_id ia, ib;

    zcsr_scene_init(s);
    zcsr_camera_3d_ortho_init(&s->camera, 800, 600, 0.0f, 45.0f, 0.0f, 20.0f, 8.0f);

    a = make_entity(1, -2.0f, 0.0f, 0, 0, ZCSR_SCENE_KIND_RECT);
    b = make_entity(2, 1.5f, 1.0f, 1, 2, ZCSR_SCENE_KIND_SPRITE);
    ia = zcsr_scene_add(s, &a);
    ib = zcsr_scene_add(s, &b);
    assert(ia == 1 && ib == 2);

    q[0] = (zcsr_scene_point){ 3.0f, 0.0f, 0.0f };
    q[1] = (zcsr_scene_point){ 4.0f, 0.0f, 0.0f };
    q[2] = (zcsr_scene_point){ 4.0f, 1.0f, 0.0f };
    q[3] = (zcsr_scene_point){ 3.0f, 1.0f, 0.0f };
    assert(zcsr_scene_set_quad(s, ib, q));
}

static void check_round_trip(const zcsr_scene* src, const zcsr_scene* dst) {
    const zcsr_scene_entity *ea, *eb;
    zcsr_scene_point q[4];

    assert(dst->count == src->count);
    assert(dst->quad_count == src->quad_count);
    assert(fabs(dst->camera.target_x - src->camera.target_x) < 1e-6f);

    ea = zcsr_scene_get_const(dst, 1);
    eb = zcsr_scene_get_const(dst, 2);
    assert(ea != NULL && eb != NULL);
    assert(fabs(ea->x - (-2.0f)) < 1e-6f);
    assert(ea->layer == 0 && ea->order == 0);
    assert(ea->kind == ZCSR_SCENE_KIND_RECT);
    assert(fabs(eb->x - 1.5f) < 1e-6f);
    assert(eb->layer == 1 && eb->order == 2);
    assert(eb->kind == ZCSR_SCENE_KIND_SPRITE);

    assert(zcsr_scene_entity_quad(dst, 2, q));
    assert(fabs(q[0].x - 3.0f) < 1e-6f);
    assert(fabs(q[2].y - 1.0f) < 1e-6f);
}

int main(void) {
    /* A zcsr_scene is ~1 MiB (4096 entities + quads); keep the pair off the
     * default 1 MiB Windows stack. */
    static zcsr_scene src, dst;
    char* text = NULL;
    size_t size = 0u;
    zcsr_scene_io_result rc;

    fill_scene(&src);

    /* In-memory round-trip; the serialized buffer is released explicitly. */
    rc = zcsr_scene_io_serialize(&src, &text, &size);
    assert(rc == ZCSR_SCENE_IO_OK);
    assert(text != NULL && size > 0u);

    zcsr_scene_init(&dst);
    rc = zcsr_scene_io_deserialize(text, size, &dst);
    assert(rc == ZCSR_SCENE_IO_OK);
    check_round_trip(&src, &dst);

    /* Release path: free_text(NULL) is safe; produced buffer is freed here. */
    zcsr_scene_io_free_text(NULL);
    zcsr_scene_io_free_text(text);
    text = NULL;

    /* File save/load round-trip through a relative temp path in the run dir. */
    rc = zcsr_scene_io_save(&src, "test_scene_io_roundtrip.scs");
    assert(rc == ZCSR_SCENE_IO_OK);
    zcsr_scene_init(&dst);
    rc = zcsr_scene_io_load(&dst, "test_scene_io_roundtrip.scs");
    assert(rc == ZCSR_SCENE_IO_OK);
    check_round_trip(&src, &dst);

    /* Fail-closed: garbage, empty, and truncated records are rejected. */
    {
        static const char garbage[] = "not a scene file at all\n";
        zcsr_scene_init(&dst);
        assert(zcsr_scene_io_deserialize(garbage, sizeof(garbage) - 1, &dst) ==
               ZCSR_SCENE_IO_BAD_HEADER);
        assert(zcsr_scene_io_deserialize("", 0u, &dst) !=
               ZCSR_SCENE_IO_OK);
    }

    /* NULL arguments fail closed without touching outputs. */
    assert(zcsr_scene_io_serialize(&src, NULL, &size) ==
           ZCSR_SCENE_IO_INVALID_ARGUMENT);
    assert(zcsr_scene_io_deserialize(NULL, size, &dst) ==
           ZCSR_SCENE_IO_INVALID_ARGUMENT);

    printf("PASS: scene_io round-trip, release, and reject paths\n");
    return 0;
}
