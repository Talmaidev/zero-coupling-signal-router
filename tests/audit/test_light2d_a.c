/* tests/audit/test_light2d_a.c — Light2D CPU-only acceptance audit.
 *
 * This target links ONLY zcsr_light2d. It must
 * not create a GL context, must not link any linear_env target or an Engine
 * aggregate target, and must not reference any Environment Factory symbol.
 *
 * The audit exercises the public CPU entries that do not need a renderer:
 *   - zcsr_light2d_limits_default / buffer_bytes_required(_ex)
 *   - the minimal environment input contract:
 *       zcsr_light2d_env_input_make / _is_valid / _supported / _accepts_light
 *   - the scene environment defaults (ambient/sun contract)
 *
 * Exit 0 = all CPU assertions passed. Exit 1 = an assertion failed, with a
 * clear message on stdout. No GL display is required for this binary.
 */
#include "zcsr/light2d.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, name)                                              \
    do {                                                               \
        ++checks;                                                      \
        if (!(cond)) {                                                 \
            ++failures;                                                \
            printf("FAIL: %s (line %d)\n", name, __LINE__);           \
        }                                                              \
    } while (0)

static void test_limits_and_buffers(void)
{
    zcsr_light2d_limits limits;
    size_t bytes;
    int q;

    for (q = ZCSR_LIGHT_QUALITY_LOW; q <= ZCSR_LIGHT_QUALITY_ULTRA; ++q) {
        zcsr_light2d_limits_default((zcsr_light_quality)q, &limits);
        CHECK(limits.max_lights >= 1u, "limits preset has lights");
        CHECK(limits.max_occluders == 0u || limits.max_occluder_verts >= 3u,
              "limits occluder verts in range");
        CHECK(limits.max_occluder_verts <= 255u,
              "limits occluder verts within uint8");
        bytes = zcsr_light2d_buffer_bytes_required_ex(&limits);
        CHECK(bytes > 0u, "buffer bytes required for valid limits");
    }

    bytes = zcsr_light2d_buffer_bytes_required(ZCSR_LIGHT_QUALITY_HIGH);
    CHECK(bytes > 0u, "buffer bytes required by quality preset");

    /* Invalid limits must be rejected with zero bytes, not a clamped size. */
    limits.max_lights = 0u;
    limits.max_occluders = 0u;
    limits.max_occluder_verts = 0u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "zero lights rejected");

    limits.max_lights = 4u;
    limits.max_occluders = 2u;
    limits.max_occluder_verts = 2u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "undersized occluder verts rejected");

    limits.max_occluder_verts = 300u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "oversized occluder verts rejected");

    /* Exact uint8 boundary: 255 vertices is the largest storable count. */
    limits.max_lights = 4u;
    limits.max_occluders = 2u;
    limits.max_occluder_verts = 255u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) > 0u,
          "255 occluder verts accepted");
    limits.max_occluder_verts = 256u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "256 occluder verts rejected at uint8 boundary");

    /* Capacity arithmetic must reject overflow instead of wrapping to a small
     * byte count. */
    limits.max_lights = (size_t)-1;
    limits.max_occluders = 0u;
    limits.max_occluder_verts = 0u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "oversized max_lights rejected without wraparound");
    limits.max_lights = 4u;
    limits.max_occluders = (size_t)-1;
    limits.max_occluder_verts = 16u;
    CHECK(zcsr_light2d_buffer_bytes_required_ex(&limits) == 0u,
          "oversized max_occluders rejected without wraparound");
    CHECK(zcsr_light2d_buffer_bytes_required_ex(NULL) == 0u,
          "NULL limits rejected");
}

static void make_point(zcsr_light* out)
{
    memset(out, 0, sizeof(*out));
    out->type = ZCSR_LIGHT_POINT;
    out->radius = 1.0f;
    out->decay = 0.0f;
    out->r = 1.0f;
    out->g = 1.0f;
    out->b = 1.0f;
    out->a = 1.0f;
}

static void test_env_input_contract(void)
{
    zcsr_light2d_env_input in2d;
    zcsr_light2d_env_input in25;
    zcsr_light point;
    zcsr_light parallel;
    zcsr_light spot;

    make_point(&point);
    parallel = point;
    parallel.type = ZCSR_LIGHT_PARALLEL;
    parallel.dir_x = 0.0f;
    parallel.dir_y = 0.0f;
    parallel.dir_z = -1.0f;
    spot = point;
    spot.type = ZCSR_LIGHT_SPOT;
    spot.dir_x = 0.0f;
    spot.dir_y = 0.0f;
    spot.dir_z = -1.0f;
    spot.inner_angle = 0.2f;
    spot.outer_angle = 0.4f;

    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2D, &in2d),
          "make ENV_2D input");
    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2_5D, &in25),
          "make ENV_2_5D input");
    CHECK(zcsr_light2d_env_input_is_valid(&in2d), "ENV_2D valid");
    CHECK(zcsr_light2d_env_input_is_valid(&in25), "ENV_2_5D valid");

    /* ENV_2D capability/constraint fields. */
    CHECK(in2d.kind == ZCSR_LIGHT2D_ENV_2D, "ENV_2D kind recorded");
    CHECK(in2d.allow_point && in2d.allow_parallel && !in2d.allow_spot,
          "ENV_2D light-type flags");
    CHECK(!in2d.require_ray_shadows && !in2d.require_normals,
          "ENV_2D shadow/normal flags");

    /* ENV_2_5D capability/constraint fields. */
    CHECK(in25.kind == ZCSR_LIGHT2D_ENV_2_5D, "ENV_2_5D kind recorded");
    CHECK(in25.allow_point && !in25.allow_parallel && !in25.allow_spot,
          "ENV_2_5D light-type flags");
    CHECK(in25.require_ray_shadows && in25.require_normals,
          "ENV_2_5D shadow/normal flags");

    /* Light acceptance on the two real environments. */
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &point),
          "ENV_2D accepts point");
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &parallel),
          "ENV_2D accepts parallel");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in2d, &spot),
          "ENV_2D rejects spot");
    CHECK(zcsr_light2d_env_input_accepts_light(&in25, &point),
          "ENV_2_5D accepts point");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in25, &parallel),
          "ENV_2_5D rejects parallel");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in25, &spot),
          "ENV_2_5D rejects spot");

    /* Quality gate: deferred carrier only on HIGH/ULTRA. */
    CHECK(zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_HIGH),
          "ENV_2D supported HIGH");
    CHECK(zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_ULTRA),
          "ENV_2_5D supported ULTRA");
    CHECK(!zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_LOW),
          "ENV_2D rejects LOW");
    CHECK(!zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_MEDIUM),
          "ENV_2_5D rejects MEDIUM");

    /* The legacy built-in formula no longer exists: a legacy/unknown kind is
     * not supported at any tier (unknown-kind rejection is asserted below). */
    {
        zcsr_light2d_env_input unknown;
        memset(&unknown, 0, sizeof(unknown));
        unknown.kind = (zcsr_light2d_env_kind)99;
        CHECK(!zcsr_light2d_env_input_supported(&unknown, ZCSR_LIGHT_QUALITY_LOW),
              "unknown kind not supported LOW");
    }

    /* Inconsistent hand-built combinations must be rejected (no cross-env
     * mixing of light types or shadow/normal requirements). */
    {
        zcsr_light2d_env_input bad;

        bad = in2d;
        bad.require_ray_shadows = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2D ray_shadows rejected");

        bad = in2d;
        bad.allow_spot = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2D spot rejected");

        bad = in25;
        bad.require_normals = false;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2_5D normals required");

        bad = in25;
        bad.require_ray_shadows = false;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2_5D ray_shadows required");

        bad = in25;
        bad.allow_parallel = true;
        CHECK(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2_5D parallel rejected");
    }

    /* NULL and unknown kind must be rejected. */
    CHECK(!zcsr_light2d_env_input_is_valid(NULL), "NULL input rejected");
    CHECK(!zcsr_light2d_env_input_accepts_light(NULL, &point),
          "NULL input accepts no light");
    {
        zcsr_light2d_env_input unknown;
        memset(&unknown, 0, sizeof(unknown));
        unknown.kind = (zcsr_light2d_env_kind)99;
        CHECK(!zcsr_light2d_env_input_is_valid(&unknown),
              "unknown kind rejected");
        CHECK(!zcsr_light2d_env_input_make((zcsr_light2d_env_kind)99, &unknown),
              "make unknown kind fails");
    }
}

static void test_scene_lighting_default(void)
{
    zcsr_light2d_scene_lighting env;
    zcsr_light sun_light;

    zcsr_light2d_scene_lighting_default(&env);
    CHECK(zcsr_light2d_scene_lighting_is_valid(&env), "default env valid");
    CHECK(env.ambient_r > 0.029f && env.ambient_r < 0.031f,
          "ambient default");
    CHECK(env.exposure == 1.0f, "exposure default");
    CHECK(!env.sun.enabled, "sun disabled default");
    CHECK(!zcsr_light2d_sun_to_light(&env.sun, &sun_light),
          "disabled sun converts nothing");
}

int main(void)
{
    test_limits_and_buffers();
    test_env_input_contract();
    test_scene_lighting_default();

    if (failures != 0) {
        printf("FAIL: light2d_a audit: %d/%d checks failed\n",
               failures, checks);
        return 1;
    }
    printf("PASS: light2d_a audit: %d CPU checks passed\n", checks);
    return 0;
}
