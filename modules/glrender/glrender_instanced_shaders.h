#ifndef ZCSR_GLRENDER_INSTANCED_SHADERS_H
#define ZCSR_GLRENDER_INSTANCED_SHADERS_H
/* Shader source for the instanced sprite programs.
 *
 * The layout tier selects the vertex contract here; glrender_instanced.c
 * only compiles and links the returned sources. Keeping the GLSL strings
 * out of the draw/VAO translation unit makes the tier choice visible next
 * to the shader it changes. */

const char* zcsr_gl_inst_general_vertex_source(void);
const char* zcsr_gl_inst_general_fragment_source(void);
const char* zcsr_gl_inst_mul_vertex_source(void);
const char* zcsr_gl_inst_mul_fragment_source(void);
const char* zcsr_gl_inst_plain_vertex_source(void);
const char* zcsr_gl_inst_plain_fragment_source(void);

#endif /* ZCSR_GLRENDER_INSTANCED_SHADERS_H */
