#ifndef ZCSR_LINEAR_SPACE_ENV_2_5D_H
#define ZCSR_LINEAR_SPACE_ENV_2_5D_H
#include "zcsr/linear_space/env.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Closed 2.5D environment: height-shear projection, height-prism ray shadow,
 * ramp + height tint, 3D distance + N·L light. */
const zcsr_linear_env* zcsr_linear_env_2_5d(void);
#ifdef __cplusplus
}
#endif
#endif /* ZCSR_LINEAR_SPACE_ENV_2_5D_H */
