#ifndef ZCSR_LINEAR_SPACE_LIGHT2D_BRIDGE_H
#define ZCSR_LINEAR_SPACE_LIGHT2D_BRIDGE_H
/* zcsr/linear_space/light2d_bridge.h — boundary bridge between the coordinator
 * closed environment contract and the Light2D minimal input contract.
 *
 * This header is the only place that pairs a linear-space coordinator id with
 * a Light2D env kind. light2d.h itself stays environment-agnostic: it includes
 * no linear_space/env.h and declares no coordinator mapping. The bridge pulls
 * coordinator.h (which brings env.h) and light2d.h, and exposes the mapping
 * helper below. The implementation lives in modules/light2d/light2d.c.
 */

#include "zcsr/linear_space/coordinator.h"
#include "zcsr/light2d.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Pure mapping helper: translate a closed coordinator environment id onto the
 * minimal Light2D environment kind. Only ZCSR_LINEAR_ENV_2D -> ENV_2D and
 * ZCSR_LINEAR_ENV_2_5D -> ENV_2_5D map; the 3D ids return false and leave *out
 * untouched. This does not consult the environment selector and stores no
 * whole environment object. */
bool zcsr_light2d_env_kind_from_linear_env(zcsr_linear_env_id env_id,
                                          zcsr_light2d_env_kind* out);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_LINEAR_SPACE_LIGHT2D_BRIDGE_H */
