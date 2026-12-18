/* modules/mesh_presets/mesh_presets.c — pure-CPU, GL-free preset mesh generator.
 *
 * Zero-coupling contract: includes only its own contract header and the C
 * standard library. No heap allocation, no renderer call, no other module.
 */
#include "zcsr/mesh_presets.h"

#include <math.h>

#define ZCSR_PI_F 3.14159265358979323846f

_Static_assert(sizeof(zcsr_mesh_vertex) == 32u,
               "zcsr_mesh_vertex must stay eight floats (32 bytes)");

typedef struct zcsr_preset_desc {
    float size[3];
    uint32_t radial_segments;
    uint32_t height_segments;
    const char* stable_key;
} zcsr_preset_desc;

static const zcsr_preset_desc g_presets[ZCSR_MESH_PRESET_COUNT] = {
    { { 1.0f, 1.0f, 0.0f }, 1u, 1u, "geometry.quad" },
    { { 1.0f, 1.0f, 0.0f }, 1u, 1u, "geometry.plane" },
    { { 1.0f, 1.0f, 1.0f }, 1u, 1u, "geometry.cube" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 8u, "geometry.sphere" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 1u, "geometry.cylinder" },
    { { 1.0f, 2.0f, 1.0f }, 16u, 8u, "geometry.capsule" },
    { { 1.0f, 1.0f, 1.0f }, 16u, 1u, "geometry.cone" }
};

static bool kind_valid(uint32_t kind)
{
    return kind < (uint32_t)ZCSR_MESH_PRESET_COUNT;
}

static bool finite_positive(float value)
{
    return value == value && isfinite(value) && value > 0.0f &&
           value <= ZCSR_MESH_PRESET_MAX_SIZE;
}

/* Smooth bodies clamp an under-segmented radial count to a safe minimum so a
 * valid 1- or 2-segment input still emits a closed, non-degenerate mesh. */
static uint32_t smooth_radial(uint32_t segments)
{
    return segments < 3u ? 3u : segments;
}

static void set_vertex(zcsr_mesh_vertex* v,
                       float px, float py, float pz,
                       float nx, float ny, float nz,
                       float u, float vv)
{
    v->px = px; v->py = py; v->pz = pz;
    v->nx = nx; v->ny = ny; v->nz = nz;
    v->u = u;  v->v = vv;
}

static void normalize3(float* nx, float* ny, float* nz)
{
    float len = sqrtf((*nx) * (*nx) + (*ny) * (*ny) + (*nz) * (*nz));
    if (len > 1e-12f) {
        float inv = 1.0f / len;
        *nx *= inv; *ny *= inv; *nz *= inv;
    } else {
        *nx = 0.0f; *ny = 1.0f; *nz = 0.0f;
    }
}

size_t zcsr_mesh_preset_count(void)
{
    return (size_t)ZCSR_MESH_PRESET_COUNT;
}

const char* zcsr_mesh_preset_stable_key(zcsr_mesh_preset_kind kind)
{
    if (!kind_valid((uint32_t)kind)) return NULL;
    return g_presets[(uint32_t)kind].stable_key;
}

bool zcsr_mesh_preset_defaults(zcsr_mesh_preset_kind kind,
                               zcsr_mesh_preset_params* out_params)
{
    if (!kind_valid((uint32_t)kind) || !out_params) return false;
    out_params->size[0] = g_presets[(uint32_t)kind].size[0];
    out_params->size[1] = g_presets[(uint32_t)kind].size[1];
    out_params->size[2] = g_presets[(uint32_t)kind].size[2];
    out_params->radial_segments = g_presets[(uint32_t)kind].radial_segments;
    out_params->height_segments = g_presets[(uint32_t)kind].height_segments;
    return true;
}

bool zcsr_mesh_preset_validate(zcsr_mesh_preset_kind kind,
                               const zcsr_mesh_preset_params* params)
{
    bool zero_depth_ok;
    if (!kind_valid((uint32_t)kind) || !params) return false;
    if (!finite_positive(params->size[0]) || !finite_positive(params->size[1])) {
        return false;
    }
    zero_depth_ok = (kind == ZCSR_MESH_PRESET_QUAD ||
                     kind == ZCSR_MESH_PRESET_PLANE);
    if (zero_depth_ok) {
        if (params->size[2] != 0.0f) return false;
    } else if (!finite_positive(params->size[2])) {
        return false;
    }
    if (params->radial_segments == 0u ||
        params->radial_segments > ZCSR_MESH_PRESET_MAX_SEGMENTS) {
        return false;
    }
    if (params->height_segments == 0u ||
        params->height_segments > ZCSR_MESH_PRESET_MAX_SEGMENTS) {
        return false;
    }
    return true;
}

/* Capsule revolved profile: top pole, top hemisphere rings, optional straight
 * shoulder pair, bottom hemisphere rings, bottom pole. Coincident consecutive
 * rings (when the middle section is clamped to zero) are merged so no
 * degenerate band is emitted. */
typedef struct zcsr_cap_ring {
    float y;
    float s;        /* elliptical ring scale 0..1 */
    int hemi;       /* +1 top hemisphere, -1 bottom, 0 straight side */
} zcsr_cap_ring;

#define ZCSR_CAP_MAX_RINGS 520u

static uint32_t capsule_profile(const zcsr_mesh_preset_params* params,
                                zcsr_cap_ring* rings)
{
    float rx = params->size[0] * 0.5f;
    float radius = rx;
    float middle = params->size[1] - 2.0f * radius;
    uint32_t m = params->height_segments;
    uint32_t k, ri = 0u, w = 0u;
    float half;
    if (middle < 0.0f) middle = 0.0f;
    half = middle * 0.5f;

    rings[ri++] = (zcsr_cap_ring){ half + radius, 0.0f, 1 };
    for (k = 1u; k <= m; ++k) {
        float alpha = (float)k / (float)m * (ZCSR_PI_F / 2.0f);
        rings[ri++] = (zcsr_cap_ring){ half + radius * cosf(alpha), sinf(alpha), 1 };
    }
    if (middle > 0.0f) {
        rings[ri++] = (zcsr_cap_ring){ half, 1.0f, 0 };
        rings[ri++] = (zcsr_cap_ring){ -half, 1.0f, 0 };
    }
    for (k = 1u; k <= m; ++k) {
        /* Mirror the top hemisphere: traverse equator -> pole going down. */
        float alpha = (float)(m - k + 1u) / (float)m * (ZCSR_PI_F / 2.0f);
        rings[ri++] = (zcsr_cap_ring){ -(half + radius * cosf(alpha)), sinf(alpha), -1 };
    }
    rings[ri++] = (zcsr_cap_ring){ -(half + radius), 0.0f, -1 };

    for (k = 0u; k < ri; ++k) {
        if (w > 0u &&
            fabsf(rings[k].y - rings[w - 1u].y) < 1e-6f &&
            fabsf(rings[k].s - rings[w - 1u].s) < 1e-6f) {
            continue;
        }
        rings[w++] = rings[k];
    }
    return w;
}

bool zcsr_mesh_preset_counts(zcsr_mesh_preset_kind kind,
                             const zcsr_mesh_preset_params* params,
                             uint32_t* out_vcount,
                             uint32_t* out_icount)
{
    uint32_t r, h, q;
    if (!zcsr_mesh_preset_validate(kind, params)) return false;
    if (!out_vcount || !out_icount) return false;

    r = params->radial_segments;
    h = params->height_segments;
    q = smooth_radial(r);

    switch (kind) {
    case ZCSR_MESH_PRESET_QUAD:
        *out_vcount = 4u;
        *out_icount = 6u;
        return true;
    case ZCSR_MESH_PRESET_PLANE:
        *out_vcount = (r + 1u) * (h + 1u);
        *out_icount = r * h * 6u;
        return true;
    case ZCSR_MESH_PRESET_CUBE:
        *out_vcount = 24u;
        *out_icount = 36u;
        return true;
    case ZCSR_MESH_PRESET_SPHERE:
        *out_vcount = (h + 1u) * q;
        *out_icount = h * q * 6u;
        return true;
    case ZCSR_MESH_PRESET_CYLINDER:
        *out_vcount = (h + 1u) * q + 2u * (q + 1u);
        *out_icount = h * q * 6u + 2u * q * 3u;
        return true;
    case ZCSR_MESH_PRESET_CAPSULE: {
        zcsr_cap_ring prof[ZCSR_CAP_MAX_RINGS];
        uint32_t rings = capsule_profile(params, prof);
        *out_vcount = rings * q;
        *out_icount = (rings - 1u) * q * 6u;
        return true;
    }
    case ZCSR_MESH_PRESET_CONE:
        *out_vcount = (h + 1u) * q + (q + 1u);
        *out_icount = h * q * 6u + q * 3u;
        return true;
    default:
        return false;
    }
}

/* ---- per-kind generators ------------------------------------------------- */

static void gen_quad(const zcsr_mesh_preset_params* p,
                     zcsr_mesh_vertex* verts, uint32_t* indices)
{
    float x0 = -p->size[0] * 0.5f;
    float x1 = p->size[0] * 0.5f;
    float y0 = -p->size[1] * 0.5f;
    float y1 = p->size[1] * 0.5f;
    set_vertex(&verts[0], x0, y0, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
    set_vertex(&verts[1], x1, y0, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
    set_vertex(&verts[2], x1, y1, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    set_vertex(&verts[3], x0, y1, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f);
    indices[0] = 0u; indices[1] = 1u; indices[2] = 2u;
    indices[3] = 0u; indices[4] = 2u; indices[5] = 3u;
}

static void gen_plane(const zcsr_mesh_preset_params* p,
                      zcsr_mesh_vertex* verts, uint32_t* indices)
{
    uint32_t r = p->radial_segments;
    uint32_t h = p->height_segments;
    float w = p->size[0];
    float hh = p->size[1];
    uint32_t i, j, n = 0;
    for (j = 0u; j <= h; ++j) {
        float y = -hh * 0.5f + hh * (float)j / (float)h;
        float vv = (float)j / (float)h;
        for (i = 0u; i <= r; ++i) {
            float x = -w * 0.5f + w * (float)i / (float)r;
            float u = (float)i / (float)r;
            set_vertex(&verts[j * (r + 1u) + i], x, y, 0.0f,
                       0.0f, 0.0f, 1.0f, u, vv);
        }
    }
    for (j = 0u; j < h; ++j) {
        for (i = 0u; i < r; ++i) {
            uint32_t a = j * (r + 1u) + i;
            uint32_t b = a + 1u;
            uint32_t d = a + (r + 1u);
            uint32_t c = d + 1u;
            indices[n++] = a; indices[n++] = b; indices[n++] = c;
            indices[n++] = a; indices[n++] = c; indices[n++] = d;
        }
    }
}

static void gen_cube(const zcsr_mesh_preset_params* p,
                     zcsr_mesh_vertex* verts, uint32_t* indices)
{
    float hx = p->size[0] * 0.5f;
    float hy = p->size[1] * 0.5f;
    float hz = p->size[2] * 0.5f;
    /* Per-face: outward normal and four corners in CCW-outward order. */
    static const float face_n[6][3] = {
        { 1.0f, 0.0f, 0.0f },  { -1.0f, 0.0f, 0.0f },
        { 0.0f, 1.0f, 0.0f },  { 0.0f, -1.0f, 0.0f },
        { 0.0f, 0.0f, 1.0f },  { 0.0f, 0.0f, -1.0f }
    };
    const float face_c[6][4][3] = {
        { { hx, -hy, -hz }, { hx, hy, -hz }, { hx, hy, hz }, { hx, -hy, hz } },
        { { -hx, -hy, hz }, { -hx, hy, hz }, { -hx, hy, -hz }, { -hx, -hy, -hz } },
        { { -hx, hy, hz }, { hx, hy, hz }, { hx, hy, -hz }, { -hx, hy, -hz } },
        { { -hx, -hy, -hz }, { hx, -hy, -hz }, { hx, -hy, hz }, { -hx, -hy, hz } },
        { { -hx, -hy, hz }, { hx, -hy, hz }, { hx, hy, hz }, { -hx, hy, hz } },
        { { -hx, hy, -hz }, { hx, hy, -hz }, { hx, -hy, -hz }, { -hx, -hy, -hz } }
    };
    static const float face_uv[4][2] = {
        { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f }
    };
    uint32_t f, k, n = 0;
    for (f = 0u; f < 6u; ++f) {
        uint32_t base = f * 4u;
        for (k = 0u; k < 4u; ++k) {
            set_vertex(&verts[base + k],
                       face_c[f][k][0], face_c[f][k][1], face_c[f][k][2],
                       face_n[f][0], face_n[f][1], face_n[f][2],
                       face_uv[k][0], face_uv[k][1]);
        }
        indices[n++] = base + 0u; indices[n++] = base + 1u; indices[n++] = base + 2u;
        indices[n++] = base + 0u; indices[n++] = base + 2u; indices[n++] = base + 3u;
    }
}

static void gen_sphere(const zcsr_mesh_preset_params* p,
                       zcsr_mesh_vertex* verts, uint32_t* indices)
{
    uint32_t h = p->height_segments;
    uint32_t q = smooth_radial(p->radial_segments);
    float rx = p->size[0] * 0.5f;
    float ry = p->size[1] * 0.5f;
    float rz = p->size[2] * 0.5f;
    float rx2 = rx * rx, ry2 = ry * ry, rz2 = rz * rz;
    uint32_t i, j, n = 0;
    for (i = 0u; i <= h; ++i) {
        float theta = (float)i * ZCSR_PI_F / (float)h;
        float st = sinf(theta), ct = cosf(theta);
        float y = ry * ct;
        float vv = 1.0f - (float)i / (float)h;
        for (j = 0u; j < q; ++j) {
            float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
            float cp = cosf(phi), sp = sinf(phi);
            float x = rx * st * cp;
            float z = rz * st * sp;
            float nx = x / rx2, ny = y / ry2, nz = z / rz2;
            normalize3(&nx, &ny, &nz);
            set_vertex(&verts[i * q + j], x, y, z, nx, ny, nz,
                       (float)j / (float)q, vv);
        }
    }
    for (i = 0u; i < h; ++i) {
        for (j = 0u; j < q; ++j) {
            uint32_t j1 = (j + 1u) % q;
            uint32_t a = i * q + j;
            uint32_t b = i * q + j1;
            uint32_t d = (i + 1u) * q + j;
            uint32_t c = (i + 1u) * q + j1;
            indices[n++] = a; indices[n++] = b; indices[n++] = d;
            indices[n++] = b; indices[n++] = c; indices[n++] = d;
        }
    }
}

static void gen_cylinder(const zcsr_mesh_preset_params* p,
                         zcsr_mesh_vertex* verts, uint32_t* indices)
{
    uint32_t h = p->height_segments;
    uint32_t q = smooth_radial(p->radial_segments);
    float rx = p->size[0] * 0.5f;
    float rz = p->size[2] * 0.5f;
    float half = p->size[1] * 0.5f;
    float rx2 = rx * rx, rz2 = rz * rz;
    uint32_t i, j, n = 0;
    uint32_t side_count = (h + 1u) * q;
    uint32_t top_center = side_count;
    uint32_t top_ring = top_center + 1u;
    uint32_t bot_center = top_ring + q;
    uint32_t bot_ring = bot_center + 1u;

    for (i = 0u; i <= h; ++i) {
        float y = -half + p->size[1] * (float)i / (float)h;
        float vv = (float)i / (float)h;
        for (j = 0u; j < q; ++j) {
            float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
            float cp = cosf(phi), sp = sinf(phi);
            float x = rx * cp, z = rz * sp;
            float nx = x / rx2, nz = z / rz2, ny = 0.0f;
            normalize3(&nx, &ny, &nz);
            set_vertex(&verts[i * q + j], x, y, z, nx, 0.0f, nz,
                       (float)j / (float)q, vv);
        }
    }
    for (i = 0u; i < h; ++i) {
        for (j = 0u; j < q; ++j) {
            uint32_t j1 = (j + 1u) % q;
            uint32_t a = i * q + j;
            uint32_t b = i * q + j1;
            uint32_t d = (i + 1u) * q + j;
            uint32_t c = (i + 1u) * q + j1;
            indices[n++] = a; indices[n++] = d; indices[n++] = b;
            indices[n++] = b; indices[n++] = d; indices[n++] = c;
        }
    }
    /* Top cap: normal +Y. */
    set_vertex(&verts[top_center], 0.0f, half, 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f);
    for (j = 0u; j < q; ++j) {
        float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
        set_vertex(&verts[top_ring + j], rx * cosf(phi), half, rz * sinf(phi),
                   0.0f, 1.0f, 0.0f,
                   0.5f + 0.5f * cosf(phi), 0.5f + 0.5f * sinf(phi));
    }
    for (j = 0u; j < q; ++j) {
        uint32_t j1 = (j + 1u) % q;
        indices[n++] = top_center;
        indices[n++] = top_ring + j1;
        indices[n++] = top_ring + j;
    }
    /* Bottom cap: normal -Y. */
    set_vertex(&verts[bot_center], 0.0f, -half, 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f);
    for (j = 0u; j < q; ++j) {
        float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
        set_vertex(&verts[bot_ring + j], rx * cosf(phi), -half, rz * sinf(phi),
                   0.0f, -1.0f, 0.0f,
                   0.5f + 0.5f * cosf(phi), 0.5f + 0.5f * sinf(phi));
    }
    for (j = 0u; j < q; ++j) {
        uint32_t j1 = (j + 1u) % q;
        indices[n++] = bot_center;
        indices[n++] = bot_ring + j;
        indices[n++] = bot_ring + j1;
    }
}

static void gen_cone(const zcsr_mesh_preset_params* p,
                     zcsr_mesh_vertex* verts, uint32_t* indices)
{
    uint32_t h = p->height_segments;
    uint32_t q = smooth_radial(p->radial_segments);
    float rx = p->size[0] * 0.5f;
    float rz = p->size[2] * 0.5f;
    float half = p->size[1] * 0.5f;
    uint32_t i, j, n = 0;
    uint32_t side_count = (h + 1u) * q;
    uint32_t base_center = side_count;
    uint32_t base_ring = base_center + 1u;

    for (i = 0u; i <= h; ++i) {
        float t = (float)i / (float)h;         /* 0 base -> 1 apex */
        float s = 1.0f - t;
        float y = -half + p->size[1] * t;
        for (j = 0u; j < q; ++j) {
            float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
            float cp = cosf(phi), sp = sinf(phi);
            float x = rx * s * cp, z = rz * s * sp;
            float nx, ny, nz;
            if (i == h) {
                nx = 0.0f; ny = 1.0f; nz = 0.0f;
            } else {
                /* Exact side normal: d(t) x d(phi) of the elliptical cone. */
                float tx = -rx * cp, ty = p->size[1], tz = -rz * sp;
                float px = -(1.0f - t) * rx * sp, pz = (1.0f - t) * rz * cp;
                nx = ty * pz - tz * 0.0f;
                ny = tz * px - tx * pz;
                nz = tx * 0.0f - ty * px;
                normalize3(&nx, &ny, &nz);
            }
            set_vertex(&verts[i * q + j], x, y, z, nx, ny, nz,
                       (float)j / (float)q, t);
        }
    }
    for (i = 0u; i < h; ++i) {
        for (j = 0u; j < q; ++j) {
            uint32_t j1 = (j + 1u) % q;
            uint32_t a = i * q + j;
            uint32_t b = i * q + j1;
            uint32_t d = (i + 1u) * q + j;
            uint32_t c = (i + 1u) * q + j1;
            indices[n++] = a; indices[n++] = d; indices[n++] = b;
            indices[n++] = b; indices[n++] = d; indices[n++] = c;
        }
    }
    /* Base cap: normal -Y. */
    set_vertex(&verts[base_center], 0.0f, -half, 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f);
    for (j = 0u; j < q; ++j) {
        float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
        set_vertex(&verts[base_ring + j], rx * cosf(phi), -half, rz * sinf(phi),
                   0.0f, -1.0f, 0.0f,
                   0.5f + 0.5f * cosf(phi), 0.5f + 0.5f * sinf(phi));
    }
    for (j = 0u; j < q; ++j) {
        uint32_t j1 = (j + 1u) % q;
        indices[n++] = base_center;
        indices[n++] = base_ring + j;
        indices[n++] = base_ring + j1;
    }
}

static void gen_capsule(const zcsr_mesh_preset_params* p,
                        zcsr_mesh_vertex* verts, uint32_t* indices)
{
    uint32_t q = smooth_radial(p->radial_segments);
    float rx = p->size[0] * 0.5f;
    float rz = p->size[2] * 0.5f;
    float radius = rx;
    float middle = p->size[1] - 2.0f * radius;
    uint32_t ring_count, ri, j, n = 0;
    int32_t band;
    zcsr_cap_ring rings[ZCSR_CAP_MAX_RINGS];
    float half;
    if (middle < 0.0f) middle = 0.0f;
    half = middle * 0.5f;
    ring_count = capsule_profile(p, rings);

    for (ri = 0u; ri < ring_count; ++ri) {
        float y = rings[ri].y, s = rings[ri].s;
        float vv = (float)ri / (float)(ring_count - 1u);
        for (j = 0u; j < q; ++j) {
            float phi = (float)j * (2.0f * ZCSR_PI_F) / (float)q;
            float cp = cosf(phi), sp = sinf(phi);
            float x = rx * s * cp, z = rz * s * sp;
            float nx, ny, nz;
            if (rings[ri].s < 1e-9f) {
                nx = 0.0f;
                ny = (rings[ri].hemi > 0) ? 1.0f : -1.0f;
                nz = 0.0f;
            } else if (rings[ri].hemi == 0) {
                nx = x / (rx * rx); nz = z / (rz * rz); ny = 0.0f;
                normalize3(&nx, &ny, &nz);
            } else {
                float yc = (rings[ri].hemi > 0) ? half : -half;
                nx = x / (rx * rx);
                ny = (y - yc) / (radius * radius);
                nz = z / (rz * rz);
                normalize3(&nx, &ny, &nz);
            }
            set_vertex(&verts[ri * q + j], x, y, z, nx, ny, nz,
                       (float)j / (float)q, vv);
        }
    }
    for (band = 0; band < (int32_t)(ring_count - 1u); ++band) {
        uint32_t row0 = (uint32_t)band * q;
        uint32_t row1 = (uint32_t)(band + 1) * q;
        for (j = 0u; j < q; ++j) {
            uint32_t j1 = (j + 1u) % q;
            indices[n++] = row0 + j;  indices[n++] = row0 + j1; indices[n++] = row1 + j;
            indices[n++] = row0 + j1; indices[n++] = row1 + j1; indices[n++] = row1 + j;
        }
    }
}

bool zcsr_mesh_preset_generate(zcsr_mesh_preset_kind kind,
                               const zcsr_mesh_preset_params* params,
                               zcsr_mesh_vertex* verts,
                               uint32_t vcap,
                               uint32_t* indices,
                               uint32_t icap,
                               uint32_t* out_vcount,
                               uint32_t* out_icount)
{
    uint32_t vcount, icount;
    if (!zcsr_mesh_preset_counts(kind, params, &vcount, &icount)) return false;
    if (!verts || !indices || !out_vcount || !out_icount) return false;
    if (vcap < vcount || icap < icount) return false;

    switch (kind) {
    case ZCSR_MESH_PRESET_QUAD:
        gen_quad(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_PLANE:
        gen_plane(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_CUBE:
        gen_cube(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_SPHERE:
        gen_sphere(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_CYLINDER:
        gen_cylinder(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_CAPSULE:
        gen_capsule(params, verts, indices);
        break;
    case ZCSR_MESH_PRESET_CONE:
        gen_cone(params, verts, indices);
        break;
    default:
        return false;
    }
    *out_vcount = vcount;
    *out_icount = icount;
    return true;
}
