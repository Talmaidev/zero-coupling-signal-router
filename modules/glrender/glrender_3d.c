/* glrender_3d.c — Tier 0 OpenGL/GLES 3D baseline.
 *
 * One depth-correct forward pass, one directional/orthographic shadow map
 * shared by the light list, and immutable
 * meshes written straight into the unified RGBA16F linear frame. Tier 0 draws
 * each mesh with a plain indexed/array draw; there is no GPU instancing path.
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

/* Module-local 3D entry slot. Reset and resolved once per renderer/context
 * during zcsr_gl_3d_init; draw paths use the slot directly. */
static zcsr_gl_uniform_matrix4fv_fn s_uniform_matrix4fv = NULL;
static bool s_uniform_matrix4fv_tried = false;
static bool s_uniform_matrix4fv_valid = false;

void zcsr_gl_3d_gl_reset(void) {
    s_uniform_matrix4fv = NULL;
    s_uniform_matrix4fv_tried = false;
    s_uniform_matrix4fv_valid = false;
}

bool zcsr_gl_uniform_matrix4fv_available(void) {
    if (!s_uniform_matrix4fv_tried) {
        s_uniform_matrix4fv_tried = true;
        s_uniform_matrix4fv =
            (zcsr_gl_uniform_matrix4fv_fn)zcsr_gl_resolve(ZCSR_GL_3D_UNIFORM_MATRIX4FV_NAME);
        s_uniform_matrix4fv_valid = (s_uniform_matrix4fv != NULL);
    }
    return s_uniform_matrix4fv_valid;
}

void zcsr_gl_uniform_matrix4fv(GLint location, const GLfloat* value) {
    if (zcsr_gl_uniform_matrix4fv_available() && s_uniform_matrix4fv) {
        s_uniform_matrix4fv(location, 1, GL_FALSE, value);
    }
}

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

/* Main fragment shader. The shadow PCF here is a fixed 2x2 diagonal kernel:
 * four taps at (-,-),(+,-),(-,+),(+,+) with weight 0.25 and NO center tap.
 * This is deliberately distinct from the CPU oracle's square (radius 0..3)
 * kernel in zcsr_shadow_pcf; the two share only the shadow contract, not the
 * kernel shape or its boundary semantics. */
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
    "  float z_ref = clamp(sc.z - u_shadow_bias, 0.0, 1.0);\n"
    "  float sum = 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2(-1.0, -1.0) * u_shadow_texel).r >= z_ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2( 1.0, -1.0) * u_shadow_texel).r >= z_ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2(-1.0,  1.0) * u_shadow_texel).r >= z_ref ? 1.0 : 0.0;\n"
    "  sum += texture(u_shadow_map, sc.xy + vec2( 1.0,  1.0) * u_shadow_texel).r >= z_ref ? 1.0 : 0.0;\n"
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
    "    float shadow = (u_shadows != 0) ? shadow_factor(v_world) : 1.0;\n"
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
    /* map_size policy (also enforced by zcsr_linear_binding_3d_is_valid):
     * 0 means the carrier default (1024); negative and > 4096 are rejected by
     * the validator before this helper runs. The <= 0 default below and the
     * 4096 clamp are unreachable defense in depth, not silent fallbacks. */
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
    zcsr_gl_3d_gl_reset();
    if (!zcsr_gl_uniform_matrix4fv_available()) {
        ZCSR_LOG_ERROR("glrender", "3D init: glUniformMatrix4fv is unavailable");
        return false;
    }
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
    zcsr_gl_3d_gl_reset();
}

void zcsr_gl_3d_mat4_identity(float out[16]) {
    int i;
    for (i = 0; i < 16; ++i) out[i] = 0.0f;
    out[0] = 1.0f;
    out[5] = 1.0f;
    out[10] = 1.0f;
    out[15] = 1.0f;
}

void zcsr_gl_3d_mat4_multiply(float out[16], const float a[16], const float b[16]) {
    /* out = a * b (column-vector convention, column-major storage). The
     * product is staged in a local so out may alias a and/or b. */
    float t[16];
    int c;
    int row;
    for (c = 0; c < 4; ++c) {
        for (row = 0; row < 4; ++row) {
            t[c * 4 + row] =
                a[0 * 4 + row] * b[c * 4 + 0] +
                a[1 * 4 + row] * b[c * 4 + 1] +
                a[2 * 4 + row] * b[c * 4 + 2] +
                a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    for (c = 0; c < 16; ++c) out[c] = t[c];
}

/* --- 3D transform / shadow-bias validation (public API) ------------------ */

#define ZCSR_GL_3D_VALIDATE_EPS 1e-5f

bool zcsr_gl_3d_validate_scale(float sx, float sy, float sz) {
    float lo;
    float hi;
    if (!isfinite(sx) || !isfinite(sy) || !isfinite(sz)) return false;
    if (sx <= 0.0f || sy <= 0.0f || sz <= 0.0f) return false;
    lo = fminf(fminf(sx, sy), sz);
    hi = fmaxf(fmaxf(sx, sy), sz);
    if (hi <= 0.0f) return false;
    return (hi - lo) / hi <= ZCSR_GL_3D_VALIDATE_EPS;
}

bool zcsr_gl_3d_validate_model_matrix(const float m[16]) {
    int i;
    float c[3][3];
    float u[3][3];
    float len[3];
    float lo_len;
    float hi_len;
    float dot01;
    float dot02;
    float dot12;
    float det_r;
    if (m == NULL) return false;
    for (i = 0; i < 16; ++i) {
        if (!isfinite(m[i])) return false;
    }
    /* Upper-left 3x3, column-major: c0 = (m0,m1,m2), c1 = (m4,m5,m6), ... */
    c[0][0] = m[0];  c[0][1] = m[1];  c[0][2] = m[2];
    c[1][0] = m[4];  c[1][1] = m[5];  c[1][2] = m[6];
    c[2][0] = m[8];  c[2][1] = m[9];  c[2][2] = m[10];
    for (i = 0; i < 3; ++i) {
        float l2 = c[i][0] * c[i][0] + c[i][1] * c[i][1] +
                   c[i][2] * c[i][2];
        len[i] = sqrtf(l2);
        if (!isfinite(len[i]) || len[i] <= 1e-12f) return false;
        u[i][0] = c[i][0] / len[i];
        u[i][1] = c[i][1] / len[i];
        u[i][2] = c[i][2] / len[i];
    }
    lo_len = fminf(fminf(len[0], len[1]), len[2]);
    hi_len = fmaxf(fmaxf(len[0], len[1]), len[2]);
    if (!((hi_len - lo_len) / hi_len <= ZCSR_GL_3D_VALIDATE_EPS)) return false;

    /* Orthogonality on the normalized columns: scale-independent and free of
     * overflow at extreme uniform scales. */
    dot01 = u[0][0] * u[1][0] + u[0][1] * u[1][1] + u[0][2] * u[1][2];
    dot02 = u[0][0] * u[2][0] + u[0][1] * u[2][1] + u[0][2] * u[2][2];
    dot12 = u[1][0] * u[2][0] + u[1][1] * u[2][1] + u[1][2] * u[2][2];
    if (!(fabsf(dot01) <= ZCSR_GL_3D_VALIDATE_EPS)) return false;
    if (!(fabsf(dot02) <= ZCSR_GL_3D_VALIDATE_EPS)) return false;
    if (!(fabsf(dot12) <= ZCSR_GL_3D_VALIDATE_EPS)) return false;

    /* Normalized R = c/|c| must be a proper rotation: det ≈ +1. Computed from
     * the unit columns so s^3 cannot overflow/underflow the determinant, and
     * the negated <= form rejects NaN fail-closed. */
    det_r = u[0][0] * (u[1][1] * u[2][2] - u[1][2] * u[2][1])
          - u[1][0] * (u[0][1] * u[2][2] - u[0][2] * u[2][1])
          + u[2][0] * (u[0][1] * u[1][2] - u[0][2] * u[1][1]);
    if (!(det_r > 0.0f)) return false;
    if (!(fabsf(det_r - 1.0f) <= ZCSR_GL_3D_VALIDATE_EPS)) return false;
    return true;
}

bool zcsr_gl_3d_validate_shadow_bias(float bias) {
    return isfinite(bias) && bias >= 0.0f && bias <= 1.0f;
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
    /* Deterministic carrier normalization (documented defaults, not silent
     * fallback): opacity <= 0 means opaque; roughness <= 0 defaults to 0.5;
     * metallic/roughness/opacity are clamped into [0,1]. Non-finite material
     * values were already rejected by the validator above. */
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

/* Map the closed-environment light kind onto the shader light kind code:
 * directional=0, point=1, spot=2. The binding has already validated the
 * kind against the closed-environment policy. */
static int zcsr_gl_3d_shader_kind(zcsr_env_light_kind kind) {
    switch (kind) {
        case ZCSR_ENV_LIGHT_POINT:    return 1;
        case ZCSR_ENV_LIGHT_PARALLEL: return 0;
        case ZCSR_ENV_LIGHT_SPOT:     return 2;
    }
    return 0;
}

/* Pack the binding's explicit light list into the four vec4 uniform arrays.
 * zcsr_linear_binding_3d_is_valid already rejects a light_count outside
 * [0, ZCSR_GL_3D_MAX_LIGHTS] and non-finite / out-of-range light fields; the
 * clamp and finite guards below are unreachable defense in depth against a
 * future bypass, not a silent carrier fallback. */
static uint32_t zcsr_gl_3d_prepare_lights(
    const zcsr_linear_space_3d_binding* binding,
    float pos[ZCSR_GL_3D_MAX_LIGHTS * 4],
    float dir[ZCSR_GL_3D_MAX_LIGHTS * 4],
    float color[ZCSR_GL_3D_MAX_LIGHTS * 4],
    float params[ZCSR_GL_3D_MAX_LIGHTS * 4]) {
    uint32_t i;
    uint32_t count = (uint32_t)binding->light_count;
    memset(pos, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(dir, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(color, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    memset(params, 0, sizeof(float) * ZCSR_GL_3D_MAX_LIGHTS * 4);
    if (count > ZCSR_GL_3D_MAX_LIGHTS) count = ZCSR_GL_3D_MAX_LIGHTS;
    for (i = 0; i < count; ++i) {
        const zcsr_linear_binding_light* light = &binding->lights[i];
        int kind = zcsr_gl_3d_shader_kind(light->kind);
        float intensity = isfinite(light->intensity) ? light->intensity : 0.0f;
        if (intensity < 0.0f) intensity = 0.0f;
        pos[i * 4 + 0] = isfinite(light->position.x) ? light->position.x : 0.0f;
        pos[i * 4 + 1] = isfinite(light->position.y) ? light->position.y : 0.0f;
        pos[i * 4 + 2] = isfinite(light->position.z) ? light->position.z : 0.0f;
        dir[i * 4 + 0] = isfinite(light->direction.x) ? light->direction.x : 0.0f;
        dir[i * 4 + 1] = isfinite(light->direction.y) ? light->direction.y : 0.0f;
        dir[i * 4 + 2] = isfinite(light->direction.z) ? light->direction.z : 0.0f;
        dir[i * 4 + 3] = (float)kind;
        color[i * 4 + 0] = isfinite(light->color.r) ? light->color.r : 0.0f;
        color[i * 4 + 1] = isfinite(light->color.g) ? light->color.g : 0.0f;
        color[i * 4 + 2] = isfinite(light->color.b) ? light->color.b : 0.0f;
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

bool zcsr_gl_3d_begin(zcsr_gl_renderer* r,
                      const zcsr_linear_space_3d_binding* binding) {
    float light_pos[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_dir[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_color[ZCSR_GL_3D_MAX_LIGHTS * 4];
    float light_params[ZCSR_GL_3D_MAX_LIGHTS * 4];
    uint32_t light_count;
    float exposure;
    float grade_amount;
    float grade_color[3];
    const zcsr_linear_binding_palette* pal;
    if (r == NULL || binding == NULL) return false;
    if (r->target != 0) {
        ZCSR_LOG_ERROR("glrender", "3D begin: only the linear frame target is supported");
        return false;
    }
    /* Closed-environment + bias + light-policy validation runs before any GL
     * state modification, clear, or shadow pass. An invalid binding returns
     * false and leaves the previously accepted state untouched. */
    if (!zcsr_linear_binding_3d_is_valid(binding)) {
        ZCSR_LOG_ERROR("glrender", "3D begin: invalid closed-environment binding");
        return false;
    }
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_3d_init(r)) return false;

    zcsr_gl_3d_mat4_multiply(r->g3d_view_proj, binding->projection.m,
                             binding->view.m);
    memcpy(r->g3d_light_vp, binding->shadow.light_view_projection.m,
           sizeof(r->g3d_light_vp));
    light_count = zcsr_gl_3d_prepare_lights(binding, light_pos, light_dir,
                                            light_color, light_params);

    /* The binding validator already rejects a non-finite or out-of-range
     * palette; the carrier consumes these values directly instead of silently
     * neutralizing an invalid one. */
    pal = &binding->palette;
    exposure = pal->exposure;
    grade_amount = pal->grade_amount;
    grade_color[0] = pal->grade_color.r;
    grade_color[1] = pal->grade_color.g;
    grade_color[2] = pal->grade_color.b;

    if (binding->shadow.enabled &&
        !zcsr_gl_3d_ensure_shadow(r, binding->shadow.map_size)) {
        ZCSR_LOG_WARN("glrender", "3D begin: shadow map unavailable; drawing unshadowed");
        r->g3d_has_shadows = false;
    } else {
        r->g3d_has_shadows = binding->shadow.enabled && r->g3d_shadow_ready;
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
    /* Fixed depth baseline: Normal-Z, clip [-1,1], LOWER_LEFT, range [0,1],
     * clear depth 1.0, GL_LESS, depth write TRUE. The main pass never changes
     * the depth function to serve shadow comparison. */
    zcsr_gl_depth_baseline_apply(r);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glClearColor(pal->clear_color.r, pal->clear_color.g,
                 pal->clear_color.b, pal->clear_alpha);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glUseProgram(r->g3d_prog);
    glUniform1f(r->g3d_loc_exposure, exposure);
    glUniform1f(r->g3d_loc_grade_amount, grade_amount);
    glUniform3f(r->g3d_loc_grade_color, grade_color[0], grade_color[1],
                grade_color[2]);
    glUniform3f(r->g3d_loc_camera_pos,
                binding->camera_position.x, binding->camera_position.y,
                binding->camera_position.z);
    glUniform1i(r->g3d_loc_light_count, (GLint)light_count);
    glUniform4fv(r->g3d_loc_light_pos, ZCSR_GL_3D_MAX_LIGHTS, light_pos);
    glUniform4fv(r->g3d_loc_light_dir, ZCSR_GL_3D_MAX_LIGHTS, light_dir);
    glUniform4fv(r->g3d_loc_light_color, ZCSR_GL_3D_MAX_LIGHTS, light_color);
    glUniform4fv(r->g3d_loc_light_params, ZCSR_GL_3D_MAX_LIGHTS, light_params);
    glUniform3f(r->g3d_loc_ambient, pal->ambient.r, pal->ambient.g,
                pal->ambient.b);
    zcsr_gl_uniform_matrix4fv(r->g3d_loc_light_vp,
                               binding->shadow.light_view_projection.m);
    glUniform2f(r->g3d_loc_shadow_texel,
                1.0f / (float)(r->g3d_shadow_size > 0 ? r->g3d_shadow_size : 1),
                1.0f / (float)(r->g3d_shadow_size > 0 ? r->g3d_shadow_size : 1));
    r->g3d_shadow_bias = binding->shadow.bias;
    glUniform1f(r->g3d_loc_shadow_bias, r->g3d_shadow_bias);
    glUniform1i(r->g3d_loc_shadows, r->g3d_has_shadows ? 1 : 0);
    glUniform1i(r->g3d_loc_has_tex, 0);
    glUniform1i(r->g3d_loc_shadow_map, 1);
    glActiveTexture(GL_TEXTURE0 + 1u);
    glBindTexture(GL_TEXTURE_2D,
                  r->g3d_has_shadows ? r->g3d_shadow_tex : r->white_tex);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

bool zcsr_gl_3d_begin_shadow(zcsr_gl_renderer* r,
                             const zcsr_linear_space_3d_binding* binding) {
    if (r == NULL || binding == NULL) return false;
    /* Validate before entering any shadow-pass GL state; an invalid binding
     * does not touch the previously accepted bias and does not run the pass. */
    if (!zcsr_linear_binding_3d_is_valid(binding)) {
        ZCSR_LOG_ERROR("glrender", "3D shadow begin: invalid closed-environment binding");
        return false;
    }
    if (!binding->shadow.enabled) return false;
    if (!zcsr_gl_make_current(r)) return false;
    if (!zcsr_gl_3d_init(r)) return false;
    if (!zcsr_gl_3d_ensure_shadow(r, binding->shadow.map_size)) {
        ZCSR_LOG_WARN("glrender", "3D shadow pass: depth target unavailable");
        return false;
    }
    memcpy(r->g3d_light_vp, binding->shadow.light_view_projection.m,
           sizeof(r->g3d_light_vp));
    glBindFramebuffer(GL_FRAMEBUFFER, r->g3d_shadow_fbo);
    glViewport(0, 0, r->g3d_shadow_size, r->g3d_shadow_size);
    r->g3d_scissor_saved = true;
    r->g3d_scissor_was_enabled = glIsEnabled(GL_SCISSOR_TEST) ? true : false;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    /* Fixed depth baseline; shadow pass uses front-face culling for the depth
     * prepass but keeps the same Normal-Z / [0,1] / GL_LESS convention. */
    zcsr_gl_depth_baseline_apply(r);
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

bool zcsr_gl_3d_draw_mesh_material(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                                   const float model[16], const float tint[3],
                                   float opacity) {
    zcsr_gl_3d_mesh_slot* s;
    float mvp[16];
    float tint_value[3];
    float material_opacity;
    zcsr_gl_tex_entry* tex_entry;
    unsigned int tex_id;
    if (r == NULL || mesh == 0u || mesh > ZCSR_GL_3D_MAX_MESHES ||
        model == NULL) return false;
    if (!r->g3d_active && !r->g3d_shadow_active) return false;
    /* Draw boundary: the matrix must be sR before any VAO bind, upload, or
     * draw call. Invalid matrices bind nothing, upload nothing and issue no
     * GL draw; the same check runs in both main and shadow passes. */
    if (!zcsr_gl_3d_validate_model_matrix(model)) {
        ZCSR_LOG_ERROR("glrender",
                       "3D draw: rejected non-sR model matrix (uniform scale / rotation / det check)");
        return false;
    }
    s = &r->g3d_meshes[mesh - 1u];
    if (!s->in_use) return false;
    /* Draw boundary: a non-finite or non-positive opacity is rejected instead
     * of being silently clamped to the opaque default. A non-finite tint is
     * likewise rejected; a NULL tint is the documented white convenience. */
    if (!isfinite(opacity) || opacity <= 0.0f) return false;
    material_opacity = opacity > 1.0f ? 1.0f : opacity;
    material_opacity *= s->opacity;
    if (material_opacity > 1.0f) material_opacity = 1.0f;
    if (tint != NULL && (!isfinite(tint[0]) || !isfinite(tint[1]) ||
                         !isfinite(tint[2]))) {
        return false;
    }
    if (tint == NULL) {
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
    return true;
}

bool zcsr_gl_3d_draw_mesh_tinted(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                                 const float model[16], const float tint[3]) {
    return zcsr_gl_3d_draw_mesh_material(r, mesh, model, tint, 1.0f);
}

bool zcsr_gl_3d_draw_mesh(zcsr_gl_renderer* r, zcsr_gl_3d_mesh mesh,
                          const float model[16]) {
    static const float white[3] = { 1.0f, 1.0f, 1.0f };
    return zcsr_gl_3d_draw_mesh_tinted(r, mesh, model, white);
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
