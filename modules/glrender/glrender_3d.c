/* glrender_3d.c — Tier 0 OpenGL/GLES 3D baseline.
 *
 * One depth-correct forward pass, one directional shadow map, and immutable
 * instanced meshes written straight into the unified RGBA16F linear frame.
 * Present/readback then applies the existing color pipeline exactly once.
 *
 * The explicit backends (D3D12/Vulkan/Metal) are adapter slots in the
 * architecture, not alternate implementations in this file. Nothing here
 * branches on a map, a game mode, or a vendor; the product profile decides
 * whether the 3D path is used at all.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "glrender_3d_gl.h"
#include "zcsr/diagnostics.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define ZCSR_GL_3D_DEFAULT_SHADOW_SIZE 1024

/* Resource creation is not the per-draw hot path; check GL errors here so a
 * failed VBO/depth-texture allocation cannot be returned as a usable handle.
 * Drain stale errors before an allocation so the check reports only the
 * operation just performed. The drain is bounded: a lost context can report
 * GL_CONTEXT_LOST repeatedly, and this must not spin the render thread. */
static void zcsr_gl_3d_drain_gl_errors(void) {
    int guard;
    for (guard = 0; guard < 8; ++guard) {
        if (glGetError() == GL_NO_ERROR) return;
    }
}

static bool zcsr_gl_3d_take_gl_error(const char* what) {
    GLenum error = glGetError();
    if (error == GL_NO_ERROR) return false;
    ZCSR_LOG_ERROR("glrender", "%s failed (GL error 0x%04x)",
                   what, (unsigned)error);
    zcsr_gl_3d_drain_gl_errors();
    return true;
}

static const char* zcsr_gl_3d_main_vs =
    ZCSR_GL_GLSL_VERSION
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec3 a_normal;\n"
    "layout(location = 2) in vec2 a_uv;\n"
    "uniform mat4 u_mvp;\n"
    "uniform mat4 u_model;\n"
    "out vec3 v_world;\n"
    "out vec3 v_normal;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec4 world = u_model * vec4(a_pos, 1.0);\n"
    "  v_world = world.xyz;\n"
    "  v_normal = mat3(u_model) * a_normal;\n"
    "  v_uv = a_uv;\n"
    "  gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
    "}\n";

static const char* zcsr_gl_3d_main_fs =
    ZCSR_GL_GLSL_VERSION
    ZCSR_GL_GLSL_FRAGMENT_PRECISION
    "in vec3 v_world;\n"
    "in vec3 v_normal;\n"
    "in vec2 v_uv;\n"
    "uniform vec3 u_ambient;\n"
    "uniform vec3 u_albedo;\n"
    "uniform vec3 u_tint;\n"
    "uniform vec3 u_camera_pos;\n"
    "uniform int u_pbr;\n"
    "uniform float u_metallic;\n"
    "uniform float u_roughness;\n"
    "uniform float u_opacity;\n"
    "uniform float u_exposure;\n"
    "uniform float u_grade_amount;\n"
    "uniform vec3 u_grade_color;\n"
    "uniform int u_light_count;\n"
    "uniform vec4 u_light_pos[8];\n"
    "uniform vec4 u_light_dir[8];\n"
    "uniform vec4 u_light_color[8];\n"
    "uniform vec4 u_light_params[8];\n"
    "uniform int u_has_tex;\n"
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_shadow_map;\n"
    "uniform mat4 u_light_vp;\n"
    "uniform vec2 u_shadow_texel;\n"
    "uniform float u_shadow_bias;\n"
    "uniform int u_shadows;\n"
    "out vec4 o_color;\n"
    "float shadow_factor(vec3 world) {\n"
    "  vec4 lp = u_light_vp * vec4(world, 1.0);\n"
    "  vec3 sc = lp.xyz / max(abs(lp.w), 0.0001);\n"
    "  sc = sc * 0.5 + 0.5;\n"
    "  if (sc.x < 0.0 || sc.x > 1.0 || sc.y < 0.0 || sc.y > 1.0 || sc.z > 1.0) {\n"
    "    return 1.0;\n"
    "  }\n"
    "  float ref = sc.z - u_shadow_bias;\n"
    "  float sum = 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2(-1.0, -1.0) * u_shadow_texel).r >= ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2( 1.0, -1.0) * u_shadow_texel).r >= ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2(-1.0,  1.0) * u_shadow_texel).r >= ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2( 1.0,  1.0) * u_shadow_texel).r >= ref ? 1.0 : 0.0;\n"
    "  return sum * 0.25;\n"
    "}\n"
    "float spot_window(float cos_angle, float inner_cos, float outer_cos) {\n"
    "  if (inner_cos <= outer_cos) return cos_angle >= inner_cos ? 1.0 : 0.0;\n"
    "  return smoothstep(outer_cos, inner_cos, cos_angle);\n"
    "}\n"
    "void main() {\n"
    "  vec3 n = normalize(v_normal);\n"
    "  vec3 base = u_albedo * u_tint;\n"
    "  if (u_has_tex != 0) base *= texture(u_tex, v_uv).rgb;\n"
    "  base = mix(base, u_grade_color, clamp(u_grade_amount, 0.0, 1.0));\n"
    "  vec3 V = normalize(u_camera_pos - v_world);\n"
    "  float NdotV = max(dot(n, V), 0.001);\n"
    "  float metallic = clamp(u_metallic, 0.0, 1.0);\n"
    "  float roughness = clamp(u_roughness, 0.04, 1.0);\n"
    "  float a = roughness * roughness;\n"
    "  float a2 = max(a * a, 0.002);\n"
    "  vec3 F0 = mix(vec3(0.04), base, metallic);\n"
    "  vec3 light_sum = vec3(0.0);\n"
    "  vec3 pbr_sum = vec3(0.0);\n"
    "  for (int i = 0; i < 8; ++i) {\n"
    "    if (i >= u_light_count) break;\n"
    "    int kind = int(u_light_dir[i].w + 0.5);\n"
    "    vec3 dir = u_light_dir[i].xyz;\n"
    "    vec3 lcol = u_light_color[i].rgb * u_light_color[i].w;\n"
    "    vec3 lvec;\n"
    "    float atten = 1.0;\n"
    "    float spot = 1.0;\n"
    "    if (kind == 0) {\n"
    "      float len = length(dir);\n"
    "      if (len < 0.000001) continue;\n"
    "      lvec = -dir / len;\n"
    "    } else {\n"
    "      vec3 to_light = u_light_pos[i].xyz - v_world;\n"
    "      float d2 = dot(to_light, to_light);\n"
    "      if (d2 < 0.00000001) continue;\n"
    "      lvec = to_light / sqrt(d2);\n"
    "      atten = 1.0 / max(d2, 0.0001);\n"
    "      if (kind == 2) {\n"
    "        float dirlen = length(dir);\n"
    "        if (dirlen < 0.000001) continue;\n"
    "        float cos_angle = dot(-dir / dirlen, lvec);\n"
    "        spot = spot_window(cos_angle, u_light_params[i].x, u_light_params[i].y);\n"
    "      }\n"
    "    }\n"
    "    float ndl = max(dot(n, lvec), 0.0);\n"
    "    float shadow = (u_shadows != 0 && kind == 0) ? shadow_factor(v_world) : 1.0;\n"
    "    light_sum += lcol * (ndl * atten * spot * shadow);\n"
    "    if (u_pbr != 0 && ndl > 0.0) {\n"
    "      vec3 H = normalize(lvec + V);\n"
    "      float NdotH = max(dot(n, H), 0.0);\n"
    "      float VdotH = max(dot(V, H), 0.0);\n"
    "      float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;\n"
    "      float D = a2 / (3.14159265 * denom * denom);\n"
    "      float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;\n"
    "      float G = (ndl / (ndl * (1.0 - k) + k)) *\n"
    "                (NdotV / (NdotV * (1.0 - k) + k));\n"
    "      vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - VdotH, 5.0);\n"
    "      vec3 spec = (D * G * F) / max(4.0 * ndl * NdotV, 0.001);\n"
    "      vec3 diffuse = base * (1.0 - metallic) / 3.14159265;\n"
    "      pbr_sum += (diffuse + spec) * lcol * (ndl * atten * spot * shadow);\n"
    "    }\n"
    "  }\n"
    "  vec3 lit = base * (u_ambient + light_sum);\n"
    "  if (u_pbr != 0) {\n"
    "    lit = base * (1.0 - metallic) * u_ambient + pbr_sum;\n"
    "  }\n"
    "  lit *= max(u_exposure, 0.0);\n"
    "  o_color = vec4(max(lit, vec3(0.0)), clamp(u_opacity, 0.0, 1.0));\n"
    "}\n";

static const char* zcsr_gl_3d_shadow_vs =
    ZCSR_GL_GLSL_VERSION
    "layout(location = 0) in vec3 a_pos;\n"
    "uniform mat4 u_light_mvp;\n"
    "void main() {\n"
    "  gl_Position = u_light_mvp * vec4(a_pos, 1.0);\n"
    "}\n";

static const char* zcsr_gl_3d_shadow_fs =
    ZCSR_GL_GLSL_VERSION
    ZCSR_GL_GLSL_FRAGMENT_PRECISION
    "void main() {}\n";

static bool zcsr_gl_3d_link(const char* vs_src, const char* fs_src,
                            const char* label, unsigned int* out_prog) {
    unsigned int vs = zcsr_gl_compile(GL_VERTEX_SHADER, vs_src);
    unsigned int fs = zcsr_gl_compile(GL_FRAGMENT_SHADER, fs_src);
    unsigned int p;
    int ok = 0;
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    p = glCreateProgram();
    if (!p) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return false;
    }
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        zcsr_gl_log_object_info(label, p, true);
        glDeleteProgram(p);
        return false;
    }
    *out_prog = p;
    return true;
}

static void zcsr_gl_3d_destroy_shadow(zcsr_gl_renderer* r) {
    if (r == NULL) return;
    if (r->g3d_shadow_fbo) glDeleteFramebuffers(1, &r->g3d_shadow_fbo);
    if (r->g3d_shadow_tex) glDeleteTextures(1, &r->g3d_shadow_tex);
    r->g3d_shadow_fbo = 0;
    r->g3d_shadow_tex = 0;
    r->g3d_shadow_size = 0;
    r->g3d_has_shadows = false;
    r->g3d_shadow_ready = false;
}

static bool zcsr_gl_3d_ensure_shadow(zcsr_gl_renderer* r, int size) {
    unsigned int tex = 0;
    unsigned int fbo = 0;
    if (r == NULL) return false;
    if (size <= 0) size = ZCSR_GL_3D_DEFAULT_SHADOW_SIZE;
    if (size > 4096) size = 4096;
    if (r->g3d_shadow_fbo != 0u && r->g3d_shadow_tex != 0u &&
        r->g3d_shadow_size == size) {
        return true;
    }
    zcsr_gl_3d_destroy_shadow(r);

    zcsr_gl_3d_drain_gl_errors();
    glGenTextures(1, &tex);
    if (tex == 0u) return false;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, ZCSR_GL_DEPTH_TEX_FORMAT, size, size, 0,
                 GL_DEPTH_COMPONENT, ZCSR_GL_DEPTH_TEX_TYPE, NULL);
    if (zcsr_gl_3d_take_gl_error("3D shadow depth texture allocation")) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &tex);
        return false;
    }
    glGenFramebuffers(1, &fbo);
    if (fbo == 0u) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &tex);
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, ZCSR_GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, tex, 0);
    if (zcsr_gl_3d_take_gl_error("3D shadow depth attachment")) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        return false;
    }
    {
        static const GLenum none = GL_NONE;
        glDrawBuffers(1, &none);
    }
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    r->g3d_shadow_fbo = fbo;
    r->g3d_shadow_tex = tex;
    r->g3d_shadow_size = size;
    return true;
}

bool zcsr_gl_3d_init(zcsr_gl_renderer* r) {
    if (r == NULL) return false;
    if (r->g3d_initialized) return true;
    if (!zcsr_gl_3d_link(zcsr_gl_3d_main_vs, zcsr_gl_3d_main_fs,
                         "3D main program link failed", &r->g3d_prog)) {
        return false;
    }
    if (!zcsr_gl_3d_link(zcsr_gl_3d_shadow_vs, zcsr_gl_3d_shadow_fs,
                         "3D shadow program link failed", &r->g3d_shadow_prog)) {
        glDeleteProgram(r->g3d_prog);
        r->g3d_prog = 0;
        return false;
    }
    r->g3d_loc_mvp = glGetUniformLocation(r->g3d_prog, "u_mvp");
    r->g3d_loc_model = glGetUniformLocation(r->g3d_prog, "u_model");
    r->g3d_loc_ambient = glGetUniformLocation(r->g3d_prog, "u_ambient");
    r->g3d_loc_albedo = glGetUniformLocation(r->g3d_prog, "u_albedo");
    r->g3d_loc_tint = glGetUniformLocation(r->g3d_prog, "u_tint");
    r->g3d_loc_has_tex = glGetUniformLocation(r->g3d_prog, "u_has_tex");
    r->g3d_loc_shadow_map = glGetUniformLocation(r->g3d_prog, "u_shadow_map");
    r->g3d_loc_light_vp = glGetUniformLocation(r->g3d_prog, "u_light_vp");
    r->g3d_loc_shadow_texel = glGetUniformLocation(r->g3d_prog, "u_shadow_texel");
    r->g3d_loc_shadow_bias = glGetUniformLocation(r->g3d_prog, "u_shadow_bias");
    r->g3d_loc_shadows = glGetUniformLocation(r->g3d_prog, "u_shadows");
    r->g3d_loc_exposure = glGetUniformLocation(r->g3d_prog, "u_exposure");
    r->g3d_loc_grade_amount = glGetUniformLocation(r->g3d_prog, "u_grade_amount");
    r->g3d_loc_grade_color = glGetUniformLocation(r->g3d_prog, "u_grade_color");
    r->g3d_loc_light_count = glGetUniformLocation(r->g3d_prog, "u_light_count");
    r->g3d_loc_light_pos = glGetUniformLocation(r->g3d_prog, "u_light_pos[0]");
    r->g3d_loc_light_dir = glGetUniformLocation(r->g3d_prog, "u_light_dir[0]");
    r->g3d_loc_light_color = glGetUniformLocation(r->g3d_prog, "u_light_color[0]");
    r->g3d_loc_light_params = glGetUniformLocation(r->g3d_prog, "u_light_params[0]");
    r->g3d_loc_camera_pos = glGetUniformLocation(r->g3d_prog, "u_camera_pos");
    r->g3d_loc_pbr = glGetUniformLocation(r->g3d_prog, "u_pbr");
    r->g3d_loc_metallic = glGetUniformLocation(r->g3d_prog, "u_metallic");
    r->g3d_loc_roughness = glGetUniformLocation(r->g3d_prog, "u_roughness");
    r->g3d_loc_opacity = glGetUniformLocation(r->g3d_prog, "u_opacity");
    r->g3d_shadow_loc_light_mvp =
        glGetUniformLocation(r->g3d_shadow_prog, "u_light_mvp");
    if (r->g3d_loc_mvp < 0 || r->g3d_loc_model < 0 ||
        r->g3d_loc_ambient < 0 || r->g3d_loc_albedo < 0 ||
        r->g3d_loc_tint < 0 ||
        r->g3d_loc_has_tex < 0 || r->g3d_loc_shadow_map < 0 ||
        r->g3d_loc_light_vp < 0 || r->g3d_loc_shadow_texel < 0 ||
        r->g3d_loc_shadow_bias < 0 || r->g3d_loc_shadows < 0 ||
        r->g3d_loc_exposure < 0 || r->g3d_loc_grade_amount < 0 ||
        r->g3d_loc_grade_color < 0 || r->g3d_loc_light_count < 0 ||
        r->g3d_loc_light_pos < 0 || r->g3d_loc_light_dir < 0 ||
        r->g3d_loc_light_color < 0 || r->g3d_loc_light_params < 0 ||
        r->g3d_loc_camera_pos < 0 || r->g3d_loc_pbr < 0 ||
        r->g3d_loc_metallic < 0 || r->g3d_loc_roughness < 0 ||
        r->g3d_loc_opacity < 0 ||
        r->g3d_shadow_loc_light_mvp < 0) {
        ZCSR_LOG_ERROR("glrender", "3D init: one or more uniforms were optimized out");
        glDeleteProgram(r->g3d_prog);
        glDeleteProgram(r->g3d_shadow_prog);
        r->g3d_prog = 0;
        r->g3d_shadow_prog = 0;
        return false;
    }
    r->g3d_initialized = true;
    return true;
}

void zcsr_gl_3d_destroy(zcsr_gl_renderer* r) {
    int i;
    if (r == NULL) return;
    for (i = 0; i < ZCSR_GL_3D_MAX_MESHES; ++i) {
        zcsr_gl_3d_mesh_slot* s = &r->g3d_meshes[i];
        if (!s->in_use) continue;
        if (s->vao) glDeleteVertexArrays(1, &s->vao);
        if (s->vbo) glDeleteBuffers(1, &s->vbo);
        if (s->ebo) glDeleteBuffers(1, &s->ebo);
        memset(s, 0, sizeof(*s));
    }
    if (r->g3d_prog) glDeleteProgram(r->g3d_prog);
    if (r->g3d_shadow_prog) glDeleteProgram(r->g3d_shadow_prog);
    r->g3d_prog = 0;
    r->g3d_shadow_prog = 0;
    zcsr_gl_3d_destroy_shadow(r);
    r->g3d_initialized = false;
    r->g3d_active = false;
    r->g3d_shadow_active = false;
    r->g3d_has_shadows = false;
    r->g3d_shadow_ready = false;
    r->g3d_scissor_saved = false;
    r->g3d_scissor_was_enabled = false;
}

void zcsr_gl_3d_mat4_identity(float out[16]) {
    int i;
    for (i = 0; i < 16; ++i) out[i] = 0.0f;
    out[0] = 1.0f;
    out[5] = 1.0f;
    out[10] = 1.0f;
    out[15] = 1.0f;
}

/* Camera eye from a column-major world->view matrix: eye = -R^T * t. */
static void zcsr_gl_3d_view_eye(const float view[16], float out[3]) {
    out[0] = -(view[0] * view[12] + view[1] * view[13] + view[2] * view[14]);
    out[1] = -(view[4] * view[12] + view[5] * view[13] + view[6] * view[14]);
    out[2] = -(view[8] * view[12] + view[9] * view[13] + view[10] * view[14]);
}

void zcsr_gl_3d_mat4_multiply(float out[16], const float a[16], const float b[16]) {
    int c;
    int row;
    for (c = 0; c < 4; ++c) {
        for (row = 0; row < 4; ++row) {
            out[c * 4 + row] =
                a[0 * 4 + row] * b[c * 4 + 0] +
                a[1 * 4 + row] * b[c * 4 + 1] +
                a[2 * 4 + row] * b[c * 4 + 2] +
                a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
}

static bool zcsr_gl_3d_finite3(const float v[3]) {
    return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}

static bool zcsr_gl_3d_look_at(const float eye[3], const float target[3],
                              const float up[3], float view[16]) {
    float f[3], s[3], u[3];
    float fl, sl, ul;
    if (!zcsr_gl_3d_finite3(eye) || !zcsr_gl_3d_finite3(target) ||
        !zcsr_gl_3d_finite3(up)) return false;
    f[0] = target[0] - eye[0];
    f[1] = target[1] - eye[1];
    f[2] = target[2] - eye[2];
    fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (fl < 1e-6f) return false;
    f[0] /= fl; f[1] /= fl; f[2] /= fl;
    s[0] = f[1] * up[2] - f[2] * up[1];
    s[1] = f[2] * up[0] - f[0] * up[2];
    s[2] = f[0] * up[1] - f[1] * up[0];
    sl = sqrtf(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (sl < 1e-6f) return false;
    s[0] /= sl; s[1] /= sl; s[2] /= sl;
    u[0] = s[1] * f[2] - s[2] * f[1];
    u[1] = s[2] * f[0] - s[0] * f[2];
    u[2] = s[0] * f[1] - s[1] * f[0];
    ul = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (ul < 1e-6f) return false;
    u[0] /= ul; u[1] /= ul; u[2] /= ul;

    zcsr_gl_3d_mat4_identity(view);
    view[0] = s[0]; view[4] = s[1]; view[8] = s[2];
    view[12] = -(s[0] * eye[0] + s[1] * eye[1] + s[2] * eye[2]);
    view[1] = u[0]; view[5] = u[1]; view[9] = u[2];
    view[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]);
    view[2] = -f[0]; view[6] = -f[1]; view[10] = -f[2];
    view[14] = f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2];
    return true;
}

bool zcsr_gl_3d_make_perspective(const zcsr_gl_3d_perspective_camera* camera,
                                 float view[16], float projection[16]) {
    float f;
    float aspect;
    if (camera == NULL || view == NULL || projection == NULL) return false;
    if (!(camera->fov_y_radians > 0.01f && camera->fov_y_radians < 3.13f)) return false;
    if (!isfinite(camera->near_z) || !isfinite(camera->far_z) ||
        camera->near_z <= 0.0f || camera->far_z <= camera->near_z) return false;
    aspect = isfinite(camera->aspect) && camera->aspect > 0.0f ? camera->aspect : 1.0f;
    if (!zcsr_gl_3d_look_at(camera->eye, camera->target, camera->up, view)) return false;
    f = 1.0f / tanf(camera->fov_y_radians * 0.5f);
    zcsr_gl_3d_mat4_identity(projection);
    projection[0] = f / aspect;
    projection[5] = f;
    projection[10] = (camera->far_z + camera->near_z) /
                     (camera->near_z - camera->far_z);
    projection[11] = -1.0f;
    projection[14] = (2.0f * camera->far_z * camera->near_z) /
                     (camera->near_z - camera->far_z);
    projection[15] = 0.0f;
    return true;
}

bool zcsr_gl_3d_make_ortho(const zcsr_gl_3d_ortho_camera* camera,
                           float view[16], float projection[16]) {
    float aspect;
    float half_h;
    float half_w;
    if (camera == NULL || view == NULL || projection == NULL) return false;
    if (!isfinite(camera->ortho_size) || camera->ortho_size <= 0.0f) return false;
    if (!isfinite(camera->near_z) || !isfinite(camera->far_z) ||
        camera->far_z <= camera->near_z) return false;
    aspect = isfinite(camera->aspect) && camera->aspect > 0.0f ? camera->aspect : 1.0f;
    if (!zcsr_gl_3d_look_at(camera->eye, camera->target, camera->up, view)) return false;
    half_h = camera->ortho_size * 0.5f;
    half_w = half_h * aspect;
    zcsr_gl_3d_mat4_identity(projection);
    projection[0] = 1.0f / half_w;
    projection[5] = 1.0f / half_h;
    projection[10] = -2.0f / (camera->far_z - camera->near_z);
    projection[12] = 0.0f;
    projection[13] = 0.0f;
    projection[14] = -(camera->far_z + camera->near_z) /
                      (camera->far_z - camera->near_z);
    projection[15] = 1.0f;
    return true;
}

zcsr_gl_3d_mesh zcsr_gl_3d_mesh_create(zcsr_gl_renderer* r,
                                       const zcsr_gl_3d_mesh_desc* desc) {
    int i;
    unsigned int vao = 0;
    unsigned int vbo = 0;
    unsigned int ebo = 0;
    float bounds_min[3];
    float bounds_max[3];
    if (r == NULL || desc == NULL || desc->vertices == NULL ||
        desc->vertex_count == 0u) return 0;
    if (!isfinite(desc->metallic) || !isfinite(desc->roughness) ||
        !isfinite(desc->opacity)) return 0;
    if (desc->indices != NULL) {
        if (desc->index_count == 0u || (desc->index_count % 3u) != 0u) return 0;
    } else if (desc->index_count != 0u) {
        return 0;
    }
    bounds_min[0] = bounds_max[0] = desc->vertices[0].px;
    bounds_min[1] = bounds_max[1] = desc->vertices[0].py;
    bounds_min[2] = bounds_max[2] = desc->vertices[0].pz;
    for (i = 0; i < (int)desc->vertex_count; ++i) {
        const zcsr_gl_3d_vertex* v = &desc->vertices[i];
        if (!isfinite(v->px) || !isfinite(v->py) || !isfinite(v->pz) ||
            !isfinite(v->nx) || !isfinite(v->ny) || !isfinite(v->nz) ||
            !isfinite(v->u) || !isfinite(v->v)) {
            return 0;
        }
        if (v->px < bounds_min[0]) bounds_min[0] = v->px;
        if (v->py < bounds_min[1]) bounds_min[1] = v->py;
        if (v->pz < bounds_min[2]) bounds_min[2] = v->pz;
        if (v->px > bounds_max[0]) bounds_max[0] = v->px;
        if (v->py > bounds_max[1]) bounds_max[1] = v->py;
        if (v->pz > bounds_max[2]) bounds_max[2] = v->pz;
    }
    if (!zcsr_gl_make_current(r)) return 0;
    for (i = 0; i < ZCSR_GL_3D_MAX_MESHES; ++i) {
        if (!r->g3d_meshes[i].in_use) break;
    }
    if (i >= ZCSR_GL_3D_MAX_MESHES) {
        ZCSR_LOG_WARN("glrender", "3D mesh table full (%d slots)", ZCSR_GL_3D_MAX_MESHES);
        return 0;
    }

    zcsr_gl_3d_drain_gl_errors();
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    if (vao == 0u || vbo == 0u ||
        zcsr_gl_3d_take_gl_error("3D mesh buffer creation")) {
        if (vao) glDeleteVertexArrays(1, &vao);
        if (vbo) glDeleteBuffers(1, &vbo);
        return 0;
    }
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)(desc->vertex_count * sizeof(zcsr_gl_3d_vertex)),
                 desc->vertices, GL_STATIC_DRAW);
    if (zcsr_gl_3d_take_gl_error("3D mesh VBO upload")) {
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDeleteVertexArrays(1, &vao);
        glDeleteBuffers(1, &vbo);
        return 0;
    }
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof(zcsr_gl_3d_vertex),
                          (const void*)offsetof(zcsr_gl_3d_vertex, px));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof(zcsr_gl_3d_vertex),
                          (const void*)offsetof(zcsr_gl_3d_vertex, nx));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE,
                          (GLsizei)sizeof(zcsr_gl_3d_vertex),
                          (const void*)offsetof(zcsr_gl_3d_vertex, u));

    if (desc->indices != NULL) {
        glGenBuffers(1, &ebo);
        if (ebo == 0u) {
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glDeleteVertexArrays(1, &vao);
            glDeleteBuffers(1, &vbo);
            return 0;
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     (GLsizeiptr)(desc->index_count * sizeof(uint32_t)),
                     desc->indices, GL_STATIC_DRAW);
        if (zcsr_gl_3d_take_gl_error("3D mesh EBO upload")) {
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glDeleteVertexArrays(1, &vao);
            glDeleteBuffers(1, &vbo);
            glDeleteBuffers(1, &ebo);
            return 0;
        }
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    r->g3d_meshes[i].vao = vao;
    r->g3d_meshes[i].vbo = vbo;
    r->g3d_meshes[i].ebo = ebo;
    r->g3d_meshes[i].vertex_count = desc->vertex_count;
    r->g3d_meshes[i].index_count = desc->indices != NULL ? desc->index_count : 0u;
    r->g3d_meshes[i].texture = desc->texture;
    r->g3d_meshes[i].base_color[0] = desc->base_color[0];
    r->g3d_meshes[i].base_color[1] = desc->base_color[1];
    r->g3d_meshes[i].base_color[2] = desc->base_color[2];
    r->g3d_meshes[i].pbr = desc->pbr;
    r->g3d_meshes[i].metallic = desc->metallic;
    r->g3d_meshes[i].roughness = desc->roughness;
    r->g3d_meshes[i].opacity = desc->opacity > 0.0f ? desc->opacity : 1.0f;
    if (r->g3d_meshes[i].opacity > 1.0f) r->g3d_meshes[i].opacity = 1.0f;
    if (r->g3d_meshes[i].roughness <= 0.0f) r->g3d_meshes[i].roughness = 0.5f;
    if (r->g3d_meshes[i].metallic < 0.0f) r->g3d_meshes[i].metallic = 0.0f;
    if (r->g3d_meshes[i].metallic > 1.0f) r->g3d_meshes[i].metallic = 1.0f;
    if (r->g3d_meshes[i].roughness > 1.0f) r->g3d_meshes[i].roughness = 1.0f;
    r->g3d_meshes[i].bounds_min[0] = bounds_min[0];
    r->g3d_meshes[i].bounds_min[1] = bounds_min[1];
    r->g3d_meshes[i].bounds_min[2] = bounds_min[2];
    r->g3d_meshes[i].bounds_max[0] = bounds_max[0];
    r->g3d_meshes[i].bounds_max[1] = bounds_max[1];
    r->g3d_meshes[i].bounds_max[2] = bounds_max[2];
    r->g3d_meshes[i].in_use = true;
    zcsr_gl_state_cache_invalidate(r);
    return (zcsr_gl_3d_mesh)(i + 1);
}

void zcsr_gl_3d_mesh_destroy(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh) {
    zcsr_gl_3d_mesh_slot* s;
    if (r == NULL || mesh == 0u || mesh > ZCSR_GL_3D_MAX_MESHES) return;
    s = &r->g3d_meshes[mesh - 1u];
    if (!s->in_use) return;
    if (!zcsr_gl_make_current(r)) return;
    if (s->vao) glDeleteVertexArrays(1, &s->vao);
    if (s->vbo) glDeleteBuffers(1, &s->vbo);
    if (s->ebo) glDeleteBuffers(1, &s->ebo);
    memset(s, 0, sizeof(*s));
    zcsr_gl_state_cache_invalidate(r);
}

/* Pack the frame's explicit light list into the four vec4 uniform arrays. The
 * legacy single directional light remains the default for existing callers.
 * Invalid entries are neutralized rather than sent to the shader as NaN. */
static uint32_t zcsr_gl_3d_prepare_lights(const zcsr_gl_3d_frame* frame,
                                           float pos[ZCSR_GL_3D_MAX_LIGHTS * 4],
                                           float dir[ZCSR_GL_3D_MAX_LIGHTS * 4],
                                           float color[ZCSR_GL_3D_MAX_LIGHTS * 4],
                                           float params[ZCSR_GL_3D_MAX_LIGHTS * 4]) {
    uint32_t i;
    uint32_t count = frame->light_count;
    memset(pos, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(dir, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(color, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(params, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    if (count == 0u) {
        for (i = 0; i < 3u; ++i) {
            dir[i] = zcsr_gl_3d_finite3(frame->light_direction)
                         ? -frame->light_direction[i] : 0.0f;
            color[i] = zcsr_gl_3d_finite3(frame->light_color)
                           ? frame->light_color[i] : 0.0f;
        }
        color[3] = 1.0f; /* intensity */
        dir[3] = 0.0f;   /* directional */
        return 1u;
    }
    if (count > ZCSR_GL_3D_MAX_LIGHTS) count = ZCSR_GL_3D_MAX_LIGHTS;
    for (i = 0; i < count; ++i) {
        const zcsr_gl_3d_light* light = &frame->lights[i];
        int kind = (int)light->kind;
        float intensity;
        if (kind < 0 || kind > 2) kind = 0;
        intensity = isfinite(light->intensity) ? light->intensity : 1.0f;
        if (intensity < 0.0f) intensity = 0.0f;
        pos[i * 4 + 0] = zcsr_gl_3d_finite3(light->position) ? light->position[0] : 0.0f;
        pos[i * 4 + 1] = zcsr_gl_3d_finite3(light->position) ? light->position[1] : 0.0f;
        pos[i * 4 + 2] = zcsr_gl_3d_finite3(light->position) ? light->position[2] : 0.0f;
        dir[i * 4 + 0] = zcsr_gl_3d_finite3(light->direction) ? light->direction[0] : 0.0f;
        dir[i * 4 + 1] = zcsr_gl_3d_finite3(light->direction) ? light->direction[1] : 0.0f;
        dir[i * 4 + 2] = zcsr_gl_3d_finite3(light->direction) ? light->direction[2] : 0.0f;
        dir[i * 4 + 3] = (float)kind;
        color[i * 4 + 0] = zcsr_gl_3d_finite3(light->color) ? light->color[0] : 0.0f;
        color[i * 4 + 1] = zcsr_gl_3d_finite3(light->color) ? light->color[1] : 0.0f;
        color[i * 4 + 2] = zcsr_gl_3d_finite3(light->color) ? light->color[2] : 0.0f;
        color[i * 4 + 3] = intensity;
        params[i * 4 + 0] = isfinite(light->inner_cos) ? light->inner_cos : 0.0f;
        params[i * 4 + 1] = isfinite(light->outer_cos) ? light->outer_cos : 0.0f;
        if (params[i * 4 + 0] < -1.0f) params[i * 4 + 0] = -1.0f;
        if (params[i * 4 + 0] > 1.0f) params[i * 4 + 0] = 1.0f;
        if (params[i * 4 + 1] < -1.0f) params[i * 4 + 1] = -1.0f;
        if (params[i * 4 + 1] > 1.0f) params[i * 4 + 1] = 1.0f;
    }
    return count;
}

bool zcsr_gl_3d_begin(zcsr_gl_renderer* r, const zcsr_gl_3d_frame* frame) {
    float light_pos[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_dir[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_color[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_params[ZCSR_GL_3D_MAX_LIGHTS * 4];
    uint32_t light_count;
    float exposure;
    float grade_amount;
    float grade_color[3];
    float eye[3];
    if (r == NULL || frame == NULL) return false;
    if (r->target != 0) {
        ZCSR_LOG_ERROR("glrender", "3D begin: only the linear frame target is supported");
        return false;
    }
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_3d_init(r)) return false;

    zcsr_gl_3d_mat4_multiply(r->g3d_view_proj, frame->projection, frame->view);
    zcsr_gl_3d_view_eye(frame->view, eye);
    memcpy(r->g3d_light_vp, frame->light_view_projection, sizeof(r->g3d_light_vp));
    light_count = zcsr_gl_3d_prepare_lights(frame, light_pos, light_dir,
                                            light_color, light_params);
    exposure = isfinite(frame->exposure) && frame->exposure > 0.0f
                   ? frame->exposure : 1.0f;
    grade_amount = isfinite(frame->grade_amount) ? frame->grade_amount : 0.0f;
    if (grade_amount < 0.0f) grade_amount = 0.0f;
    if (grade_amount > 1.0f) grade_amount = 1.0f;
    if (!zcsr_gl_3d_finite3(frame->grade_color)) {
        grade_color[0] = 0.0f;
        grade_color[1] = 0.0f;
        grade_color[2] = 0.0f;
    } else {
        grade_color[0] = frame->grade_color[0];
        grade_color[1] = frame->grade_color[1];
        grade_color[2] = frame->grade_color[2];
    }

    if (frame->enable_shadows &&
        !zcsr_gl_3d_ensure_shadow(r, frame->shadow_map_size)) {
        ZCSR_LOG_WARN("glrender", "3D begin: shadow map unavailable; drawing unshadowed");
        r->g3d_has_shadows = false;
    } else {
        r->g3d_has_shadows = frame->enable_shadows && r->g3d_shadow_ready;
    }
    /* ensure_shadow binds and then unbinds its own FBO; bind the linear frame
     * after it so the main pass cannot land on the default framebuffer. */
    if (!zcsr_gl_frame_bind(r)) return false;

    r->g3d_active = true;
    r->g3d_shadow_active = false;
    zcsr_gl_state_cache_invalidate(r);
    r->g3d_scissor_saved = true;
    r->g3d_scissor_was_enabled = glIsEnabled(GL_SCISSOR_TEST) ? true : false;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glClearColor(frame->clear_color[0], frame->clear_color[1],
                 frame->clear_color[2], frame->clear_color[3]);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(r->g3d_prog);
    glUniform1f(r->g3d_loc_exposure, exposure);
    glUniform1f(r->g3d_loc_grade_amount, grade_amount);
    glUniform3f(r->g3d_loc_grade_color, grade_color[0], grade_color[1],
                grade_color[2]);
    glUniform3f(r->g3d_loc_camera_pos, eye[0], eye[1], eye[2]);
    glUniform1i(r->g3d_loc_light_count, (GLint)light_count);
    glUniform4fv(r->g3d_loc_light_pos, ZCSR_GL_3D_MAX_LIGHTS, light_pos);
    glUniform4fv(r->g3d_loc_light_dir, ZCSR_GL_3D_MAX_LIGHTS, light_dir);
    glUniform4fv(r->g3d_loc_light_color, ZCSR_GL_3D_MAX_LIGHTS, light_color);
    glUniform4fv(r->g3d_loc_light_params, ZCSR_GL_3D_MAX_LIGHTS, light_params);
    glUniform3f(r->g3d_loc_ambient, frame->ambient[0], frame->ambient[1],
                frame->ambient[2]);
    zcsr_gl_uniform_matrix4fv(r->g3d_loc_light_vp, frame->light_view_projection);
    glUniform2f(r->g3d_loc_shadow_texel,
                1.0f / (float)(r->g3d_shadow_size > 0 ? r->g3d_shadow_size : 1),
                1.0f / (float)(r->g3d_shadow_size > 0 ? r->g3d_shadow_size : 1));
    glUniform1f(r->g3d_loc_shadow_bias,
                frame->shadow_bias > 0.0f ? frame->shadow_bias : 0.0015f);
    glUniform1i(r->g3d_loc_shadows, r->g3d_has_shadows ? 1 : 0);
    glUniform1i(r->g3d_loc_has_tex, 0);
    glUniform1i(r->g3d_loc_shadow_map, 1);
    glActiveTexture(GL_TEXTURE0 + 1u);
    glBindTexture(GL_TEXTURE_2D,
                  r->g3d_has_shadows ? r->g3d_shadow_tex : r->white_tex);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

bool zcsr_gl_3d_begin_shadow(zcsr_gl_renderer* r, const zcsr_gl_3d_frame* frame) {
    if (r == NULL || frame == NULL || !frame->enable_shadows) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_3d_init(r)) return false;
    if (!zcsr_gl_3d_ensure_shadow(r, frame->shadow_map_size)) {
        ZCSR_LOG_WARN("glrender", "3D shadow pass: depth target unavailable");
        return false;
    }
    memcpy(r->g3d_light_vp, frame->light_view_projection, sizeof(r->g3d_light_vp));
    glBindFramebuffer(GL_FRAMEBUFFER, r->g3d_shadow_fbo);
    glViewport(0, 0, r->g3d_shadow_size, r->g3d_shadow_size);
    r->g3d_scissor_saved = true;
    r->g3d_scissor_was_enabled = glIsEnabled(GL_SCISSOR_TEST) ? true : false;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(r->g3d_shadow_prog);
    r->g3d_shadow_active = true;
    r->g3d_active = false;
    r->g3d_shadow_ready = true;
    zcsr_gl_state_cache_invalidate(r);
    return true;
}

void zcsr_gl_3d_end_shadow(zcsr_gl_renderer* r) {
    if (r == NULL) return;
    r->g3d_shadow_active = false;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    if (r->g3d_scissor_saved) {
        if (r->g3d_scissor_was_enabled) glEnable(GL_SCISSOR_TEST);
        else glDisable(GL_SCISSOR_TEST);
        r->g3d_scissor_saved = false;
    }
    zcsr_gl_state_cache_invalidate(r);
}

void zcsr_gl_3d_draw_mesh_material(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                                   const float model[16], const float tint[3],
                                   float opacity) {
    zcsr_gl_3d_mesh_slot* s;
    float mvp[16];
    float tint_value[3];
    float material_opacity;
    zcsr_gl_tex_entry* tex_entry;
    unsigned int tex_id;
    if (r == NULL || mesh == 0u || mesh > ZCSR_GL_3D_MAX_MESHES ||
        model == NULL) return;
    if (!r->g3d_active && !r->g3d_shadow_active) return;
    s = &r->g3d_meshes[mesh - 1u];
    if (!s->in_use) return;
    material_opacity = isfinite(opacity) && opacity > 0.0f ? opacity : 1.0f;
    if (material_opacity > 1.0f) material_opacity = 1.0f;
    material_opacity *= s->opacity;
    if (material_opacity > 1.0f) material_opacity = 1.0f;
    if (tint == NULL || !isfinite(tint[0]) || !isfinite(tint[1]) ||
        !isfinite(tint[2])) {
        tint_value[0] = 1.0f;
        tint_value[1] = 1.0f;
        tint_value[2] = 1.0f;
    } else {
        tint_value[0] = tint[0];
        tint_value[1] = tint[1];
        tint_value[2] = tint[2];
    }
    glBindVertexArray(s->vao);
    if (r->g3d_shadow_active) {
        zcsr_gl_3d_mat4_multiply(mvp, r->g3d_light_vp, model);
        zcsr_gl_uniform_matrix4fv(r->g3d_shadow_loc_light_mvp, mvp);
    } else {
        zcsr_gl_3d_mat4_multiply(mvp, r->g3d_view_proj, model);
        zcsr_gl_uniform_matrix4fv(r->g3d_loc_mvp, mvp);
        zcsr_gl_uniform_matrix4fv(r->g3d_loc_model, model);
        glUniform3f(r->g3d_loc_albedo, s->base_color[0], s->base_color[1],
                    s->base_color[2]);
        glUniform3f(r->g3d_loc_tint, tint_value[0], tint_value[1], tint_value[2]);
        glUniform1i(r->g3d_loc_pbr, s->pbr ? 1 : 0);
        glUniform1f(r->g3d_loc_metallic, s->metallic);
        glUniform1f(r->g3d_loc_roughness, s->roughness);
        glUniform1f(r->g3d_loc_opacity, material_opacity);
        tex_entry = s->texture != 0u ? zcsr_gl_find_tex(r, s->texture) : NULL;
        tex_id = tex_entry != NULL ? tex_entry->id : r->white_tex;
        glUniform1i(r->g3d_loc_has_tex, tex_entry != NULL ? 1 : 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex_id);
    }
    if (s->index_count != 0u && s->ebo != 0u) {
        glDrawElements(GL_TRIANGLES, (GLsizei)s->index_count, GL_UNSIGNED_INT, NULL);
    } else {
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)s->vertex_count);
    }
    glBindVertexArray(0);
}

void zcsr_gl_3d_draw_mesh_tinted(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                                 const float model[16], const float tint[3]) {
    zcsr_gl_3d_draw_mesh_material(r, mesh, model, tint, 1.0f);
}

void zcsr_gl_3d_draw_mesh(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                          const float model[16]) {
    static const float white[3] = { 1.0f, 1.0f, 1.0f };
    zcsr_gl_3d_draw_mesh_tinted(r, mesh, model, white);
}

void zcsr_gl_3d_end(zcsr_gl_renderer* r) {
    if (r == NULL) return;
    r->g3d_active = false;
    r->g3d_shadow_active = false;
    glBindVertexArray(0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    if (r->g3d_scissor_saved) {
        if (r->g3d_scissor_was_enabled) glEnable(GL_SCISSOR_TEST);
        else glDisable(GL_SCISSOR_TEST);
        r->g3d_scissor_saved = false;
    }
    zcsr_gl_state_cache_invalidate(r);
}
