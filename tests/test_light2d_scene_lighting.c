#include "zcsr/light2d.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(int condition, const char* what) {
    if (!condition) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

static void test_defaults(void) {
    zcsr_light2d_scene_lighting env;
    zcsr_light2d_scene_lighting_default(&env);
    check(env.ambient_r > 0.029f && env.ambient_r < 0.031f, "ambient default");
    check(env.exposure == 1.0f, "exposure default");
    check(env.ambient_occlusion == 0.0f, "AO default");
    check(!env.sun.enabled, "sun disabled by default");
    check(env.sun.cast_shadow, "sun shadow default");
    check(env.sun.shadow_length_scale == 1.0f, "shadow scale default");
    check(zcsr_light2d_scene_lighting_is_valid(&env), "default is valid");
}

static void test_validation(void) {
    zcsr_light2d_scene_lighting env;
    zcsr_light2d_scene_lighting_default(&env);

    env.exposure = 0.0f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "zero exposure rejected");
    zcsr_light2d_scene_lighting_default(&env);

    env.ambient_occlusion = 1.5f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "AO > 1 rejected");
    zcsr_light2d_scene_lighting_default(&env);

    env.ambient_g = -0.1f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "negative ambient rejected");
    zcsr_light2d_scene_lighting_default(&env);

    env.sun.enabled = true;
    env.sun.dir_x = 0.0f;
    env.sun.dir_y = 0.0f;
    env.sun.dir_z = 0.0f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "zero sun direction rejected");
    zcsr_light2d_scene_lighting_default(&env);

    env.sun.enabled = true;
    env.sun.intensity = -1.0f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "negative sun intensity rejected");
    zcsr_light2d_scene_lighting_default(&env);

    env.sun.shadow_length_scale = -1.0f;
    check(!zcsr_light2d_scene_lighting_is_valid(&env), "negative shadow scale rejected");
}

static void test_sun_conversion(void) {
    zcsr_light2d_sun sun;
    zcsr_light light;
    zcsr_light2d_scene_lighting env;

    zcsr_light2d_scene_lighting_default(&env);
    sun = env.sun;
    check(!zcsr_light2d_sun_to_light(&sun, &light), "disabled sun converts nothing");

    sun.enabled = true;
    sun.dir_x = 0.0f;
    sun.dir_y = 0.5f;
    sun.dir_z = -1.0f;
    sun.r = 1.0f;
    sun.g = 0.9f;
    sun.b = 0.8f;
    sun.intensity = 2.0f;
    check(zcsr_light2d_sun_to_light(&sun, &light), "enabled sun converts");
    check(light.type == ZCSR_LIGHT_PARALLEL, "sun is parallel");
    check(light.x == 0.0f && light.y == 0.0f && light.height == 0.0f,
          "sun has no position");
    check(light.radius == 0.0f && light.decay == 0.0f, "sun has no falloff");
    check(light.a == 2.0f, "sun intensity carried in alpha");
    check(light.r == 1.0f && light.g == 0.9f && light.b == 0.8f,
          "sun RGB carried verbatim");
    check(fabsf(light.dir_z) > 0.85f && light.dir_z < 0.0f,
          "sun direction normalized downward");

    sun.dir_x = 0.0f;
    sun.dir_y = 0.0f;
    sun.dir_z = 0.0f;
    check(!zcsr_light2d_sun_to_light(&sun, &light), "zero sun direction rejected");
}

static void test_parallel_shadow_length(void) {
    const float pi = 3.14159265358979323846f;
    float elev15 = 15.0f * pi / 180.0f;
    float elev45 = 45.0f * pi / 180.0f;
    float elev90 = 90.0f * pi / 180.0f;
    float len15 = zcsr_light2d_parallel_shadow_length_px(
        1.0f, cosf(elev15), 0.0f, -sinf(elev15), 1.0f, 100.0f);
    float len45 = zcsr_light2d_parallel_shadow_length_px(
        1.0f, cosf(elev45), 0.0f, -sinf(elev45), 1.0f, 100.0f);
    float len90 = zcsr_light2d_parallel_shadow_length_px(
        1.0f, cosf(elev90), 0.0f, -sinf(elev90), 1.0f, 100.0f);
    float unnormalized = zcsr_light2d_parallel_shadow_length_px(
        1.0f, 2.0f * cosf(elev45), 0.0f, -2.0f * sinf(elev45), 1.0f, 100.0f);

    check(fabsf(len45 - 100.0f) < 1e-4f, "45deg shadow is height*ppu");
    check(fabsf(len15 / len45 - 3.73205f) < 1e-3f,
          "15deg shadow is 1/tan(15) times 45deg");
    check(fabsf(len90) < 1e-5f, "90deg sun casts no ground band");
    check(fabsf(unnormalized - len45) < 1e-4f,
          "unnormalized direction yields the same length");
    check(zcsr_light2d_parallel_shadow_length_px(
              0.0f, 0.0f, 0.0f, -1.0f, 1.0f, 100.0f) == 0.0f,
          "zero-height occluder casts no band");
    check(zcsr_light2d_parallel_shadow_length_px(
              1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 100.0f) == 0.0f,
          "zero shadow scale casts no band");
    check(zcsr_light2d_parallel_shadow_length_px(
              1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 100.0f) == 100000.0f,
          "horizontal light is unbounded");
}

static void test_env_input_contract(void) {
    zcsr_light2d_env_input in2d;
    zcsr_light2d_env_input in25;
    zcsr_light point = {0};
    zcsr_light parallel = {0};
    zcsr_light spot = {0};

    point.type = ZCSR_LIGHT_POINT;
    parallel.type = ZCSR_LIGHT_PARALLEL;
    spot.type = ZCSR_LIGHT_SPOT;

    check(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2D, &in2d),
          "make ENV_2D input");
    check(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2_5D, &in25),
          "make ENV_2_5D input");
    check(zcsr_light2d_env_input_is_valid(&in2d), "ENV_2D input valid");
    check(zcsr_light2d_env_input_is_valid(&in25), "ENV_2_5D input valid");

    /* ENV_2D: point/parallel allowed, spot rejected; no ray_shadows/normals. */
    check(in2d.allow_point && in2d.allow_parallel && !in2d.allow_spot,
          "ENV_2D light-type flags");
    check(!in2d.require_ray_shadows && !in2d.require_normals,
          "ENV_2D shadow/normal flags");

    /* ENV_2_5D: point only; requires ray_shadows and normals. */
    check(in25.allow_point && !in25.allow_parallel && !in25.allow_spot,
          "ENV_2_5D light-type flags");
    check(in25.require_ray_shadows && in25.require_normals,
          "ENV_2_5D shadow/normal flags");

    check(zcsr_light2d_env_input_accepts_light(&in2d, &point),
          "ENV_2D accepts point");
    check(zcsr_light2d_env_input_accepts_light(&in2d, &parallel),
          "ENV_2D accepts parallel");
    check(!zcsr_light2d_env_input_accepts_light(&in2d, &spot),
          "ENV_2D rejects spot");
    check(zcsr_light2d_env_input_accepts_light(&in25, &point),
          "ENV_2_5D accepts point");
    check(!zcsr_light2d_env_input_accepts_light(&in25, &parallel),
          "ENV_2_5D rejects parallel");
    check(!zcsr_light2d_env_input_accepts_light(&in25, &spot),
          "ENV_2_5D rejects spot");

    /* Quality gate: deferred carrier only on HIGH/ULTRA. */
    check(zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_HIGH),
          "ENV_2D supported on HIGH");
    check(zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_ULTRA),
          "ENV_2_5D supported on ULTRA");
    check(!zcsr_light2d_env_input_supported(&in2d, ZCSR_LIGHT_QUALITY_LOW),
          "ENV_2D rejects forward path");
    check(!zcsr_light2d_env_input_supported(&in25, ZCSR_LIGHT_QUALITY_MEDIUM),
          "ENV_2_5D rejects forward path");

    /* Hand-built inconsistent combinations must be rejected (no cross-env
     * mixing): a 2D input cannot require ray_shadows, a 2.5D input cannot
     * drop normals or allow parallel. */
    {
        zcsr_light2d_env_input bad = in2d;
        bad.require_ray_shadows = true;
        check(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2D with ray_shadows rejected");

        bad = in25;
        bad.require_normals = false;
        check(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2_5D without normals rejected");

        bad = in25;
        bad.allow_parallel = true;
        check(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2_5D with parallel rejected");

        bad = in2d;
        bad.allow_spot = true;
        check(!zcsr_light2d_env_input_is_valid(&bad),
              "ENV_2D with spot rejected");
    }

    /* Unknown kind: make fails and validate fails. */
    {
        zcsr_light2d_env_input unknown;
        memset(&unknown, 0, sizeof(unknown));
        unknown.kind = (zcsr_light2d_env_kind)99;
        check(!zcsr_light2d_env_input_is_valid(&unknown),
              "unknown kind rejected");
        check(!zcsr_light2d_env_input_make((zcsr_light2d_env_kind)99, &unknown),
              "make unknown kind fails");
    }
}

int main(void) {
    test_defaults();
    test_validation();
    test_sun_conversion();
    test_parallel_shadow_length();
    test_env_input_contract();
    if (failures != 0) {
        printf("%d scene lighting params failure(s)\n", failures);
        return 1;
    }
    printf("PASS: light2d_scene_lighting contract\n");
    return 0;
}
