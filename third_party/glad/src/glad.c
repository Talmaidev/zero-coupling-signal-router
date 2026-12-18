#include "glad/glad.h"

PFNGLGENVERTEXARRAYSPROC glad_glGenVertexArrays;
PFNGLBINDVERTEXARRAYPROC glad_glBindVertexArray;
PFNGLDELETEVERTEXARRAYSPROC glad_glDeleteVertexArrays;
PFNGLGENBUFFERSPROC glad_glGenBuffers;
PFNGLBINDBUFFERPROC glad_glBindBuffer;
PFNGLBUFFERDATAPROC glad_glBufferData;
PFNGLBUFFERSUBDATAPROC glad_glBufferSubData;
PFNGLDELETEBUFFERSPROC glad_glDeleteBuffers;
PFNGLCREATESHADERPROC glad_glCreateShader;
PFNGLSHADERSOURCEPROC glad_glShaderSource;
PFNGLCOMPILESHADERPROC glad_glCompileShader;
PFNGLGETSHADERIVPROC glad_glGetShaderiv;
PFNGLGETSHADERINFOLOGPROC glad_glGetShaderInfoLog;
PFNGLDELETESHADERPROC glad_glDeleteShader;
PFNGLCREATEPROGRAMPROC glad_glCreateProgram;
PFNGLATTACHSHADERPROC glad_glAttachShader;
PFNGLLINKPROGRAMPROC glad_glLinkProgram;
PFNGLGETPROGRAMIVPROC glad_glGetProgramiv;
PFNGLGETPROGRAMINFOLOGPROC glad_glGetProgramInfoLog;
PFNGLDELETEPROGRAMPROC glad_glDeleteProgram;
PFNGLUSEPROGRAMPROC glad_glUseProgram;
PFNGLGETUNIFORMLOCATIONPROC glad_glGetUniformLocation;
PFNGLUNIFORM1IPROC glad_glUniform1i;
PFNGLUNIFORM2FPROC glad_glUniform2f;
PFNGLENABLEVERTEXATTRIBARRAYPROC glad_glEnableVertexAttribArray;
PFNGLVERTEXATTRIBPOINTERPROC glad_glVertexAttribPointer;
PFNGLACTIVETEXTUREPROC glad_glActiveTexture;
PFNGLGENFRAMEBUFFERSPROC glad_glGenFramebuffers;
PFNGLBINDFRAMEBUFFERPROC glad_glBindFramebuffer;
PFNGLFRAMEBUFFERTEXTURE2DPROC glad_glFramebufferTexture2D;
PFNGLCHECKFRAMEBUFFERSTATUSPROC glad_glCheckFramebufferStatus;
PFNGLDELETEFRAMEBUFFERSPROC glad_glDeleteFramebuffers;
PFNGLVERTEXATTRIBDIVISORPROC glad_glVertexAttribDivisor;
PFNGLDRAWELEMENTSINSTANCEDPROC glad_glDrawElementsInstanced;
PFNGLDRAWARRAYSINSTANCEDPROC glad_glDrawArraysInstanced;
PFNGLUNIFORM1FPROC glad_glUniform1f;
PFNGLUNIFORM3FPROC glad_glUniform3f;
PFNGLUNIFORM4FPROC glad_glUniform4f;
PFNGLUNIFORM4FVPROC glad_glUniform4fv;
PFNGLBLENDEQUATIONPROC glad_glBlendEquation;
PFNGLBLENDFUNCSEPARATEPROC glad_glBlendFuncSeparate;
PFNGLBLENDEQUATIONSEPARATEPROC glad_glBlendEquationSeparate;
PFNGLDRAWBUFFERSPROC glad_glDrawBuffers;
PFNGLCLEARBUFFERFVPROC glad_glClearBufferfv;
PFNGLGENRENDERBUFFERSPROC glad_glGenRenderbuffers;
PFNGLBINDRENDERBUFFERPROC glad_glBindRenderbuffer;
PFNGLRENDERBUFFERSTORAGEMULTISAMPLESCENIC glad_glRenderbufferStorageMultisample;
PFNGLFRAMEBUFFERRENDERBUFFERPROC glad_glFramebufferRenderbuffer;
PFNGLBLITFRAMEBUFFERPROC glad_glBlitFramebuffer;
PFNGLDELETEBUFFERSPROC_RB glad_glDeleteRenderbuffers;
PFNGLGENERATEMIPMAPPROC glad_glGenerateMipmap;
PFNGLGENQUERIESPROC glad_glGenQueries;
PFNGLDELETEQUERIESPROC glad_glDeleteQueries;
PFNGLBEGINQUERYPROC glad_glBeginQuery;
PFNGLENDQUERYPROC glad_glEndQuery;
PFNGLGETQUERYOBJECTIVPROC glad_glGetQueryObjectiv;
PFNGLGETQUERYOBJECTUI64VPROC glad_glGetQueryObjectui64v;

typedef union {
    GLADgenericproc generic;
    PFNGLGENVERTEXARRAYSPROC glGenVertexArrays;
    PFNGLBINDVERTEXARRAYPROC glBindVertexArray;
    PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays;
    PFNGLGENBUFFERSPROC glGenBuffers;
    PFNGLBINDBUFFERPROC glBindBuffer;
    PFNGLBUFFERDATAPROC glBufferData;
    PFNGLBUFFERSUBDATAPROC glBufferSubData;
    PFNGLDELETEBUFFERSPROC glDeleteBuffers;
    PFNGLCREATESHADERPROC glCreateShader;
    PFNGLSHADERSOURCEPROC glShaderSource;
    PFNGLCOMPILESHADERPROC glCompileShader;
    PFNGLGETSHADERIVPROC glGetShaderiv;
    PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog;
    PFNGLDELETESHADERPROC glDeleteShader;
    PFNGLCREATEPROGRAMPROC glCreateProgram;
    PFNGLATTACHSHADERPROC glAttachShader;
    PFNGLLINKPROGRAMPROC glLinkProgram;
    PFNGLGETPROGRAMIVPROC glGetProgramiv;
    PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog;
    PFNGLDELETEPROGRAMPROC glDeleteProgram;
    PFNGLUSEPROGRAMPROC glUseProgram;
    PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation;
    PFNGLUNIFORM1IPROC glUniform1i;
    PFNGLUNIFORM2FPROC glUniform2f;
    PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray;
    PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer;
    PFNGLACTIVETEXTUREPROC glActiveTexture;
    PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers;
    PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer;
    PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC glCheckFramebufferStatus;
    PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers;
    PFNGLVERTEXATTRIBDIVISORPROC glVertexAttribDivisor;
    PFNGLDRAWELEMENTSINSTANCEDPROC glDrawElementsInstanced;
    PFNGLDRAWARRAYSINSTANCEDPROC glDrawArraysInstanced;
    PFNGLUNIFORM1FPROC glUniform1f;
    PFNGLUNIFORM3FPROC glUniform3f;
    PFNGLUNIFORM4FPROC glUniform4f;
    PFNGLUNIFORM4FVPROC glUniform4fv;
    PFNGLBLENDEQUATIONPROC glBlendEquation;
    PFNGLBLENDFUNCSEPARATEPROC glBlendFuncSeparate;
    PFNGLBLENDEQUATIONSEPARATEPROC glBlendEquationSeparate;
    PFNGLDRAWBUFFERSPROC glDrawBuffers;
    PFNGLCLEARBUFFERFVPROC glClearBufferfv;
    PFNGLGENRENDERBUFFERSPROC glGenRenderbuffers;
    PFNGLBINDRENDERBUFFERPROC glBindRenderbuffer;
    PFNGLRENDERBUFFERSTORAGEMULTISAMPLESCENIC glRenderbufferStorageMultisample;
    PFNGLFRAMEBUFFERRENDERBUFFERPROC glFramebufferRenderbuffer;
    PFNGLBLITFRAMEBUFFERPROC glBlitFramebuffer;
    PFNGLDELETEBUFFERSPROC_RB glDeleteRenderbuffers;
    PFNGLGENERATEMIPMAPPROC glGenerateMipmap;
    PFNGLGENQUERIESPROC glGenQueries;
    PFNGLDELETEQUERIESPROC glDeleteQueries;
    PFNGLBEGINQUERYPROC glBeginQuery;
    PFNGLENDQUERYPROC glEndQuery;
    PFNGLGETQUERYOBJECTIVPROC glGetQueryObjectiv;
    PFNGLGETQUERYOBJECTUI64VPROC glGetQueryObjectui64v;
} zcsr_glad_proc;

#define ZCSR_LOAD(name) do { zcsr_glad_proc p; p.generic = load(#name); glad_##name = p.name; if (!glad_##name) return 0; } while (0)
#define ZCSR_LOAD_SOFT(name) do { zcsr_glad_proc p; p.generic = load(#name); glad_##name = p.name; } while (0)

int gladLoadGLLoader(GLADloadproc load) {
    if (!load) return 0;
    ZCSR_LOAD(glGenVertexArrays);
    ZCSR_LOAD(glBindVertexArray);
    ZCSR_LOAD(glDeleteVertexArrays);
    ZCSR_LOAD(glGenBuffers);
    ZCSR_LOAD(glBindBuffer);
    ZCSR_LOAD(glBufferData);
    ZCSR_LOAD(glBufferSubData);
    ZCSR_LOAD(glDeleteBuffers);
    ZCSR_LOAD(glCreateShader);
    ZCSR_LOAD(glShaderSource);
    ZCSR_LOAD(glCompileShader);
    ZCSR_LOAD(glGetShaderiv);
    ZCSR_LOAD(glGetShaderInfoLog);
    ZCSR_LOAD(glDeleteShader);
    ZCSR_LOAD(glCreateProgram);
    ZCSR_LOAD(glAttachShader);
    ZCSR_LOAD(glLinkProgram);
    ZCSR_LOAD(glGetProgramiv);
    ZCSR_LOAD(glGetProgramInfoLog);
    ZCSR_LOAD(glDeleteProgram);
    ZCSR_LOAD(glUseProgram);
    ZCSR_LOAD(glGetUniformLocation);
    ZCSR_LOAD(glUniform1i);
    ZCSR_LOAD(glUniform2f);
    ZCSR_LOAD(glEnableVertexAttribArray);
    ZCSR_LOAD(glVertexAttribPointer);
    ZCSR_LOAD(glActiveTexture);
    ZCSR_LOAD(glGenFramebuffers);
    ZCSR_LOAD(glBindFramebuffer);
    ZCSR_LOAD(glFramebufferTexture2D);
    ZCSR_LOAD(glCheckFramebufferStatus);
    ZCSR_LOAD(glDeleteFramebuffers);
    ZCSR_LOAD(glVertexAttribDivisor);
    ZCSR_LOAD(glDrawElementsInstanced);
    ZCSR_LOAD(glDrawArraysInstanced);
    ZCSR_LOAD(glUniform1f);
    ZCSR_LOAD(glUniform3f);
    ZCSR_LOAD(glUniform4f);
    ZCSR_LOAD(glUniform4fv);
    ZCSR_LOAD(glBlendEquation);
    ZCSR_LOAD(glBlendFuncSeparate);
    ZCSR_LOAD(glBlendEquationSeparate);
    ZCSR_LOAD(glDrawBuffers);
    ZCSR_LOAD(glClearBufferfv);
    ZCSR_LOAD(glGenRenderbuffers);
    ZCSR_LOAD(glBindRenderbuffer);
    ZCSR_LOAD(glRenderbufferStorageMultisample);
    ZCSR_LOAD(glFramebufferRenderbuffer);
    ZCSR_LOAD(glBlitFramebuffer);
    ZCSR_LOAD(glDeleteRenderbuffers);
    ZCSR_LOAD(glGenQueries);
    ZCSR_LOAD(glDeleteQueries);
    ZCSR_LOAD(glBeginQuery);
    ZCSR_LOAD(glEndQuery);
#if defined(__ANDROID__)
    /* GLES3 core only provides glGetQueryObjectuiv; these desktop GL 3.3
       readback names do not exist on Android/GLES. The Android GPU timer path
       uses GL_EXT_disjoint_timer_query (glGetQueryObjectuivEXT /
       glGetQueryObjectui64vEXT), so keep these optional on Android. */
    ZCSR_LOAD_SOFT(glGetQueryObjectiv);
    ZCSR_LOAD_SOFT(glGetQueryObjectui64v);
#else
    ZCSR_LOAD(glGetQueryObjectiv);
    ZCSR_LOAD(glGetQueryObjectui64v);
#endif
    return 1;
}

#undef ZCSR_LOAD
