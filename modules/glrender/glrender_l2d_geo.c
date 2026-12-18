/* glrender_l2d_geo.c — public G-buffer geometry submission (gl_render_l2d_geo.h).
 * One program per camera identity × VS variant; renderer-owned resources are
 * lazily initialized on the first geo_begin and released from
 * zcsr_gl_core_destroy. Never binds or changes FBO/draw-buffer state; geo_begin
 * only queries that the current framebuffer is this renderer's exact
 * four-attachment Light2D G-buffer.
 *
 * Projection arithmetic: each camera identity owns its own single source under
 * projection/; the generator emits the CPU forward fragment (consumed by the
 * matching camera module) and the GLSL projection fragment consumed here. The
 * 2D and 2.5D programs are built separately: begin_2d binds only 2D programs,
 * begin_2_5d only 2.5D programs. No hand-written second projection formula
 * lives in this file, and the 2.5D fragment is never reused with k = 0 to
 * stand in for the 2D camera.
 */
#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/gl_render_l2d_geo.h"
#include "zcsr/gl_render_light2d_ext.h"
#include "zcsr/diagnostics.h"
#include "zcsr/color_pipeline.h"
#include "zcsr/generated/camera_2d_projection.h"
#include "zcsr/generated/camera_2_5d_projection.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* glad only defines GL_TEXTURE0; unit 1 is the next consecutive value. */
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif

/* The flat API still accepts display-domain albedo; the G-buffer is linear,
 * so convert at the submission boundary through the shared color pipeline
 * instead of duplicating a second sRGB transfer curve here. */

/* ---- program / VAO registry -------------------------------------------------
 * The renderer contract is single-process / single-context / single-thread;
 * like the GL dispatch table, geo handles live in this TU's file-scope state.
 * Rows are camera identities, columns are the three VS variants (flat /
 * textured / normal-mapped). */
enum {
    GEO_CAM_2D = 0,
    GEO_CAM_2_5D = 1,
    GEO_CAM_COUNT = 2
};
enum {
    GEO_VAR_FLAT = 0,
    GEO_VAR_TEX = 1,
    GEO_VAR_NMAP = 2,
    GEO_VAR_COUNT = 3
};

typedef struct {
    unsigned int prog;
    unsigned int vao;
    unsigned int vbo;
    int loc_cam, loc_ppu, loc_k, loc_view;
    int loc_albedo, loc_emissive;
    int loc_tint, loc_sampler;
    int loc_tex_display, loc_tint_display;
    int loc_matrix0, loc_matrix1, loc_matrix2;
    int loc_nmap, loc_albedo_tex;
} geo_slot_t;

static geo_slot_t g_geo[GEO_CAM_COUNT][GEO_VAR_COUNT];
static bool g_geo_active = false;
static int g_geo_active_cam = -1;
/* Saved GL state mirrors the former renderer fields. */
static int g_saved_prog, g_saved_vao, g_saved_vbo;
static int g_saved_blend, g_saved_depth, g_saved_cull;
static int g_saved_active_tex, g_saved_unit0_tex, g_saved_unit1_tex;

/* ---- 2D similarity VS variants (consume ZCSR_GLSL_CAMERA_2D_PROJECTION) ------ */

static const char* geo_2d_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "}\n";

static const char* geo_2d_tex_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "out vec2 v_uv;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char* geo_2d_nmap_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "layout(location=2) in vec3 a_tan;\n"
    "layout(location=3) in vec2 a_uv;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "out vec3 v_tan;\n"
    "out vec2 v_uv;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "  v_tan = a_tan;\n"
    "  v_uv = a_uv;\n"
    "}\n";

/* ---- 2.5D height-shear VS variants (consume ZCSR_GLSL_CAMERA_2_5D_PROJECTION) - */

static const char* geo_25d_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform float u_k;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2_5D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "}\n";

static const char* geo_25d_tex_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform float u_k;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "out vec2 v_uv;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2_5D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "  v_uv = a_uv;\n"
    "}\n";

static const char* geo_25d_nmap_vs =
    "#version 330 core\n"
    "layout(location=0) in vec3 a_pos;\n"
    "layout(location=1) in vec3 a_norm;\n"
    "layout(location=2) in vec3 a_tan;\n"
    "layout(location=3) in vec2 a_uv;\n"
    "uniform vec2 u_cam;\n"
    "uniform float u_ppu;\n"
    "uniform float u_k;\n"
    "uniform vec2 u_view;\n"
    "out vec3 v_world;\n"
    "out vec3 v_norm;\n"
    "out vec3 v_tan;\n"
    "out vec2 v_uv;\n"
    "void main(){\n"
    ZCSR_GLSL_CAMERA_2_5D_PROJECTION
    "  v_world = a_pos;\n"
    "  v_norm = a_norm;\n"
    "  v_tan = a_tan;\n"
    "  v_uv = a_uv;\n"
    "}\n";

/* ---- Fragment shaders (projection-free: they only read world/varyings) ------ */

static const char* geo_fs =
    "#version 330 core\n"
    "in vec3 v_world;\n"
    "in vec3 v_norm;\n"
    "uniform vec4 u_albedo;\n"
    "uniform vec4 u_emissive;\n"
    "layout(location=0) out vec4 o_albedo;\n"
    "layout(location=1) out vec4 o_position;\n"
    "layout(location=2) out vec4 o_normal;\n"
    "layout(location=3) out vec4 o_emissive;\n"
    "void main(){\n"
    "  o_albedo = u_albedo;\n"
    "  o_position = vec4(v_world, 1.0);\n"
    "  o_normal = vec4(v_norm * 0.5 + 0.5, 1.0);\n"
    "  o_emissive = u_emissive;\n"
    "}\n";

/* Textured variant: same shear VS plus a UV channel; FS samples the host
 * texture on unit 0. The legacy geo_tex_face entry expects a DISPLAY texture
 * (the default texture stores GL_SRGB8_ALPHA8, decoded by the sampler) and a
 * display tint (decoded on the CPU before the uniform is set). The FS only
 * computes linear `texel * tint` and writes linear G0 (RGBA16F). The _ex
 * entry takes an explicit SRGB/LINEAR source and a DISPLAY/LINEAR tint.
 * Cutout rule: alpha < 0.5 discards so transparent pixels never overwrite the
 * G-buffer surface beneath (painter order supplies that surface). */
static const char* geo_tex_fs =
    "#version 330 core\n"
    "in vec3 v_world;\n"
    "in vec3 v_norm;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;   /* unit 0, host-owned handle */\n"
    "uniform vec4 u_tint;       /* linear RGB + linear alpha; CPU decoded display tints */\n"
    "uniform vec3 u_color_matrix0;\n"
    "uniform vec3 u_color_matrix1;\n"
    "uniform vec3 u_color_matrix2;\n"
    "uniform vec4 u_emissive;\n"
    "layout(location=0) out vec4 o_albedo;\n"
    "layout(location=1) out vec4 o_position;\n"
    "layout(location=2) out vec4 o_normal;\n"
    "layout(location=3) out vec4 o_emissive;\n"
    "void main(){\n"
    "  vec4 texel = texture(u_tex, v_uv);\n"
    "  vec3 base = texel.rgb * u_tint.rgb;\n"
    "  vec3 rgb = vec3(dot(u_color_matrix0, base),\n"
    "                  dot(u_color_matrix1, base),\n"
    "                  dot(u_color_matrix2, base));\n"
    "  vec4 rgba = vec4(rgb, texel.a * u_tint.a);\n"
    "  if (rgba.a < 0.5) discard;\n"
    "  o_albedo = rgba;\n"
    "  o_position = vec4(v_world, 1.0);\n"
    "  o_normal = vec4(v_norm * 0.5 + 0.5, 1.0);\n"
    "  o_emissive = u_emissive;\n"
    "}\n";

/* Normal-mapped textured variant: vertex carries an explicit tangent in
 * addition to the face normal, so the FS can build a TBN basis and convert
 * the tangent-space normal-map texel into the world normal written to G2.
 * Two textures: albedo on unit 0, normal map on unit 1. */
static const char* geo_nmap_fs =
    "#version 330 core\n"
    "in vec3 v_world;\n"
    "in vec3 v_norm;\n"
    "in vec3 v_tan;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_tex;    /* unit 0, albedo */\n"
    "uniform sampler2D u_nmap;   /* unit 1, tangent-space normal */\n"
    "uniform vec4 u_tint;        /* linear RGB + linear alpha */\n"
    "uniform vec4 u_emissive;\n"
    "layout(location=0) out vec4 o_albedo;\n"
    "layout(location=1) out vec4 o_position;\n"
    "layout(location=2) out vec4 o_normal;\n"
    "layout(location=3) out vec4 o_emissive;\n"
    "void main(){\n"
    "  vec4 texel = texture(u_tex, v_uv);\n"
    "  vec3 base = texel.rgb * u_tint.rgb;\n"
    "  vec4 rgba = vec4(base, texel.a * u_tint.a);\n"
    "  if (rgba.a < 0.5) discard;\n"
    "  vec3 n = normalize(v_norm);\n"
    "  vec3 t = normalize(v_tan);\n"
    "  /* Gram-Schmidt re-orthogonalize tangent against the normal. */\n"
    "  t = normalize(t - n * dot(t, n));\n"
    "  vec3 b = cross(n, t);\n"
    "  mat3 tbn = mat3(t, b, n);\n"
    "  vec3 map_n = texture(u_nmap, v_uv).rgb * 2.0 - 1.0;\n"
    "  vec3 world_n = normalize(tbn * map_n);\n"
    "  o_albedo = rgba;\n"
    "  o_position = vec4(v_world, 1.0);\n"
    "  o_normal = vec4(world_n * 0.5 + 0.5, 1.0);\n"
    "  o_emissive = u_emissive;\n"
    "}\n";

static const float geo_identity3[9] = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

static unsigned int geo_compile(unsigned int type, const char* src) {
    unsigned int shader = glCreateShader(type);
    int ok = 0;
    if (!shader) return 0;
    glShaderSource(shader, 1, &src, 0);
    glCompileShader(shader);
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        GLsizei len = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &len, log);
        if (len < 0) len = 0;
        if (len >= (GLsizei)sizeof(log)) len = (GLsizei)sizeof(log) - 1;
        log[len] = '\0';
        ZCSR_LOG_ERROR("glrender", "l2d_geo shader compile failed: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static unsigned int geo_link_program(const char* vs, const char* fs) {
    unsigned int v, f, p;
    int ok = 0;
    v = geo_compile(GL_VERTEX_SHADER, vs);
    f = geo_compile(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    p = glCreateProgram();
    if (!p) {
        glDeleteShader(v);
        glDeleteShader(f);
        return 0;
    }
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) {
        char log[1024];
        GLsizei len = 0;
        glGetProgramInfoLog(p, (GLsizei)sizeof(log), &len, log);
        if (len < 0) len = 0;
        if (len >= (GLsizei)sizeof(log)) len = (GLsizei)sizeof(log) - 1;
        log[len] = '\0';
        ZCSR_LOG_ERROR("glrender", "l2d_geo program link failed: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static void geo_slot_bind_common(geo_slot_t* s, unsigned int p) {
    s->loc_cam = glGetUniformLocation(p, "u_cam");
    s->loc_ppu = glGetUniformLocation(p, "u_ppu");
    s->loc_k = glGetUniformLocation(p, "u_k");
    s->loc_view = glGetUniformLocation(p, "u_view");
}

/* Flat variant: 6 floats/vertex (pos3 + normal3). */
static bool geo_build_flat(geo_slot_t* s, const char* vs) {
    unsigned int p = geo_link_program(vs, geo_fs);
    if (!p) return false;
    memset(s, 0, sizeof(*s));
    s->prog = p;
    geo_slot_bind_common(s, p);
    s->loc_albedo = glGetUniformLocation(p, "u_albedo");
    s->loc_emissive = glGetUniformLocation(p, "u_emissive");
    glGenVertexArrays(1, &s->vao);
    glGenBuffers(1, &s->vbo);
    if (!s->vao || !s->vbo) return false;
    glBindVertexArray(s->vao);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 6 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                          (void*)(3 * sizeof(float)));
    glBindVertexArray(0);
    return true;
}

/* Textured variant: 8 floats/vertex (pos3 + normal3 + uv2). */
static bool geo_build_tex(geo_slot_t* s, const char* vs) {
    unsigned int p = geo_link_program(vs, geo_tex_fs);
    if (!p) return false;
    memset(s, 0, sizeof(*s));
    s->prog = p;
    geo_slot_bind_common(s, p);
    s->loc_tint = glGetUniformLocation(p, "u_tint");
    s->loc_sampler = glGetUniformLocation(p, "u_tex");
    s->loc_tex_display = glGetUniformLocation(p, "u_tex_display");
    s->loc_tint_display = glGetUniformLocation(p, "u_tint_display");
    s->loc_matrix0 = glGetUniformLocation(p, "u_color_matrix0");
    s->loc_matrix1 = glGetUniformLocation(p, "u_color_matrix1");
    s->loc_matrix2 = glGetUniformLocation(p, "u_color_matrix2");
    s->loc_emissive = glGetUniformLocation(p, "u_emissive");
    glGenVertexArrays(1, &s->vao);
    glGenBuffers(1, &s->vbo);
    if (!s->vao || !s->vbo) return false;
    glBindVertexArray(s->vao);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 8 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float),
                          (void*)(6 * sizeof(float)));
    glBindVertexArray(0);
    if (s->loc_sampler >= 0) {
        glUseProgram(p);
        glUniform1i(s->loc_sampler, 0);
        glUseProgram(0);
    }
    return true;
}

/* Normal-mapped variant: 11 floats/vertex (pos3 + normal3 + tangent3 + uv2). */
static bool geo_build_nmap(geo_slot_t* s, const char* vs) {
    unsigned int p = geo_link_program(vs, geo_nmap_fs);
    if (!p) return false;
    memset(s, 0, sizeof(*s));
    s->prog = p;
    geo_slot_bind_common(s, p);
    s->loc_tint = glGetUniformLocation(p, "u_tint");
    s->loc_tex_display = glGetUniformLocation(p, "u_tex_display");
    s->loc_tint_display = glGetUniformLocation(p, "u_tint_display");
    s->loc_albedo_tex = glGetUniformLocation(p, "u_tex");
    s->loc_nmap = glGetUniformLocation(p, "u_nmap");
    glGenVertexArrays(1, &s->vao);
    glGenBuffers(1, &s->vbo);
    if (!s->vao || !s->vbo) return false;
    glBindVertexArray(s->vao);
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, 6 * 11 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 11 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 11 * sizeof(float),
                          (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, 11 * sizeof(float),
                          (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, 11 * sizeof(float),
                          (void*)(9 * sizeof(float)));
    glBindVertexArray(0);
    glUseProgram(p);
    if (s->loc_albedo_tex >= 0)
        glUniform1i(s->loc_albedo_tex, 0);
    if (s->loc_nmap >= 0)
        glUniform1i(s->loc_nmap, 1);
    glUseProgram(0);
    return true;
}

static void geo_cleanup_cam(int cam) {
    int var;
    for (var = 0; var < GEO_VAR_COUNT; ++var) {
        geo_slot_t* s = &g_geo[cam][var];
        if (s->vbo) glDeleteBuffers(1, &s->vbo);
        if (s->vao) glDeleteVertexArrays(1, &s->vao);
        if (s->prog) glDeleteProgram(s->prog);
        memset(s, 0, sizeof(*s));
    }
}

/* Lazy one-time resource init for one camera identity: flat + textured +
 * normal-mapped programs/VAOs/VBOs share one lifecycle. Any variant failure
 * rolls the whole camera set back so the next begin retries from zero. */
static bool geo_ensure_cam(zcsr_gl_renderer* r, int cam) {
    const char* flat_vs;
    const char* tex_vs;
    const char* nmap_vs;
    (void)r;
    if (g_geo[cam][GEO_VAR_FLAT].prog != 0u) return true;

    if (cam == GEO_CAM_2D) {
        flat_vs = geo_2d_vs;
        tex_vs = geo_2d_tex_vs;
        nmap_vs = geo_2d_nmap_vs;
    } else {
        flat_vs = geo_25d_vs;
        tex_vs = geo_25d_tex_vs;
        nmap_vs = geo_25d_nmap_vs;
    }

    if (!geo_build_flat(&g_geo[cam][GEO_VAR_FLAT], flat_vs) ||
        !geo_build_tex(&g_geo[cam][GEO_VAR_TEX], tex_vs) ||
        !geo_build_nmap(&g_geo[cam][GEO_VAR_NMAP], nmap_vs)) {
        geo_cleanup_cam(cam);
        return false;
    }
    return true;
}

/* Internal: release renderer-owned geo resources (core destroy path, GL current). */
void zcsr_gl_l2d_geo_cleanup(zcsr_gl_renderer* r) {
    (void)r;
    geo_cleanup_cam(GEO_CAM_2D);
    geo_cleanup_cam(GEO_CAM_2_5D);
    g_geo_active = false;
    g_geo_active_cam = -1;
}

/* Shared begin: upload the projection from already-extracted camera View
 * values. The GL carrier selects no environment and calls no factory. */
static bool geo_begin_with(zcsr_gl_renderer* renderer, int cam,
                           float cx, float cy, float ppu, float k)
{
    GLint viewport[4];
    int var;
    if (renderer == NULL) return false;
    if (!isfinite(cx) || !isfinite(cy) || !isfinite(ppu) || ppu <= 0.0f) {
        return false;
    }
    /* Only the 2.5D fragment carries a shear term; its k must be non-negative. */
    if (cam == GEO_CAM_2_5D && (!isfinite(k) || k < 0.0f)) return false;
    if (g_geo_active) return false; /* nested begin */
    if (!zcsr_gl_make_current(renderer)) return false;
    zcsr_gl_state_cache_invalidate(renderer); /* geo pass binds its own program/VAO/texture */
    /* LIT is a G-buffer pass, not a default-framebuffer painter. Reject the
     * call if the caller skipped zcsr_light2d_begin_geometry instead of
     * silently drawing faces into whatever target happens to be bound. */
    if (!zcsr_gl_l2d_gbuffer_is_bound(renderer)) return false;
    if (!geo_ensure_cam(renderer, cam)) return false;

    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &g_saved_vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &g_saved_vbo);
    glGetIntegerv(GL_CURRENT_PROGRAM, &g_saved_prog);
    glGetIntegerv(GL_BLEND, &g_saved_blend);
    glGetIntegerv(GL_DEPTH_TEST, &g_saved_depth);
    glGetIntegerv(GL_CULL_FACE, &g_saved_cull);
    /* Save active unit and both sampler slots: unit 0 (albedo) and unit 1
     * (normal map, bound only by the nmap path). geo_end restores both. */
    glGetIntegerv(GL_ACTIVE_TEXTURE, &g_saved_active_tex);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &g_saved_unit0_tex);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &g_saved_unit1_tex);
    glActiveTexture(GL_TEXTURE0);

    glDisable(GL_BLEND);   /* opaque geometry into the G-buffer */
    glDisable(GL_DEPTH_TEST); /* no depth attachment: painter's order contract */
    glDisable(GL_CULL_FACE);  /* world-space winding, culling is caller's job */

    glGetIntegerv(GL_VIEWPORT, viewport);
    for (var = 0; var < GEO_VAR_COUNT; ++var) {
        geo_slot_t* s = &g_geo[cam][var];
        glUseProgram(s->prog);
        if (s->loc_view >= 0) {
            glUniform2f(s->loc_view,
                        (float)viewport[2], (float)viewport[3]);
        }
        if (s->loc_cam >= 0) {
            glUniform2f(s->loc_cam, cx, cy);
        }
        if (s->loc_ppu >= 0) {
            glUniform1f(s->loc_ppu, ppu);
        }
        if (s->loc_k >= 0) {
            glUniform1f(s->loc_k, k);
        }
        if (var == GEO_VAR_TEX && s->loc_matrix0 >= 0) {
            glUniform3f(s->loc_matrix0,
                        geo_identity3[0], geo_identity3[1], geo_identity3[2]);
            glUniform3f(s->loc_matrix1,
                        geo_identity3[3], geo_identity3[4], geo_identity3[5]);
            glUniform3f(s->loc_matrix2,
                        geo_identity3[6], geo_identity3[7], geo_identity3[8]);
        }
    }
    g_geo_active = true;
    g_geo_active_cam = cam;
    return true;
}

bool zcsr_gl_l2d_geo_begin_2d(zcsr_gl_renderer* renderer,
                              const zcsr_camera_2d* camera)
{
    if (camera == NULL) return false;
    if (!isfinite(camera->center_x) || !isfinite(camera->center_y) ||
        !isfinite(camera->px_per_unit) || camera->px_per_unit <= 0.0f) {
        return false;
    }
    /* 2D similarity: no shear term; the 2D projection fragment owns this path. */
    return geo_begin_with(renderer, GEO_CAM_2D,
                          camera->center_x, camera->center_y,
                          camera->px_per_unit, 0.0f);
}

bool zcsr_gl_l2d_geo_begin_2_5d(zcsr_gl_renderer* renderer,
                                const zcsr_camera_2_5d* camera)
{
    if (camera == NULL) return false;
    if (!isfinite(camera->center_x) || !isfinite(camera->center_y) ||
        !isfinite(camera->px_per_unit) || camera->px_per_unit <= 0.0f ||
        !isfinite(camera->height_shear) || camera->height_shear < 0.0f) {
        return false;
    }
    return geo_begin_with(renderer, GEO_CAM_2_5D,
                          camera->center_x, camera->center_y,
                          camera->px_per_unit, camera->height_shear);
}

bool zcsr_gl_l2d_geo_face(zcsr_gl_renderer* renderer,
                          const float corners_xyz[12],
                          const float albedo_rgba[4],
                          const float normal_xyz[3],
                          const float emissive_rgba[4]) {
    float verts[6 * 6];
    int i;
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    geo_slot_t* flat;

    if (renderer == NULL || !g_geo_active) return false;
    flat = &g_geo[g_geo_active_cam][GEO_VAR_FLAT];
    if (corners_xyz == NULL || albedo_rgba == NULL ||
        normal_xyz == NULL || emissive_rgba == NULL) return false;
    for (i = 0; i < 12; ++i) {
        if (!isfinite(corners_xyz[i])) return false;
    }
    for (i = 0; i < 4; ++i) {
        if (!isfinite(albedo_rgba[i]) || !isfinite(emissive_rgba[i])) return false;
    }
    for (i = 0; i < 3; ++i) {
        if (!isfinite(normal_xyz[i])) return false;
    }
    /* per-face uniform color/emission; two triangles from the boundary order */
    for (i = 0; i < 6; ++i) {
        const int c = idx[i];
        verts[i * 6 + 0] = corners_xyz[c * 3 + 0];
        verts[i * 6 + 1] = corners_xyz[c * 3 + 1];
        verts[i * 6 + 2] = corners_xyz[c * 3 + 2];
        verts[i * 6 + 3] = normal_xyz[0];
        verts[i * 6 + 4] = normal_xyz[1];
        verts[i * 6 + 5] = normal_xyz[2];
    }
    glUseProgram(flat->prog);
    if (flat->loc_albedo >= 0) {
        float albedo_linear[4];
        const zcsr_color_pipeline_desc* pipeline = renderer->color_pipeline != NULL
            ? renderer->color_pipeline : zcsr_color_pipeline_default();
        albedo_linear[0] = zcsr_color_pipeline_to_linear(pipeline, albedo_rgba[0]);
        albedo_linear[1] = zcsr_color_pipeline_to_linear(pipeline, albedo_rgba[1]);
        albedo_linear[2] = zcsr_color_pipeline_to_linear(pipeline, albedo_rgba[2]);
        albedo_linear[3] = albedo_rgba[3];
        glUniform4f(flat->loc_albedo,
                    albedo_linear[0], albedo_linear[1],
                    albedo_linear[2], albedo_linear[3]);
    }
    if (flat->loc_emissive >= 0) {
        glUniform4f(flat->loc_emissive,
                    emissive_rgba[0], emissive_rgba[1],
                    emissive_rgba[2], emissive_rgba[3]);
    }
    glBindVertexArray(flat->vao);
    glBindBuffer(GL_ARRAY_BUFFER, flat->vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    return true;
}

/* The G-buffer stores linear albedo. A display tint is decoded here, on the
 * CPU, so the fragment shader always multiplies linear texel by linear tint and
 * contains no gamma/linear branch. */
static void geo_linearize_tint(zcsr_gl_renderer* renderer,
                               const float tint_rgba[4],
                               bool display,
                               float out[4]) {
    const zcsr_color_pipeline_desc* p = renderer->color_pipeline != NULL
        ? renderer->color_pipeline : zcsr_color_pipeline_default();
    out[0] = display ? zcsr_color_pipeline_to_linear(p, tint_rgba[0]) : tint_rgba[0];
    out[1] = display ? zcsr_color_pipeline_to_linear(p, tint_rgba[1]) : tint_rgba[1];
    out[2] = display ? zcsr_color_pipeline_to_linear(p, tint_rgba[2]) : tint_rgba[2];
    out[3] = tint_rgba[3];
}

static bool geo_tex_face_impl(zcsr_gl_renderer* renderer,
                              zcsr_gl_texture texture,
                              const float corners_xyz[12],
                              const float uv_st[8],
                              const float tint_rgba[4],
                              zcsr_l2d_tint_space tint_space,
                              const float color_matrix_row_major[9],
                              const float normal_xyz[3],
                              const float emissive_rgba[4]) {
    float verts[6 * 8];
    float tint_linear[4];
    int i;
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    zcsr_gl_tex_entry* e;
    geo_slot_t* tex;

    if (renderer == NULL || !g_geo_active) return false;
    if (tint_space != ZCSR_L2D_TINT_DISPLAY &&
        tint_space != ZCSR_L2D_TINT_LINEAR) return false;
    tex = &g_geo[g_geo_active_cam][GEO_VAR_TEX];
    if (tex->prog == 0u) return false; /* partial init guard */
    if (corners_xyz == NULL || uv_st == NULL || tint_rgba == NULL ||
        normal_xyz == NULL || emissive_rgba == NULL) return false;
    e = zcsr_gl_find_tex(renderer, texture);
    if (e == NULL || e->id == 0u) return false; /* host-owned handle must be live */
    for (i = 0; i < 12; ++i) {
        if (!isfinite(corners_xyz[i])) return false;
    }
    for (i = 0; i < 8; ++i) {
        if (!isfinite(uv_st[i])) return false;
    }
    for (i = 0; i < 4; ++i) {
        if (!isfinite(tint_rgba[i]) || !isfinite(emissive_rgba[i])) return false;
    }
    for (i = 0; i < 3; ++i) {
        if (!isfinite(normal_xyz[i])) return false;
    }
    geo_linearize_tint(renderer, tint_rgba,
                       tint_space == ZCSR_L2D_TINT_DISPLAY, tint_linear);
    for (i = 0; i < 6; ++i) {
        const int c = idx[i];
        verts[i * 8 + 0] = corners_xyz[c * 3 + 0];
        verts[i * 8 + 1] = corners_xyz[c * 3 + 1];
        verts[i * 8 + 2] = corners_xyz[c * 3 + 2];
        verts[i * 8 + 3] = normal_xyz[0];
        verts[i * 8 + 4] = normal_xyz[1];
        verts[i * 8 + 5] = normal_xyz[2];
        verts[i * 8 + 6] = uv_st[c * 2 + 0];
        verts[i * 8 + 7] = uv_st[c * 2 + 1];
    }
    glUseProgram(tex->prog);
    if (tex->loc_tint >= 0) {
        glUniform4f(tex->loc_tint,
                    tint_linear[0], tint_linear[1], tint_linear[2], tint_linear[3]);
    }
    if (tex->loc_emissive >= 0) {
        glUniform4f(tex->loc_emissive,
                    emissive_rgba[0], emissive_rgba[1],
                    emissive_rgba[2], emissive_rgba[3]);
    }
    if (tex->loc_matrix0 >= 0) {
        const float* m = color_matrix_row_major ? color_matrix_row_major : geo_identity3;
        if (color_matrix_row_major) {
            for (int mi = 0; mi < 9; ++mi) {
                if (!isfinite(m[mi])) return false;
            }
        }
        glUniform3f(tex->loc_matrix0, m[0], m[1], m[2]);
        glUniform3f(tex->loc_matrix1, m[3], m[4], m[5]);
        glUniform3f(tex->loc_matrix2, m[6], m[7], m[8]);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, e->id);
    glBindVertexArray(tex->vao);
    glBindBuffer(GL_ARRAY_BUFFER, tex->vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    return true;
}

bool zcsr_gl_l2d_geo_tex_face(zcsr_gl_renderer* renderer,
                              zcsr_gl_texture texture,
                              const float corners_xyz[12],
                              const float uv_st[8],
                              const float tint_rgba[4],
                              const float normal_xyz[3],
                              const float emissive_rgba[4]) {
    return geo_tex_face_impl(renderer, texture, corners_xyz, uv_st, tint_rgba,
                             ZCSR_L2D_TINT_DISPLAY, NULL, normal_xyz, emissive_rgba);
}

bool zcsr_gl_l2d_geo_tex_face_ex(zcsr_gl_renderer* renderer,
                                 zcsr_gl_texture texture,
                                 const float corners_xyz[12],
                                 const float uv_st[8],
                                 const float tint_rgba[4],
                                 zcsr_l2d_tint_space tint_space,
                                 const float color_matrix_row_major[9],
                                 const float normal_xyz[3],
                                 const float emissive_rgba[4]) {
    return geo_tex_face_impl(renderer, texture, corners_xyz, uv_st, tint_rgba,
                             tint_space, color_matrix_row_major,
                             normal_xyz, emissive_rgba);
}

/* NORMAL-MAPPED textured face: albedo texture plus a tangent-space normal
 * texture. The caller supplies both the face normal AND the tangent direction
 * (unit world vectors); the FS builds TBN and writes the perturbed world
 * normal to G2. Same cutout rule as geo_tex_face. */
bool zcsr_gl_l2d_geo_nmap_face(zcsr_gl_renderer* renderer,
                               zcsr_gl_texture albedo_tex,
                               zcsr_gl_texture normal_tex,
                               const float corners_xyz[12],
                               const float uv_st[8],
                               const float tint_rgba[4],
                               const float normal_xyz[3],
                               const float tangent_xyz[3],
                               const float emissive_rgba[4]) {
    /* 6 vertices x 11 floats: pos3 + normal3 + tangent3 + uv2. */
    float verts[6 * 11];
    float tint_linear[4];
    int i;
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    zcsr_gl_tex_entry* ae;
    zcsr_gl_tex_entry* ne;
    geo_slot_t* nmap;

    if (renderer == NULL || !g_geo_active) return false;
    nmap = &g_geo[g_geo_active_cam][GEO_VAR_NMAP];
    if (nmap->prog == 0u) return false;
    if (corners_xyz == NULL || uv_st == NULL || tint_rgba == NULL ||
        normal_xyz == NULL || tangent_xyz == NULL ||
        emissive_rgba == NULL) return false;
    ae = zcsr_gl_find_tex(renderer, albedo_tex);
    ne = zcsr_gl_find_tex(renderer, normal_tex);
    if (ae == NULL || ae->id == 0u || ne == NULL || ne->id == 0u) return false;
    for (i = 0; i < 12; ++i)
        if (!isfinite(corners_xyz[i])) return false;
    for (i = 0; i < 8; ++i)
        if (!isfinite(uv_st[i])) return false;
    for (i = 0; i < 4; ++i)
        if (!isfinite(tint_rgba[i]) || !isfinite(emissive_rgba[i])) return false;
    for (i = 0; i < 3; ++i)
        if (!isfinite(normal_xyz[i]) || !isfinite(tangent_xyz[i])) return false;
    geo_linearize_tint(renderer, tint_rgba, true, tint_linear);

    for (i = 0; i < 6; ++i) {
        const int c = idx[i];
        float* v = &verts[i * 11];
        v[0] = corners_xyz[c * 3 + 0];
        v[1] = corners_xyz[c * 3 + 1];
        v[2] = corners_xyz[c * 3 + 2];
        v[3] = normal_xyz[0];
        v[4] = normal_xyz[1];
        v[5] = normal_xyz[2];
        v[6] = tangent_xyz[0];
        v[7] = tangent_xyz[1];
        v[8] = tangent_xyz[2];
        v[9]  = uv_st[c * 2 + 0];
        v[10] = uv_st[c * 2 + 1];
    }

    glUseProgram(nmap->prog);
    if (nmap->loc_tint >= 0)
        glUniform4f(nmap->loc_tint,
                    tint_linear[0], tint_linear[1], tint_linear[2], tint_linear[3]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ae->id);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, ne->id);
    glBindVertexArray(nmap->vao);
    glBindBuffer(GL_ARRAY_BUFFER, nmap->vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    return true;
}

bool zcsr_gl_l2d_geo_end(zcsr_gl_renderer* renderer) {
    if (renderer == NULL || !g_geo_active) return false;
    if (!zcsr_gl_make_current(renderer)) return false;
    glUseProgram((GLuint)g_saved_prog);
    glBindVertexArray((GLuint)g_saved_vao);
    glBindBuffer(GL_ARRAY_BUFFER, (GLuint)g_saved_vbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)g_saved_unit0_tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (GLuint)g_saved_unit1_tex);
    glActiveTexture((GLenum)g_saved_active_tex);
    if (g_saved_blend != 0) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (g_saved_depth != 0) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (g_saved_cull != 0) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    g_geo_active = false;
    g_geo_active_cam = -1;
    return true;
}
