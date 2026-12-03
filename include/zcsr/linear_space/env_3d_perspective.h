#ifndef ZCSR_LINEAR_SPACE_ENV_3D_PERSPECTIVE_H
#define ZCSR_LINEAR_SPACE_ENV_3D_PERSPECTIVE_H
#include "zcsr/linear_space/env.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Closed 3D perspective environment: central projection, perspective shadow
 * map, material albedo + tint + distance grade, point/spot light. */
const zcsr_linear_env* zcsr_linear_env_3d_perspective(void);
#ifdef __cplusplus
}
#endif
#endif /* ZCSR_LINEAR_SPACE_ENV_3D_PERSPECTIVE_H */
