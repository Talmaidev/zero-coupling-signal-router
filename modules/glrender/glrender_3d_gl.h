#ifndef ZCSR_GLRENDER_3D_GL_H
#define ZCSR_GLRENDER_3D_GL_H
/* Module-private GL bridge for the 3D baseline only.
 *
 * glUniformMatrix4fv is GL 2.0 on desktop and is not part of the minimal
 * vendored 2D loader. macOS declares it through OpenGL/gl3.h; Windows/Linux/
 * Android resolve it through the platform proc-address hook. Keeping this
 * bridge out of third_party/glad means the vendored loader stays untouched.
 * Include only after glrender_internal.h (zcsr_gl_load_proc). */
#include "glrender_gl.h"

typedef void (GLAPIENTRY *zcsr_gl_uniform_matrix4fv_fn)(GLint location, GLsizei count,
                                                        GLboolean transpose,
                                                        const GLfloat* value);
static inline void zcsr_gl_uniform_matrix4fv(GLint location, const GLfloat* value) {
    static zcsr_gl_uniform_matrix4fv_fn fn;
    if (!fn) {
        zcsr_gl_load_proc(&fn, sizeof fn, "glUniformMatrix4fv");
    }
    if (fn) fn(location, 1, GL_FALSE, value);
}

#endif /* ZCSR_GLRENDER_3D_GL_H */
