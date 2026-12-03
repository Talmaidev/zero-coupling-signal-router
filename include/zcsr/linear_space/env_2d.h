#ifndef ZCSR_LINEAR_SPACE_ENV_2D_H
#define ZCSR_LINEAR_SPACE_ENV_2D_H
#include "zcsr/linear_space/env.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Closed 2D environment: similarity projection, 2D mask shadow, palette/ramp,
 * radial light without N·L. */
const zcsr_linear_env* zcsr_linear_env_2d(void);
#ifdef __cplusplus
}
#endif
#endif /* ZCSR_LINEAR_SPACE_ENV_2D_H */
