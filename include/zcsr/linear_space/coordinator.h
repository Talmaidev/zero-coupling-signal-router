#ifndef ZCSR_LINEAR_SPACE_COORDINATOR_H
#define ZCSR_LINEAR_SPACE_COORDINATOR_H
/* zcsr/linear_space/coordinator.h — external coordinator for the four closed
 * render environments.
 *
 * The coordinator is the only public selector over the environment × backend
 * axes. One product profile picks exactly one closed environment: a projection
 * identity together with its own S (shadow/visibility), P (palette), L (light)
 * and FX set, returned as a whole through the unique environment factory.
 * There is no entry that picks one environment's projection and another's
 * subsystem, and no standalone S/P/L selector.
 *
 * The backend slots are independent adaptation slots: each carrier API gets
 * its own slot, with its real implementation status. GL is the only
 * implemented carrier; Vulkan / D3D12 / Metal are reserved target slots.
 *
 * This header is pure C, zero-heap, backend-neutral: it includes no GL,
 * Vulkan, D3D12 or Metal header and calls no carrier API. It does not pull in
 * zcsr/light2d.h or zcsr/gl_render.h; the coordinator maps a selected
 * environment onto the carrier's own minimal input contract.
 */

#include <stdbool.h>

#include "zcsr/linear_space/env.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Renderer carrier slots. The X-list is the single source for both the enum
 * and the static descriptor table; values are stable and must not be
 * renumbered. ZCSR_LINEAR_BACKEND_COUNT is the terminal count and is not a
 * valid backend. */
#define ZCSR_LINEAR_BACKEND_LIST(X) \
    X(ZCSR_LINEAR_BACKEND_GL, "gl", ZCSR_LINEAR_BACKEND_IMPLEMENTED, "IMPLEMENTED") \
    X(ZCSR_LINEAR_BACKEND_VULKAN, "vulkan", ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED") \
    X(ZCSR_LINEAR_BACKEND_D3D12, "d3d12", ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED") \
    X(ZCSR_LINEAR_BACKEND_METAL, "metal", ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED, "TARGET_UNIMPLEMENTED")

typedef enum zcsr_linear_backend {
#define ZCSR_LINEAR_BACKEND_ENUM_MEMBER(id, token, status, status_name) id,
    ZCSR_LINEAR_BACKEND_LIST(ZCSR_LINEAR_BACKEND_ENUM_MEMBER)
#undef ZCSR_LINEAR_BACKEND_ENUM_MEMBER
    ZCSR_LINEAR_BACKEND_COUNT
} zcsr_linear_backend;

/* Real implementation status of a carrier slot. Reserved targets are never
 * reported as implemented. */
typedef enum zcsr_linear_backend_status {
    ZCSR_LINEAR_BACKEND_IMPLEMENTED = 0,
    ZCSR_LINEAR_BACKEND_TARGET_UNIMPLEMENTED
} zcsr_linear_backend_status;

/* One carrier adaptation slot. `id` is a stable short token; `status_name` is
 * the readable status label. */
typedef struct zcsr_linear_backend_slot {
    zcsr_linear_backend backend;
    const char* id;
    zcsr_linear_backend_status status;
    const char* status_name;
} zcsr_linear_backend_slot;

/* Stable public identity of one closed environment: the strong enum id, its
 * short env name, the descriptor id the factory returns, and the target
 * camera-type name. The descriptor id must match env->id from the factory. */
typedef struct zcsr_linear_env_identity {
    zcsr_linear_env_id env_id;
    const char* env_name;
    const char* descriptor_id;
    const char* camera_type_name;
} zcsr_linear_env_identity;

/* A successful selection: one closed environment descriptor plus one carrier
 * slot. The coordinator never splices a projection from one environment with
 * an S/P/L formula from another. */
typedef struct zcsr_linear_space_selection {
    zcsr_linear_env_id env_id;
    const zcsr_linear_env* env;
    const zcsr_linear_backend_slot* backend;
} zcsr_linear_space_selection;

/* Number of closed environments (4) and carrier slots (4). */
int zcsr_linear_space_env_count(void);
int zcsr_linear_space_backend_count(void);

/* Enumerate environments / backends by index in [0, count). Returns false for
 * an out-of-range index and leaves *out untouched. */
bool zcsr_linear_space_env_id_at(int index, zcsr_linear_env_id* out);
bool zcsr_linear_space_backend_at(int index, zcsr_linear_backend* out);

/* Identity descriptor for `id`; NULL for an unknown environment id. */
const zcsr_linear_env_identity* zcsr_linear_space_env_identity(
    zcsr_linear_env_id id);

/* Resolve an environment through its unique factory and return the complete
 * closed descriptor; NULL for an unknown environment id. */
const zcsr_linear_env* zcsr_linear_space_select_env(zcsr_linear_env_id id);

/* Carrier slot for `backend`; NULL for an unknown backend. */
const zcsr_linear_backend_slot* zcsr_linear_space_backend_slot(
    zcsr_linear_backend backend);

/* Per-cell implementation status of one environment × backend slot. The
 * carrier slots are independent: a single GL=IMPLEMENTED slot flag must not
 * mask an unimplemented env×backend cell. The returned status reflects the
 * real wiring for that cell, not a slot-wide override. Unknown env or backend
 * resolves to TARGET_UNIMPLEMENTED (never a fabricated success). */
zcsr_linear_backend_status zcsr_linear_space_env_backend_status(
    zcsr_linear_env_id env_id, zcsr_linear_backend backend);

/* Readable status label for one env×backend cell; "unknown" for an unknown
 * env or backend (never NULL). */
const char* zcsr_linear_space_env_backend_status_name(
    zcsr_linear_env_id env_id, zcsr_linear_backend backend);

/* Select one closed environment on one carrier. Writes *out only when the
 * environment is valid, the backend is valid, and that env×backend cell is
 * IMPLEMENTED. Returns false (and leaves *out untouched) for an unknown env,
 * unknown backend, or a TARGET_UNIMPLEMENTED cell. There is no fallback
 * that renames or fakes an unavailable carrier. */
bool zcsr_linear_space_select(zcsr_linear_env_id env_id,
                             zcsr_linear_backend backend,
                             zcsr_linear_space_selection* out);

/* Short names; "unknown" for an unknown id (never NULL). */
const char* zcsr_linear_space_env_name(zcsr_linear_env_id id);
const char* zcsr_linear_space_backend_name(zcsr_linear_backend backend);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LINEAR_SPACE_COORDINATOR_H */
