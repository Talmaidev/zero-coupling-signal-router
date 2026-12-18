/* tests/audit/test_linear_space.c — external coordinator audit.
 *
 * Linked targets: zcsr_linear_space + zcsr_light2d.
 * Pure CPU audit: no GL context, no surface, no renderer is created, and no
 * GL entry point is called. The coordinator selects one closed environment
 * through the existing factories and maps the 2D / 2.5D choice onto the
 * Light2D minimal env-input contract.
 *
 * Boundary notes pinned by this audit:
 *   - The whole zcsr_linear_env descriptor stops at the coordinator. Light2D
 *     never receives the environment object, and the coordinator never copies
 *     an environment's S (shadow/visibility), P (palette) or L (light)
 *     coefficients into the Light2D input; only the minimal capability/constraint
 *     flags built by zcsr_light2d_env_input_make are handed over.
 *   - Environments are closed and cannot be spliced: there is no public entry
 *     that takes one environment's projection with another's S/P/L, and no
 *     standalone S/P/L selector. A mismatched tagged config is refused by the
 *     environment's own config_valid, never silently reinterpreted.
 *   - Backend slots are independent carriers: GL is the only IMPLEMENTED slot;
 *     Vulkan / D3D12 / Metal are TARGET_UNIMPLEMENTED and a select against them
 *     fails without renaming or faking the carrier.
 */

#include "zcsr/linear_space/coordinator.h"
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

/* ---- helpers ------------------------------------------------------------- */

static zcsr_mat4 mat4_identity(void)
{
    zcsr_mat4 m = {{0.0f}};
    m.m[0] = 1.0f;
    m.m[5] = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

static void make_light(zcsr_light* light, zcsr_light_type type)
{
    memset(light, 0, sizeof(*light));
    light->type = type;
    light->x = 0.0f;
    light->y = 0.0f;
    light->height = 1.0f;
    light->radius = 2.0f;
    light->decay = 0.5f;
    light->dir_x = 0.0f;
    light->dir_y = 0.0f;
    light->dir_z = -1.0f;
    light->inner_angle = 0.2f;
    light->outer_angle = 0.4f;
    light->r = 1.0f;
    light->g = 0.9f;
    light->b = 0.8f;
    light->a = 1.0f;
}

/* Coordinator-side mapping onto the Light2D minimal input. Only the 2D and
 * 2.5D closed environments have a Light2D carrier; every other environment
 * returns false and leaves *out untouched. The environment descriptor is not
 * passed to Light2D and no S/P/L coefficient is copied here. */
static bool coordinator_map_light2d_input(
    const zcsr_linear_space_selection* selection,
    zcsr_light2d_env_input* out)
{
    zcsr_light2d_env_kind kind;

    if (selection == NULL || out == NULL) return false;
    switch (selection->env_id) {
        case ZCSR_LINEAR_ENV_2D:
            kind = ZCSR_LIGHT2D_ENV_2D;
            break;
        case ZCSR_LINEAR_ENV_2_5D:
            kind = ZCSR_LIGHT2D_ENV_2_5D;
            break;
        default:
            return false;
    }
    return zcsr_light2d_env_input_make(kind, out) ? true : false;
}

/* ---- section 1: identities and closed descriptors ------------------------ */

static void test_env_identities(void)
{
    static const struct {
        zcsr_linear_env_id id;
        const char* env_name;
        const char* descriptor_id;
        const char* camera_type_name;
    } expected[4] = {
        { ZCSR_LINEAR_ENV_2D, "2d",
          "zcsr.linear.env.2d", "zcsr_camera_2d" },
        { ZCSR_LINEAR_ENV_2_5D, "2_5d",
          "zcsr.linear.env.2_5d", "zcsr_camera_2_5d" },
        { ZCSR_LINEAR_ENV_3D_ORTHO, "3d_ortho",
          "zcsr.linear.env.3d_ortho", "zcsr_camera_3d_ortho" },
        { ZCSR_LINEAR_ENV_3D_PERSPECTIVE, "3d_perspective",
          "zcsr.linear.env.3d_perspective", "zcsr_camera_3d_persp" }
    };
    const zcsr_linear_env* descs[4];
    int i;

    CHECK(zcsr_linear_space_env_count() == 4, "env count is 4");
    CHECK(zcsr_linear_space_backend_count() == 4, "backend count is 4");

    for (i = 0; i < 4; ++i) {
        const zcsr_linear_env_identity* identity;
        const zcsr_linear_env* env;
        zcsr_linear_env_id round_trip;

        CHECK(zcsr_linear_space_env_id_at(i, &round_trip),
              "env id enumeration in range");
        CHECK(round_trip == expected[i].id, "env id enumeration stable");

        identity = zcsr_linear_space_env_identity(expected[i].id);
        CHECK(identity != NULL, "identity present");
        CHECK(identity->env_id == expected[i].id, "identity env id");
        CHECK(strcmp(identity->env_name, expected[i].env_name) == 0,
              "identity env name stable");
        CHECK(strcmp(identity->descriptor_id, expected[i].descriptor_id) == 0,
              "identity descriptor id matches spec");
        CHECK(strcmp(identity->camera_type_name,
                     expected[i].camera_type_name) == 0,
              "identity camera type name");

        env = zcsr_linear_space_select_env(expected[i].id);
        CHECK(env != NULL, "factory descriptor non-NULL");
        CHECK(env->id != NULL, "descriptor id non-NULL");
        CHECK(strcmp(env->id, identity->descriptor_id) == 0,
              "factory descriptor id matches identity");
        CHECK(env->config_valid != NULL, "descriptor config_valid slot");
        CHECK(env->project != NULL, "descriptor project slot");
        CHECK(env->shadow != NULL, "descriptor shadow slot");
        CHECK(env->palette != NULL, "descriptor palette slot");
        CHECK(env->light != NULL, "descriptor light slot");
        descs[i] = env;
    }

    CHECK(descs[0] != descs[1] && descs[0] != descs[2] &&
          descs[0] != descs[3] && descs[1] != descs[2] &&
          descs[1] != descs[3] && descs[2] != descs[3],
          "four descriptors are distinct");

    /* Unknown ids resolve to NULL / "unknown", never a fallback descriptor. */
    CHECK(zcsr_linear_space_env_identity((zcsr_linear_env_id)99) == NULL,
          "unknown env identity NULL");
    CHECK(zcsr_linear_space_select_env((zcsr_linear_env_id)99) == NULL,
          "unknown env select_env NULL");
    CHECK(strcmp(zcsr_linear_space_env_name((zcsr_linear_env_id)99),
                 "unknown") == 0, "unknown env name");
}

/* ---- section 1b: enum COUNT / table static binding ---------------------- */

static void test_enum_count_binding(void)
{
    int i;
    int j;
    int n;

    /* The terminal COUNT members are the single source for the table sizes. */
    CHECK(ZCSR_LINEAR_ENV_COUNT == 4, "env enum terminal COUNT is 4");
    CHECK(ZCSR_LINEAR_BACKEND_COUNT == 4, "backend enum terminal COUNT is 4");
    CHECK(zcsr_linear_space_env_count() == (int)ZCSR_LINEAR_ENV_COUNT,
          "env_count equals enum terminal COUNT");
    CHECK(zcsr_linear_space_backend_count() == (int)ZCSR_LINEAR_BACKEND_COUNT,
          "backend_count equals enum terminal COUNT");
    CHECK(zcsr_linear_space_env_identity(ZCSR_LINEAR_ENV_COUNT) == NULL,
          "COUNT is not a valid env id");
    CHECK(zcsr_linear_space_backend_slot(ZCSR_LINEAR_BACKEND_COUNT) == NULL,
          "COUNT is not a valid backend id");

    n = zcsr_linear_space_env_count();
    for (i = 0; i < n; ++i) {
        zcsr_linear_env_id a;
        const zcsr_linear_env_identity* identity;

        CHECK(zcsr_linear_space_env_id_at(i, &a), "env_id_at covers enum");
        CHECK((int)a == i, "env_id_at index equals enum value");
        identity = zcsr_linear_space_env_identity(a);
        CHECK(identity != NULL && identity->env_id == a,
              "every env enum has an identity row");
        for (j = i + 1; j < n; ++j) {
            zcsr_linear_env_id b;
            CHECK(zcsr_linear_space_env_id_at(j, &b),
                  "pair env_id_at in range");
            CHECK(a != b, "env enum values are unique");
        }
    }
    {
        zcsr_linear_env_id out_env;
        zcsr_linear_backend out_backend;
        CHECK(!zcsr_linear_space_env_id_at(n, &out_env),
              "env_id_at rejects COUNT index");
        CHECK(!zcsr_linear_space_backend_at(n, &out_backend),
              "backend_at rejects COUNT index");
    }

    n = zcsr_linear_space_backend_count();
    for (i = 0; i < n; ++i) {
        zcsr_linear_backend a;
        const zcsr_linear_backend_slot* slot;

        CHECK(zcsr_linear_space_backend_at(i, &a),
              "backend_at covers enum");
        CHECK((int)a == i, "backend_at index equals enum value");
        slot = zcsr_linear_space_backend_slot(a);
        CHECK(slot != NULL && slot->backend == a,
              "every backend enum has a slot row");
        for (j = i + 1; j < n; ++j) {
            zcsr_linear_backend b;
            CHECK(zcsr_linear_space_backend_at(j, &b),
                  "pair backend_at in range");
            CHECK(a != b, "backend enum values are unique");
        }
    }
}

/* ---- section 2: backend slots and selection ------------------------------ */

static void test_backend_slots(void)
{
    static const struct {
        zcsr_linear_backend backend;
        const char* id;
        zcsr_linear_backend_status status;
        const char* status_name;
    } expected[4] = {
        { ZCSR_LINEAR_BACKEND_GL, "gl",
          ZCSR_LINEAR_BACKEND_IMPLEMENTED, "IMPLEMENTED" },
        { ZCSR_LINEAR_BACKEND_VULKAN, "vulkan",
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED" },
        { ZCSR_LINEAR_BACKEND_D3D12, "d3d12",
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED" },
        { ZCSR_LINEAR_BACKEND_METAL, "metal",
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED" }
    };
    const zcsr_linear_env_id envs[4] = {
        ZCSR_LINEAR_ENV_2D,
        ZCSR_LINEAR_ENV_2_5D,
        ZCSR_LINEAR_ENV_3D_ORTHO,
        ZCSR_LINEAR_ENV_3D_PERSPECTIVE
    };
    int i;
    int b;

    for (b = 0; b < 4; ++b) {
        const zcsr_linear_backend_slot* slot;
        zcsr_linear_backend round_trip;

        CHECK(zcsr_linear_space_backend_at(b, &round_trip),
              "backend enumeration in range");
        CHECK(round_trip == expected[b].backend, "backend enumeration stable");

        slot = zcsr_linear_space_backend_slot(expected[b].backend);
        CHECK(slot != NULL, "backend slot present");
        CHECK(slot->backend == expected[b].backend, "slot backend");
        CHECK(strcmp(slot->id, expected[b].id) == 0, "slot id");
        CHECK(slot->status == expected[b].status, "slot status real");
        CHECK(strcmp(slot->status_name, expected[b].status_name) == 0,
              "slot status name");
    }

    CHECK(zcsr_linear_space_backend_slot((zcsr_linear_backend)99) == NULL,
          "unknown backend slot NULL");
    CHECK(strcmp(zcsr_linear_space_backend_name((zcsr_linear_backend)99),
                 "unknown") == 0, "unknown backend name");

    /* GL is the implemented carrier: every closed environment selects on it.
     * The per-cell status must agree with the real wiring for each env×GL cell. */
    for (i = 0; i < 4; ++i) {
        zcsr_linear_space_selection selection;
        const zcsr_linear_env* env;
        zcsr_linear_backend_status cell;
        bool ok;

        cell = zcsr_linear_space_env_backend_status(envs[i],
                                                    ZCSR_LINEAR_BACKEND_GL);
        CHECK(cell == ZCSR_LINEAR_BACKEND_IMPLEMENTED,
              "GL env cell implemented");
        CHECK(strcmp(zcsr_linear_space_env_backend_status_name(
                         envs[i], ZCSR_LINEAR_BACKEND_GL),
                     "IMPLEMENTED") == 0, "GL cell status name");

        memset(&selection, 0, sizeof(selection));
        ok = zcsr_linear_space_select(envs[i], ZCSR_LINEAR_BACKEND_GL,
                                      &selection);
        CHECK(ok, "GL select succeeds");
        env = zcsr_linear_space_select_env(envs[i]);
        CHECK(selection.env_id == envs[i], "selection env id");
        CHECK(selection.env == env, "selection env points to descriptor");
        CHECK(selection.backend != NULL, "selection backend slot");
        CHECK(selection.backend->backend == ZCSR_LINEAR_BACKEND_GL,
              "selection backend is GL");
        CHECK(selection.backend->status == ZCSR_LINEAR_BACKEND_IMPLEMENTED,
              "GL slot implemented");
    }

    /* Per-cell truth table: every reserved backend × every environment cell is
     * TARGET_UNIMPLEMENTED, and select refuses it without touching *out. */
    for (b = 1; b < 4; ++b) {
        for (i = 0; i < 4; ++i) {
            CHECK(zcsr_linear_space_env_backend_status(
                      envs[i], expected[b].backend) ==
                  ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
                  "reserved env cell unimplemented");
            CHECK(strcmp(zcsr_linear_space_env_backend_status_name(
                             envs[i], expected[b].backend),
                         "TARGET_UNIMPLEMENTED") == 0,
                  "reserved cell status name");
        }
    }

    /* Reserved carriers refuse selection: no rename, no fake success, out is
     * left untouched. */
    for (b = 1; b < 4; ++b) {
        for (i = 0; i < 4; ++i) {
            zcsr_linear_space_selection selection;
            const zcsr_linear_env* sentinel_env =
                (const zcsr_linear_env*)0xDEAD;
            const zcsr_linear_backend_slot* sentinel_slot =
                (const zcsr_linear_backend_slot*)0xDEAD;
            bool ok;

            selection.env_id = (zcsr_linear_env_id)-1;
            selection.env = sentinel_env;
            selection.backend = sentinel_slot;

            ok = zcsr_linear_space_select(envs[i], expected[b].backend,
                                          &selection);
            CHECK(!ok, "reserved backend select fails");
            CHECK(selection.env_id == (zcsr_linear_env_id)-1,
                  "failed select leaves env_id untouched");
            CHECK(selection.env == sentinel_env,
                  "failed select leaves env untouched");
            CHECK(selection.backend == sentinel_slot,
                  "failed select leaves backend untouched");
            CHECK(expected[b].status ==
                  ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
                  "reserved backend reported unimplemented");
        }
    }

    /* Unknown backend / unknown env both fail. */
    {
        zcsr_linear_space_selection selection;
        selection.env_id = (zcsr_linear_env_id)-1;
        selection.env = (const zcsr_linear_env*)0xDEAD;
        selection.backend = (const zcsr_linear_backend_slot*)0xDEAD;
        CHECK(!zcsr_linear_space_select(ZCSR_LINEAR_ENV_2D,
                                       (zcsr_linear_backend)99, &selection),
              "unknown backend select fails");
        CHECK(selection.env == (const zcsr_linear_env*)0xDEAD,
              "unknown backend leaves out untouched");
        CHECK(!zcsr_linear_space_select((zcsr_linear_env_id)99,
                                       ZCSR_LINEAR_BACKEND_GL, &selection),
              "unknown env select fails");
        CHECK(selection.env_id == (zcsr_linear_env_id)-1,
              "unknown env leaves out untouched");
        CHECK(zcsr_linear_space_env_backend_status(
                  (zcsr_linear_env_id)99, ZCSR_LINEAR_BACKEND_GL) ==
              ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
              "unknown env cell unimplemented");
        CHECK(strcmp(zcsr_linear_space_env_backend_status_name(
                         (zcsr_linear_env_id)99,
                         ZCSR_LINEAR_BACKEND_GL), "unknown") == 0,
              "unknown env cell status name");
    }
}

/* ---- section 3: closed environments reject mismatched configs ------------- */

static void test_env_mutex(void)
{
    zcsr_env_config cfg2d;
    zcsr_env_config cfg25;
    zcsr_env_config cfg3o;
    zcsr_env_config cfg3p;
    zcsr_mat4 view = mat4_identity();
    zcsr_mat4 projection = mat4_identity();
    const zcsr_linear_env* env2d;
    const zcsr_linear_env* env25;
    const zcsr_linear_env* env3o;
    const zcsr_linear_env* env3p;

    zcsr_env_config_2d(&cfg2d, 320, 240, 0.0f, 0.0f, 2.0f);
    zcsr_env_config_2_5d(&cfg25, 320, 240, 0.0f, 0.0f, 2.0f, 0.5f);
    zcsr_env_config_3d(&cfg3o, ZCSR_LINEAR_ENV_3D_ORTHO,
                       320, 240, &view, &projection);
    projection.m[11] = -1.0f;
    projection.m[15] = 0.0f;
    zcsr_env_config_3d(&cfg3p, ZCSR_LINEAR_ENV_3D_PERSPECTIVE,
                       320, 240, &view, &projection);

    env2d = zcsr_linear_space_select_env(ZCSR_LINEAR_ENV_2D);
    env25 = zcsr_linear_space_select_env(ZCSR_LINEAR_ENV_2_5D);
    env3o = zcsr_linear_space_select_env(ZCSR_LINEAR_ENV_3D_ORTHO);
    env3p = zcsr_linear_space_select_env(ZCSR_LINEAR_ENV_3D_PERSPECTIVE);

    CHECK(env2d->config_valid(&cfg2d), "2d accepts its own config");
    CHECK(env25->config_valid(&cfg25), "2.5d accepts its own config");
    CHECK(env3o->config_valid(&cfg3o), "3d ortho accepts its own config");
    CHECK(env3p->config_valid(&cfg3p), "3d perspective accepts its own config");

    /* A config tagged for another environment is refused, never reinterpreted. */
    CHECK(!env2d->config_valid(&cfg25), "2d rejects 2.5d config");
    CHECK(!env2d->config_valid(&cfg3o), "2d rejects 3d ortho config");
    CHECK(!env2d->config_valid(&cfg3p), "2d rejects 3d perspective config");

    CHECK(!env25->config_valid(&cfg2d), "2.5d rejects 2d config");
    CHECK(!env25->config_valid(&cfg3o), "2.5d rejects 3d ortho config");
    CHECK(!env25->config_valid(&cfg3p), "2.5d rejects 3d perspective config");

    CHECK(!env3o->config_valid(&cfg2d), "3d ortho rejects 2d config");
    CHECK(!env3o->config_valid(&cfg25), "3d ortho rejects 2.5d config");
    CHECK(!env3o->config_valid(&cfg3p), "3d ortho rejects perspective config");

    CHECK(!env3p->config_valid(&cfg2d), "3d perspective rejects 2d config");
    CHECK(!env3p->config_valid(&cfg25), "3d perspective rejects 2.5d config");
    CHECK(!env3p->config_valid(&cfg3o), "3d perspective rejects ortho config");
}

/* ---- section 4: coordinator → Light2D minimal input -------------------- */

static void test_light2d_mapping(void)
{
    zcsr_light2d_env_input in2d;
    zcsr_light2d_env_input canonical2d;
    zcsr_light2d_env_input in25;
    zcsr_light2d_env_input canonical25;
    zcsr_light2d_env_input in3o;
    zcsr_light2d_env_input in3p;
    zcsr_light point;
    zcsr_light parallel;
    zcsr_light spot;
    zcsr_linear_space_selection sel2d;
    zcsr_linear_space_selection sel25;
    zcsr_linear_space_selection sel3o;
    zcsr_linear_space_selection sel3p;

    CHECK(zcsr_linear_space_select(ZCSR_LINEAR_ENV_2D, ZCSR_LINEAR_BACKEND_GL,
                                  &sel2d), "select 2d on GL");
    CHECK(zcsr_linear_space_select(ZCSR_LINEAR_ENV_2_5D,
                                  ZCSR_LINEAR_BACKEND_GL, &sel25),
          "select 2.5d on GL");
    CHECK(zcsr_linear_space_select(ZCSR_LINEAR_ENV_3D_ORTHO,
                                  ZCSR_LINEAR_BACKEND_GL, &sel3o),
          "select 3d ortho on GL");
    CHECK(zcsr_linear_space_select(ZCSR_LINEAR_ENV_3D_PERSPECTIVE,
                                  ZCSR_LINEAR_BACKEND_GL, &sel3p),
          "select 3d perspective on GL");

    /* 2D mapping matches the canonical contract and validates. */
    CHECK(coordinator_map_light2d_input(&sel2d, &in2d),
          "coordinator maps 2d env");
    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2D, &canonical2d),
          "canonical 2d make");
    CHECK(memcmp(&in2d, &canonical2d, sizeof(in2d)) == 0,
          "2d input matches canonical");
    CHECK(zcsr_light2d_env_input_is_valid(&in2d), "2d input valid");

    /* 2.5D mapping matches the canonical contract and validates. */
    CHECK(coordinator_map_light2d_input(&sel25, &in25),
          "coordinator maps 2.5d env");
    CHECK(zcsr_light2d_env_input_make(ZCSR_LIGHT2D_ENV_2_5D, &canonical25),
          "canonical 2.5d make");
    CHECK(memcmp(&in25, &canonical25, sizeof(in25)) == 0,
          "2.5d input matches canonical");
    CHECK(zcsr_light2d_env_input_is_valid(&in25), "2.5d input valid");

    make_light(&point, ZCSR_LIGHT_POINT);
    make_light(&parallel, ZCSR_LIGHT_PARALLEL);
    make_light(&spot, ZCSR_LIGHT_SPOT);

    /* ENV_2D: point + parallel accepted, spot rejected. */
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &point),
          "2d accepts point");
    CHECK(zcsr_light2d_env_input_accepts_light(&in2d, &parallel),
          "2d accepts parallel");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in2d, &spot),
          "2d rejects spot");

    /* ENV_2_5D: point only; parallel and spot rejected. */
    CHECK(zcsr_light2d_env_input_accepts_light(&in25, &point),
          "2.5d accepts point");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in25, &parallel),
          "2.5d rejects parallel");
    CHECK(!zcsr_light2d_env_input_accepts_light(&in25, &spot),
          "2.5d rejects spot");

    /* 3D environments have no Light2D carrier: mapping fails and leaves the
     * caller's input untouched, so no Light2D input is produced for them. */
    {
        const zcsr_light2d_env_kind sentinel =
            (zcsr_light2d_env_kind)-1;
        in3o.kind = sentinel;
        in3p.kind = sentinel;
        CHECK(!coordinator_map_light2d_input(&sel3o, &in3o),
              "3d ortho does not map to Light2D");
        CHECK(!coordinator_map_light2d_input(&sel3p, &in3p),
              "3d perspective does not map to Light2D");
        CHECK(in3o.kind == sentinel, "3d ortho input left untouched");
        CHECK(in3p.kind == sentinel, "3d perspective input left untouched");
    }
}

int main(void)
{
    test_env_identities();
    test_enum_count_binding();
    test_backend_slots();
    test_env_mutex();
    test_light2d_mapping();

    if (failures == 0) {
        printf("linear_space: %d checks passed\n", checks);
        return 0;
    }
    printf("FAIL: linear_space: %d/%d checks failed\n", failures, checks);
    return 1;
}
