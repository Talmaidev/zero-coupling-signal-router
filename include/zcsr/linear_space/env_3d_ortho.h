#ifndef ZCSR_LINEAR_SPACE_ENV_3D_ORTHO_H
#define ZCSR_LINEAR_SPACE_ENV_3D_ORTHO_H
#include "zcsr/linear_space/env.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Closed 3D orthographic environment: parallel projection, ortho shadow map,
 * material albedo + tint, parallel light. */
const zcsr_linear_env* zcsr_linear_env_3d_ortho(void);
#ifdef __cplusplus
}
#endif
#endif /* ZCSR_LINEAR_SPACE_ENV_3D_ORTHO_H */
