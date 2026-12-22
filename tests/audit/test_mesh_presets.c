/* tests/audit/test_mesh_presets.c — acceptance audit for the CPU-only
 * mesh_presets module.
 *
 * Self-contained C17 translation unit linking only the real public target
 * zcsr_mesh_presets. Covers: catalog defaults and stable keys matching the
 * UIM table, validate rules, count formulas, successful generation for all
 * seven presets, vertex/index invariants (bbox, unit normals, outward
 * winding, index range, UV range), fail-closed rejection of invalid
 * parameters, and capacity guards with sentinel storage.
 *
 * Exit 0: all checks passed. Non-zero: a check failed; the message names
 * the case and the invariant that broke.
 */
#include "zcsr/mesh_presets.h"

#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

_Static_assert(sizeof(zcsr_mesh_vertex) == 32u,
               "zcsr_mesh_vertex must be eight floats (32 bytes)");

static int g_failures = 0;

#define CHECK_MSG(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); ++g_failures; } \
} while (0)

#define ZCSR_TEST_MAX_VERTS 4096u
#define ZCSR_TEST_MAX_INDICES 8192u

static bool near_f(float a, float b, float eps)
{
    return fabsf(a - b) <= eps;
}

/* UIM catalog reference (mirrors uim_geometry_presets.c, which this module
 * must not depend on). */
static const struct {
    float size[3];
    uint32_t radial;
    uint32_t height;
    const char* key;
} g_expected[ZCSR_MESH_PRESET_COUNT] = {
    { { 1.0f, 1.0f, 0.0f }, 1u, 1u, "geometry.quad" },
    { { 1.0f, 1.0f, 0.0f }, 1u, 1u, "geometry.plane" },
    { { 1.0f, 1.0f, 1.0f }, 1u, 1u, "geometry.cube" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 8u, "geometry.sphere" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 1u, "geometry.cylinder" },
    { { 1.0f, 2.0f, 1.0f }, 16u, 8u, "geometry.capsule" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 1u, "geometry.cone" }
};

static void catalog_table(void)
{
    size_t i;
    CHECK_MSG(zcsr_mesh_preset_count() == ZCSR_MESH_PRESET_COUNT,
              "count equals COUNT");
    for (i = 0u; i < ZCSR_MESH_PRESET_COUNT; ++i) {
        zcsr_mesh_preset_params p;
        const char* key = zcsr_mesh_preset_stable_key((zcsr_mesh_preset_kind)i);
        char buf[64];
        snprintf(buf, sizeof(buf), "kind %zu: stable key", i);
        CHECK_MSG(key != NULL && strcmp(key, g_expected[i].key) == 0, buf);
        CHECK_MSG(zcsr_mesh_preset_defaults((zcsr_mesh_preset_kind)i, &p),
                  "defaults accepted");
        CHECK_MSG(near_f(p.size[0], g_expected[i].size[0], 1e-6f), "default width");
        CHECK_MSG(near_f(p.size[1], g_expected[i].size[1], 1e-6f), "default height");
        CHECK_MSG(near_f(p.size[2], g_expected[i].size[2], 1e-6f), "default depth");
        CHECK_MSG(p.radial_segments == g_expected[i].radial, "default radial");
        CHECK_MSG(p.height_segments == g_expected[i].height, "default height seg");
        CHECK_MSG(zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)i, &p),
                  "defaults validate");
    }
    CHECK_MSG(zcsr_mesh_preset_stable_key((zcsr_mesh_preset_kind)999) == NULL,
              "invalid kind key is NULL");
}

/* Geometric invariants for one generated mesh. `flat` shapes (quad/plane)
 * are checked against the +Z plane; bodies check outward normals/winding. */
static void check_mesh(zcsr_mesh_preset_kind kind,
                      const zcsr_mesh_preset_params* p,
                      const zcsr_mesh_vertex* v, uint32_t vc,
                      const uint32_t* idx, uint32_t ic)
{
    uint32_t i, k;
    float minx = 1e30f, miny = 1e30f, minz = 1e30f;
    float maxx = -1e30f, maxy = -1e30f, maxz = -1e30f;
    bool body = (kind != ZCSR_MESH_PRESET_QUAD && kind != ZCSR_MESH_PRESET_PLANE);
    float halfw = p->size[0] * 0.5f;
    float halfh = p->size[1] * 0.5f;
    float halfd = p->size[2] * 0.5f;

    for (i = 0u; i < vc; ++i) {
        float nx = v[i].nx, ny = v[i].ny, nz = v[i].nz;
        float nlen = sqrtf(nx * nx + ny * ny + nz * nz);
        char buf[96];
        snprintf(buf, sizeof(buf), "v%u normal unit", i);
        CHECK_MSG(nlen > 1e-3f && near_f(nlen, 1.0f, 1e-3f), buf);
        CHECK_MSG(v[i].u >= -1e-6f && v[i].u <= 1.0f + 1e-6f, "u in [0,1]");
        CHECK_MSG(v[i].v >= -1e-6f && v[i].v <= 1.0f + 1e-6f, "v in [0,1]");
        CHECK_MSG(isfinite(v[i].px) && isfinite(v[i].py) && isfinite(v[i].pz),
                  "position finite");
        minx = fminf(minx, v[i].px); maxx = fmaxf(maxx, v[i].px);
        miny = fminf(miny, v[i].py); maxy = fmaxf(maxy, v[i].py);
        minz = fminf(minz, v[i].pz); maxz = fmaxf(maxz, v[i].pz);
        if (body) {
            float dot = nx * v[i].px + ny * v[i].py + nz * v[i].pz;
            snprintf(buf, sizeof(buf), "v%u normal outward", i);
            CHECK_MSG(dot >= -1e-3f, buf);
        }
    }

    CHECK_MSG(minx >= -halfw - 1e-4f && maxx <= halfw + 1e-4f, "x bbox matches size");
    CHECK_MSG(miny >= -halfh - 1e-4f && maxy <= halfh + 1e-4f, "y bbox matches size");
    if (kind == ZCSR_MESH_PRESET_QUAD || kind == ZCSR_MESH_PRESET_PLANE) {
        CHECK_MSG(fabsf(minz) <= 1e-4f && fabsf(maxz) <= 1e-4f, "plane z = 0");
    } else {
        CHECK_MSG(minz >= -halfd - 1e-4f && maxz <= halfd + 1e-4f, "z bbox matches size");
    }

    for (k = 0u; k + 2u < ic; k += 3u) {
        uint32_t a = idx[k], b = idx[k + 1u], c = idx[k + 2u];
        char buf[96];
        snprintf(buf, sizeof(buf), "triangle %u index range", k / 3u);
        CHECK_MSG(a < vc && b < vc && c < vc, buf);
        if (body) {
            float ax = v[a].px, ay = v[a].py, az = v[a].pz;
            float e1x = v[b].px - ax, e1y = v[b].py - ay, e1z = v[b].pz - az;
            float e2x = v[c].px - ax, e2y = v[c].py - ay, e2z = v[c].pz - az;
            float fnx = e1y * e2z - e1z * e2y;
            float fny = e1z * e2x - e1x * e2z;
            float fnz = e1x * e2y - e1y * e2x;
            float cx = (ax + v[b].px + v[c].px) / 3.0f;
            float cy = (ay + v[b].py + v[c].py) / 3.0f;
            float cz = (az + v[b].pz + v[c].pz) / 3.0f;
            float dot = fnx * cx + fny * cy + fnz * cz;
            snprintf(buf, sizeof(buf), "triangle %u winding outward", k / 3u);
            CHECK_MSG(dot >= -1e-3f, buf);
        }
    }
}

static void generate_defaults(void)
{
    int kind;
    for (kind = 0; kind < ZCSR_MESH_PRESET_COUNT; ++kind) {
        zcsr_mesh_preset_params p;
        zcsr_mesh_vertex v[ZCSR_TEST_MAX_VERTS];
        uint32_t idx[ZCSR_TEST_MAX_INDICES];
        uint32_t vc = 0u, ic = 0u, vc2 = 0u, ic2 = 0u;
        char buf[96];
        CHECK_MSG(zcsr_mesh_preset_defaults((zcsr_mesh_preset_kind)kind, &p),
                  "default params");
        CHECK_MSG(zcsr_mesh_preset_counts((zcsr_mesh_preset_kind)kind, &p, &vc, &ic),
                  "counts accepted");
        CHECK_MSG(vc > 0u && ic > 0u && (ic % 3u) == 0u, "counts positive triangles");
        snprintf(buf, sizeof(buf), "kind %d: counts <= capacity", kind);
        CHECK_MSG(vc <= ZCSR_TEST_MAX_VERTS && ic <= ZCSR_TEST_MAX_INDICES, buf);
        CHECK_MSG(zcsr_mesh_preset_generate((zcsr_mesh_preset_kind)kind, &p,
                                             v, vc, idx, ic, &vc2, &ic2),
                  "generate accepted");
        CHECK_MSG(vc2 == vc && ic2 == ic, "counts match generate output");
        check_mesh((zcsr_mesh_preset_kind)kind, &p, v, vc2, idx, ic2);
    }
}

static void quad_facing(void)
{
    zcsr_mesh_preset_params p;
    zcsr_mesh_vertex v[4];
    uint32_t idx[6];
    uint32_t vc = 0u, ic = 0u;
    int i;
    CHECK_MSG(zcsr_mesh_preset_defaults(ZCSR_MESH_PRESET_QUAD, &p), "quad defaults");
    CHECK_MSG(zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_QUAD, &p, v, 4u, idx, 6u,
                                         &vc, &ic), "quad generate");
    CHECK_MSG(vc == 4u && ic == 6u, "quad counts");
    for (i = 0; i < 4; ++i) {
        CHECK_MSG(near_f(v[i].nz, 1.0f, 1e-6f), "quad normal +Z");
        CHECK_MSG(near_f(v[i].nx, 0.0f, 1e-6f) && near_f(v[i].ny, 0.0f, 1e-6f),
                  "quad normal planar");
    }
    /* Winding: first triangle cross product must point +Z. */
    {
        float ax = v[0].px, ay = v[0].py;
        float e1x = v[1].px - ax, e1y = v[1].py - ay;
        float e2x = v[2].px - ax, e2y = v[2].py - ay;
        CHECK_MSG(e1x * e2y - e1y * e2x > 0.0f, "quad CCW toward +Z");
    }
}

static void validation_rejects(void)
{
    zcsr_mesh_preset_params p = {0};
    uint32_t vc = 999u, ic = 999u;
    zcsr_mesh_vertex v[8];
    uint32_t idx[8];
    int kind;

    /* Out-of-range kind. */
    CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)7, &p), "kind 7 reject");
    CHECK_MSG(!zcsr_mesh_preset_counts((zcsr_mesh_preset_kind)999, &p, &vc, &ic),
              "counts invalid kind reject");

    for (kind = 0; kind < ZCSR_MESH_PRESET_COUNT; ++kind) {
        bool zero_depth = (kind == ZCSR_MESH_PRESET_QUAD ||
                           kind == ZCSR_MESH_PRESET_PLANE);
        /* width = 0 */
        p.size[0] = 0.0f; p.size[1] = 1.0f; p.size[2] = zero_depth ? 0.0f : 1.0f;
        p.radial_segments = 4u; p.height_segments = 4u;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "width 0 reject");
        /* height = NaN */
        p.size[0] = 1.0f; p.size[1] = NAN; p.size[2] = zero_depth ? 0.0f : 1.0f;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "NaN height reject");
        /* height = inf */
        p.size[1] = INFINITY;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "inf height reject");
        /* oversize */
        p.size[1] = 100001.0f;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "oversize reject");
        /* depth rules */
        p.size[1] = 1.0f;
        if (zero_depth) {
            p.size[2] = 1.0f;
            CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                      "quad/plane depth must be 0");
        } else {
            p.size[2] = 0.0f;
            CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                      "body depth 0 reject");
            p.size[2] = NAN;
            CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                      "body depth NaN reject");
        }
        /* segments out of range */
        p.size[2] = zero_depth ? 0.0f : 1.0f;
        p.radial_segments = 0u; p.height_segments = 4u;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "radial 0 reject");
        p.radial_segments = 257u;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "radial 257 reject");
        p.radial_segments = 4u; p.height_segments = 0u;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "height seg 0 reject");
        p.height_segments = 257u;
        CHECK_MSG(!zcsr_mesh_preset_validate((zcsr_mesh_preset_kind)kind, &p),
                  "height seg 257 reject");
    }

    /* Rejected generate leaves sentinel outputs untouched. */
    p.size[0] = 0.0f; p.size[1] = 1.0f; p.size[2] = 0.0f;
    p.radial_segments = 4u; p.height_segments = 4u;
    vc = 777u; ic = 777u;
    CHECK_MSG(!zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_QUAD, &p, v, 8u, idx, 8u,
                                         &vc, &ic), "invalid generate reject");
    CHECK_MSG(vc == 777u && ic == 777u, "rejected generate leaves counts untouched");
}

static void capacity_guard(void)
{
    zcsr_mesh_preset_params p;
    zcsr_mesh_vertex v[ZCSR_TEST_MAX_VERTS + 1u];
    uint32_t idx[ZCSR_TEST_MAX_INDICES + 1u];
    uint32_t vc = 0u, ic = 0u, need_v, need_i;
    /* Sentinel guards immediately after the usable capacity. */
    v[ZCSR_TEST_MAX_VERTS].px = -12345.0f;
    idx[ZCSR_TEST_MAX_INDICES] = 999999u;

    CHECK_MSG(zcsr_mesh_preset_defaults(ZCSR_MESH_PRESET_SPHERE, &p), "sphere defaults");
    CHECK_MSG(zcsr_mesh_preset_counts(ZCSR_MESH_PRESET_SPHERE, &p, &need_v, &need_i),
              "sphere counts");

    /* Vertex capacity one short: must fail without touching the guard. */
    CHECK_MSG(!zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_SPHERE, &p, v, need_v - 1u,
                                         idx, need_i, &vc, &ic),
              "vertex capacity short reject");
    CHECK_MSG(v[ZCSR_TEST_MAX_VERTS].px == -12345.0f, "vertex guard untouched");

    /* Index capacity one short. */
    CHECK_MSG(!zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_SPHERE, &p, v, need_v,
                                         idx, need_i - 1u, &vc, &ic),
              "index capacity short reject");
    CHECK_MSG(idx[ZCSR_TEST_MAX_INDICES] == 999999u, "index guard untouched");

    /* Exact capacity succeeds. */
    CHECK_MSG(zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_SPHERE, &p, v, need_v,
                                         idx, need_i, &vc, &ic),
              "exact capacity generate");
    CHECK_MSG(vc == need_v && ic == need_i, "exact capacity counts");
}

static void low_segment_clamp(void)
{
    zcsr_mesh_preset_params p;
    zcsr_mesh_vertex v[ZCSR_TEST_MAX_VERTS];
    uint32_t idx[ZCSR_TEST_MAX_INDICES];
    uint32_t vc = 0u, ic = 0u;
    /* radial = 1 is valid but clamped internally to 3; mesh must still close. */
    p.size[0] = 1.0f; p.size[1] = 1.0f; p.size[2] = 1.0f;
    p.radial_segments = 1u; p.height_segments = 4u;
    CHECK_MSG(zcsr_mesh_preset_validate(ZCSR_MESH_PRESET_SPHERE, &p), "seg 1 valid");
    CHECK_MSG(zcsr_mesh_preset_generate(ZCSR_MESH_PRESET_SPHERE, &p, v,
                                         ZCSR_TEST_MAX_VERTS, idx,
                                         ZCSR_TEST_MAX_INDICES, &vc, &ic),
              "seg 1 generate");
    CHECK_MSG(vc == 5u * 3u && ic == 4u * 3u * 6u, "seg 1 clamped to 3 radial");
    check_mesh(ZCSR_MESH_PRESET_SPHERE, &p, v, vc, idx, ic);
}

int main(void)
{
    catalog_table();
    generate_defaults();
    quad_facing();
    validation_rejects();
    capacity_guard();
    low_segment_clamp();

    if (g_failures != 0) {
        printf("test_mesh_presets: %d check(s) FAILED\n", g_failures);
        return 1;
    }
    printf("test_mesh_presets: all checks passed\n");
    return 0;
}
