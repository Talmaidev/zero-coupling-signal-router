/* modules/linear_space/linear_space.c — external coordinator aggregation.
 *
 * Pure C, zero-heap, backend-neutral. This module only aggregates the four
 * existing closed-environment factories and the static environment/backend
 * descriptor tables defined in zcsr/linear_space/coordinator.h. It holds no
 * projection, S/P/L formula, heap state or carrier dependency of its own.
 */

#include "zcsr/linear_space/coordinator.h"

#include "zcsr/linear_space/env_2d.h"
#include "zcsr/linear_space/env_2_5d.h"
#include "zcsr/linear_space/env_3d_ortho.h"
#include "zcsr/linear_space/env_3d_perspective.h"

#define ZCSR_LINEAR_SPACE_ENV_COUNT 4
#define ZCSR_LINEAR_SPACE_BACKEND_COUNT 4

/* The descriptor tables and cell_status are indexed by enum value; keep the
 * public enums pinned to their table order so a renumbering cannot silently
 * index past a row or column. */
_Static_assert(ZCSR_LINEAR_ENV_2D == 0 && ZCSR_LINEAR_ENV_2_5D == 1 &&
                   ZCSR_LINEAR_ENV_3D_ORTHO == 2 &&
                   ZCSR_LINEAR_ENV_3D_PERSPECTIVE == 3,
               "linear env enum order must match the static tables");
_Static_assert(ZCSR_LINEAR_BACKEND_GL == 0 && ZCSR_LINEAR_BACKEND_VULKAN == 1 &&
                   ZCSR_LINEAR_BACKEND_D3D12 == 2 &&
                   ZCSR_LINEAR_BACKEND_METAL == 3,
               "linear backend enum order must match the static tables");

/* ---- static descriptor tables ------------------------------------------- */

static const zcsr_linear_env_identity env_identities[ZCSR_LINEAR_SPACE_ENV_COUNT] = {
    {
        ZCSR_LINEAR_ENV_2D,
        "2d",
        "zcsr.linear.env.2d",
        "zcsr_camera_2d"
    },
    {
        ZCSR_LINEAR_ENV_2_5D,
        "2_5d",
        "zcsr.linear.env.2_5d",
        "zcsr_camera_2_5d"
    },
    {
        ZCSR_LINEAR_ENV_3D_ORTHO,
        "3d_ortho",
        "zcsr.linear.env.3d_ortho",
        "zcsr_camera_3d_ortho"
    },
    {
        ZCSR_LINEAR_ENV_3D_PERSPECTIVE,
        "3d_perspective",
        "zcsr.linear.env.3d_perspective",
        "zcsr_camera_3d_persp"
    }
};

static const zcsr_linear_backend_slot backend_slots[ZCSR_LINEAR_SPACE_BACKEND_COUNT] = {
    {
        ZCSR_LINEAR_BACKEND_GL,
        "gl",
        ZCSR_LINEAR_BACKEND_IMPLEMENTED,
        "IMPLEMENTED"
    },
    {
        ZCSR_LINEAR_BACKEND_VULKAN,
        "vulkan",
        ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
        "TARGET_UNIMPLEMENTED"
    },
    {
        ZCSR_LINEAR_BACKEND_D3D12,
        "d3d12",
        ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
        "TARGET_UNIMPLEMENTED"
    },
    {
        ZCSR_LINEAR_BACKEND_METAL,
        "metal",
        ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
        "TARGET_UNIMPLEMENTED"
    }
};

/* ---- per-cell implementation status ---------------------------------------
 * Rows: the four closed environments. Columns: the four carrier slots.
 *
 * GL is the only wired carrier:
 *   - 2D / 2.5D: Light2D / gl_l2d_geo / scene_submit carrier + camera.
 *   - 3D_ORTHO / 3D_PERSPECTIVE: the neutral 3D runtime binding consumed by the
 *     GL 3D carrier, with audit tests exercising the begin/draw boundary.
 * Vulkan / D3D12 / Metal are reserved target slots: every cell is
 * TARGET_UNIMPLEMENTED. This table is the single source of truth for both the
 * public per-cell query and zcsr_linear_space_select; the slot-wide `status`
 * field below is a display label only. */
static const zcsr_linear_backend_status cell_status
    [ZCSR_LINEAR_SPACE_ENV_COUNT][ZCSR_LINEAR_SPACE_BACKEND_COUNT] = {
        /* 2D */
        { ZCSR_LINEAR_BACKEND_IMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED },
        /* 2.5D */
        { ZCSR_LINEAR_BACKEND_IMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED },
        /* 3D_ORTHO */
        { ZCSR_LINEAR_BACKEND_IMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED },
        /* 3D_PERSPECTIVE */
        { ZCSR_LINEAR_BACKEND_IMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED,
          ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED }
    };

/* ---- local helpers -------------------------------------------------------- */

static bool env_id_valid(zcsr_linear_env_id id)
{
    return id == ZCSR_LINEAR_ENV_2D ||
           id == ZCSR_LINEAR_ENV_2_5D ||
           id == ZCSR_LINEAR_ENV_3D_ORTHO ||
           id == ZCSR_LINEAR_ENV_3D_PERSPECTIVE;
}

static bool backend_valid(zcsr_linear_backend backend)
{
    return backend == ZCSR_LINEAR_BACKEND_GL ||
           backend == ZCSR_LINEAR_BACKEND_VULKAN ||
           backend == ZCSR_LINEAR_BACKEND_D3D12 ||
           backend == ZCSR_LINEAR_BACKEND_METAL;
}

static const zcsr_linear_env* env_factory(zcsr_linear_env_id id)
{
    switch (id) {
        case ZCSR_LINEAR_ENV_2D:
            return zcsr_linear_env_2d();
        case ZCSR_LINEAR_ENV_2_5D:
            return zcsr_linear_env_2_5d();
        case ZCSR_LINEAR_ENV_3D_ORTHO:
            return zcsr_linear_env_3d_ortho();
        case ZCSR_LINEAR_ENV_3D_PERSPECTIVE:
            return zcsr_linear_env_3d_perspective();
    }
    return NULL;
}

/* ---- public API ----------------------------------------------------------- */

int zcsr_linear_space_env_count(void)
{
    return ZCSR_LINEAR_SPACE_ENV_COUNT;
}

int zcsr_linear_space_backend_count(void)
{
    return ZCSR_LINEAR_SPACE_BACKEND_COUNT;
}

bool zcsr_linear_space_env_id_at(int index, zcsr_linear_env_id* out)
{
    if (out == NULL) return false;
    if (index < 0 || index >= ZCSR_LINEAR_SPACE_ENV_COUNT) return false;
    *out = env_identities[index].env_id;
    return true;
}

bool zcsr_linear_space_backend_at(int index, zcsr_linear_backend* out)
{
    if (out == NULL) return false;
    if (index < 0 || index >= ZCSR_LINEAR_SPACE_BACKEND_COUNT) return false;
    *out = backend_slots[index].backend;
    return true;
}

const zcsr_linear_env_identity* zcsr_linear_space_env_identity(
    zcsr_linear_env_id id)
{
    int i;
    for (i = 0; i < ZCSR_LINEAR_SPACE_ENV_COUNT; ++i) {
        if (env_identities[i].env_id == id) return &env_identities[i];
    }
    return NULL;
}

const zcsr_linear_env* zcsr_linear_space_select_env(zcsr_linear_env_id id)
{
    if (!env_id_valid(id)) return NULL;
    return env_factory(id);
}

const zcsr_linear_backend_slot* zcsr_linear_space_backend_slot(
    zcsr_linear_backend backend)
{
    int i;
    for (i = 0; i < ZCSR_LINEAR_SPACE_BACKEND_COUNT; ++i) {
        if (backend_slots[i].backend == backend) return &backend_slots[i];
    }
    return NULL;
}

zcsr_linear_backend_status zcsr_linear_space_env_backend_status(
    zcsr_linear_env_id env_id, zcsr_linear_backend backend)
{
    if (!env_id_valid(env_id) || !backend_valid(backend)) {
        return ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED;
    }
    return cell_status[env_id][backend];
}

const char* zcsr_linear_space_env_backend_status_name(
    zcsr_linear_env_id env_id, zcsr_linear_backend backend)
{
    zcsr_linear_backend_status status =
        zcsr_linear_space_env_backend_status(env_id, backend);
    if (!env_id_valid(env_id) || !backend_valid(backend)) return "unknown";
    return status == ZCSR_LINEAR_BACKEND_IMPLEMENTED
               ? "IMPLEMENTED"
               : "TARGET_UNIMPLEMENTED";
}

bool zcsr_linear_space_select(zcsr_linear_env_id env_id,
                             zcsr_linear_backend backend,
                             zcsr_linear_space_selection* out)
{
    const zcsr_linear_env* env;
    const zcsr_linear_backend_slot* slot;

    if (out == NULL) return false;
    if (!env_id_valid(env_id)) return false;
    if (!backend_valid(backend)) return false;

    env = env_factory(env_id);
    slot = &backend_slots[backend];
    if (env == NULL) return false;
    if (cell_status[env_id][backend] != ZCSR_LINEAR_BACKEND_IMPLEMENTED) {
        return false;
    }

    out->env_id = env_id;
    out->env = env;
    out->backend = slot;
    return true;
}

const char* zcsr_linear_space_env_name(zcsr_linear_env_id id)
{
    const zcsr_linear_env_identity* identity =
        zcsr_linear_space_env_identity(id);
    return identity != NULL ? identity->env_name : "unknown";
}

const char* zcsr_linear_space_backend_name(zcsr_linear_backend backend)
{
    const zcsr_linear_backend_slot* slot =
        zcsr_linear_space_backend_slot(backend);
    return slot != NULL ? slot->id : "unknown";
}
