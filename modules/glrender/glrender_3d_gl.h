#ifndef ZCSR_GLRENDER_3D_GL_H
#define ZCSR_GLRENDER_3D_GL_H
/* Module-private GL bridge for the 3D baseline only.
 *
 * glUniformMatrix4fv is GL 2.0 on desktop and is not part of the minimal
 * vendored 2D loader. It is a module-local slot resolved once during 3D init
 * for the current context (never per draw and never through a global table).
 * Keeping this bridge out of third_party/glad means the vendored loader stays
 * untouched. */
#include "glrender_gl.h"

typedef zcsr_pfn_uniform_matrix4fv zcsr_gl_uniform_matrix4fv_fn;

/* Entry name used once during 3D init (never resolved per draw). */
#define ZCSR_GL_3D_UNIFORM_MATRIX4FV_NAME "glUniformMatrix4fv"

void zcsr_gl_3d_gl_reset(void);
bool zcsr_gl_uniform_matrix4fv_available(void);
void zcsr_gl_uniform_matrix4fv(GLint location, const GLfloat* value);

#endif /* ZCSR_GLRENDER_3D_GL_H */