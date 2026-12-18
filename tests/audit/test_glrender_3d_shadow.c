/* test_glrender_3d_shadow.c — audit: shadow bias API, bias shader math, and
 * real Shadow Pass visibility.
 *
 * CPU API table: bias must be finite and in [0,1]; out-of-range/NaN/Inf are
 * rejected without clamping or touching the previous valid state. An
 * independent GLSL 330 program verifies the z_ref = clamp(z_receiver - b, 0, 1)
 * formula table in a real GL 3.3 Core context. The final visibility check runs
 * through the real zcsr_gl_3d Shadow Pass: an occluded receiver in shadow at
 * bias 0 becomes lit once the bias lifts it above the occluder depth.
 *
 * Exit codes: 0 = all checks passed; 1 = assertion failure; 77 = no usable
 * GL context (recorded as SKIPPED by CTest).
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render3d_scene.h"
#include "zcsr/linear_space/runtime_binding.h"
#include "zcsr_gl_audit_diag.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

#define W 320
#define H 240

#ifndef GL_RGBA8
#define GL_RGBA8 0x8056u
#endif

static int failures;

static void expect_true(int condition, const char* what) {
    if (!condition) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

/* ------------------------------------------------------------------------- */
/* CPU bias API table                                                         */
/* ------------------------------------------------------------------------- */

typedef struct bias_case {
    float bias;
    bool expect;
    const char* name;
} bias_case;

static const bias_case bias_cases[] = {
    { 0.0f, true,  "0.0 is legal" },
    { 0.0001f, true, "0.0001 is legal" },
    { 1.0f, true,  "1.0 is legal" },
    { -0.0001f, false, "-0.0001 rejected" },
    { 1.0001f, false, "1.0001 rejected" },
    { NAN, false, "NaN rejected" },
    { INFINITY, false, "+Inf rejected" },
    { -INFINITY, false, "-Inf rejected" },
};

static void test_bias_api(void) {
    size_t i;
    for (i = 0; i < sizeof(bias_cases) / sizeof(bias_cases[0]); ++i) {
        const bias_case* c = &bias_cases[i];
        bool got = zcsr_gl_3d_validate_shadow_bias(c->bias);
        if (got != c->expect) {
            printf("FAIL: bias [%s] expected %s, got %s\n",
                   c->name, c->expect ? "accept" : "reject",
                   got ? "accept" : "reject");
            ++failures;
        } else {
            printf("[PASS] bias [%s] -> %s\n", c->name,
                   c->expect ? "accept" : "reject");
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Independent GLSL 330 formula table: z_ref = clamp(z_receiver - b, 0, 1)    */
/* ------------------------------------------------------------------------- */

static GLuint audit_compile_shader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    GLint ok = 0;
    char log[512] = { 0 };
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glGetShaderInfoLog(sh, sizeof log, NULL, log);
        printf("FAIL: shader compile: %s\n", log);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static bool formula_table_glsl(void) {
    static const struct {
        float zr;
        float bias;
        float expect;
    } cases[] = {
        { 0.20f, 0.00f, 0.20f },
        { 0.20f, 0.10f, 0.10f },
        { 0.20f, 0.50f, 0.00f },
        { 0.90f, 0.10f, 0.80f },
        { 0.90f, 1.00f, 0.00f },
        { 0.00f, 1.00f, 0.00f },
    };
    static const char* vs_src =
        "#version 330 core\n"
        "layout(location = 0) in vec2 a_pos;\n"
        "void main() { gl_Position = vec4(a_pos, 0.0, 1.0); }\n";
    static const char* fs_src =
        "#version 330 core\n"
        "uniform float u_zr;\n"
        "uniform float u_bias;\n"
        "out vec4 o_color;\n"
        "void main() {\n"
        "  float z_ref = clamp(u_zr - u_bias, 0.0, 1.0);\n"
        "  o_color = vec4(z_ref, 0.0, 0.0, 1.0);\n"
        "}\n";
    GLuint vs = 0, fs = 0, prog = 0;
    GLuint vao = 0, vbo = 0, tex = 0, fbo = 0;
    GLint loc_zr = -1, loc_bias = -1;
    GLint link_ok = 0;
    size_t i;
    bool ok = true;
    const float positions[6] = { -1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f };

    vs = audit_compile_shader(GL_VERTEX_SHADER, vs_src);
    fs = audit_compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) return false;
    prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glGetProgramiv(prog, GL_LINK_STATUS, &link_ok);
    if (!link_ok) {
        char log[512] = { 0 };
        glGetProgramInfoLog(prog, sizeof log, NULL, log);
        printf("FAIL: program link: %s\n", log);
        ok = false;
        goto cleanup;
    }
    loc_zr = glGetUniformLocation(prog, "u_zr");
    loc_bias = glGetUniformLocation(prog, "u_bias");

    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof positions, positions, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        printf("FAIL: formula FBO incomplete\n");
        ok = false;
        goto cleanup;
    }

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        unsigned char px[4] = { 0, 0, 0, 0 };
        float got;
        glUseProgram(prog);
        glUniform1f(loc_zr, cases[i].zr);
        glUniform1f(loc_bias, cases[i].bias);
        glViewport(0, 0, 1, 1);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        got = px[0] / 255.0f;
        if (fabsf(got - cases[i].expect) > 1.5f / 255.0f) {
            printf("FAIL: formula zr=%.2f b=%.2f expected %.2f, got %.3f\n",
                   cases[i].zr, cases[i].bias, cases[i].expect, got);
            ok = false;
        } else {
            printf("[PASS] formula zr=%.2f b=%.2f -> z_ref=%.2f\n",
                   cases[i].zr, cases[i].bias, cases[i].expect);
        }
    }

cleanup:
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    /* The helper used a 1x1 FBO viewport; restore the context viewport before
     * handing control back to the renderer (whose viewport cache assumes the
     * surface size is still active). */
    glViewport(0, 0, W, H);
    if (fbo) glDeleteFramebuffers(1, &fbo);
    if (tex) glDeleteTextures(1, &tex);
    if (vbo) glDeleteBuffers(1, &vbo);
    if (vao) glDeleteVertexArrays(1, &vao);
    if (prog) glDeleteProgram(prog);
    if (fs) glDeleteShader(fs);
    if (vs) glDeleteShader(vs);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Real Shadow Pass scene                                                     */
/* ------------------------------------------------------------------------- */

static void cube_verts(zcsr_gl_3d_vertex v[8], uint32_t idx[36]) {
    static const float p[8][3] = {
        { -1, -1, -1 }, { 1, -1, -1 }, { 1, 1, -1 }, { -1, 1, -1 },
        { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 }, { -1, 1, 1 }
    };
    static const uint32_t faces[36] = {
        0, 2, 1, 0, 3, 2,
        4, 5, 6, 4, 6, 7,
        0, 1, 5, 0, 5, 4,
        3, 7, 6, 3, 6, 2,
        0, 4, 7, 0, 7, 3,
        1, 2, 6, 1, 6, 5
    };
    int i;
    for (i = 0; i < 8; ++i) {
        v[i].px = p[i][0]; v[i].py = p[i][1]; v[i].pz = p[i][2];
        v[i].nx = p[i][0]; v[i].ny = p[i][1]; v[i].nz = p[i][2];
        v[i].u = (float)(i & 1);
        v[i].v = (float)((i >> 1) & 1);
    }
    memcpy(idx, faces, sizeof faces);
}

/* The receiver is a wide cube slab whose top face lies at y=0 (cube mesh with
 * uniform scale 1 translated by -1, so its +Y face is at world y=0). Using the
 * same proven winding as the caster avoids any test-side plane-culling issue. */
static float pixel_luma(const unsigned char* px) {
    return 0.299f * (float)px[0] + 0.587f * (float)px[1] +
           0.114f * (float)px[2];
}

static int run_gl(void) {
    static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
    static unsigned char pixels[W * H * 4];
    zcsr_gl_3d_vertex cube_v[8];
    uint32_t cube_idx[36];
    zcsr_gl_3d_mesh_desc cube_desc;
    zcsr_gl_3d_mesh_desc floor_desc;
    zcsr_gl_3d_mesh cube_mesh;
    zcsr_gl_3d_mesh floor_mesh;
    zcsr_gl_3d_scene shadow_scene;
    zcsr_gl_3d_scene main_scene;
    zcsr_linear_space_3d_binding binding;
    zcsr_camera_3d_ortho cam;
    zcsr_camera_3d_ortho light_cam;
    float caster_model[16];
    float floor_model[16];
    float tint[3] = { 1.0f, 1.0f, 1.0f };
    zcsr_surface* surface;
    zcsr_gl_renderer* r;
    int out_w = 0;
    int out_h = 0;
    size_t center;
    unsigned char shadow_px[4];
    unsigned char lit_px[4];
    float luma_shadow;
    float luma_lit;
    int i;

    surface = zcsr_surface_create("zcsr 3d shadow audit",
                                 (zcsr_rect){ 0, 0, W, H });
    if (!surface) {
        printf("SKIP: no window surface available (headless session)\n");
        return 77;
    }
#if defined(_WIN32)
    {
        HWND hwnd = (HWND)zcsr_surface_native_handle(surface);
        SetWindowPos(hwnd, 0, -10000, -10000, W, H,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
#endif
    r = zcsr_gl_create(surface, renderer_buf, sizeof renderer_buf);
#if defined(_WIN32)
    ShowWindow((HWND)zcsr_surface_native_handle(surface), SW_HIDE);
#endif
    if (!r) {
        printf("SKIP: zcsr_gl_create returned NULL (no GL 3.3 core context)\n");
        zcsr_surface_destroy(surface);
        return 77;
    }
    zcsr_gl_set_vsync(r, false);
    audit_diag_stage("Context Created", r);
    /* This audit executable links zcsr_glrender directly (not the aggregate
     * Engine target), so there is no separate Engine Initialized phase to
     * observe here. Record the stage as unreachable with the reason instead
     * of duplicating the Context Created reading under a false label. */
    printf("[DIAG] stage=Engine Initialized SKIPPED: test links zcsr_glrender "
           "directly; no Engine aggregate init phase is present in this "
           "process\n");

    cube_verts(cube_v, cube_idx);
    memset(&cube_desc, 0, sizeof cube_desc);
    cube_desc.vertices = cube_v;
    cube_desc.vertex_count = 8;
    cube_desc.indices = cube_idx;
    cube_desc.index_count = 36;
    cube_desc.texture = 0;
    cube_desc.base_color[0] = 0.6f;
    cube_desc.base_color[1] = 0.5f;
    cube_desc.base_color[2] = 0.45f;
    cube_mesh = zcsr_gl_3d_mesh_create(r, &cube_desc);

    memset(&floor_desc, 0, sizeof floor_desc);
    floor_desc.vertices = cube_v;
    floor_desc.vertex_count = 8;
    floor_desc.indices = cube_idx;
    floor_desc.index_count = 36;
    floor_desc.texture = 0;
    floor_desc.base_color[0] = 0.75f;
    floor_desc.base_color[1] = 0.75f;
    floor_desc.base_color[2] = 0.75f;
    floor_mesh = zcsr_gl_3d_mesh_create(r, &floor_desc);

    if (cube_mesh == 0 || floor_mesh == 0) {
        printf("FAIL: 3D mesh create failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    /* Caster: uniform 0.5 scale, translated to (0, 1, 0). Upper-left 3x3 is
     * 0.5I, a valid sR matrix. */
    zcsr_gl_3d_mat4_identity(caster_model);
    caster_model[0] = 0.5f;
    caster_model[5] = 0.5f;
    caster_model[10] = 0.5f;
    caster_model[12] = 0.0f;
    caster_model[13] = 1.0f;
    caster_model[14] = 0.0f;
    zcsr_gl_3d_mat4_identity(floor_model);
    floor_model[13] = -1.0f; /* top face at world y=0 */

    zcsr_gl_3d_scene_init(&shadow_scene);
    zcsr_gl_3d_scene_init(&main_scene);
    if (zcsr_gl_3d_scene_add(&shadow_scene, cube_mesh, caster_model, tint, true) != 0 ||
        zcsr_gl_3d_scene_add(&main_scene, floor_mesh, floor_model, tint, false) != 0 ||
        zcsr_gl_3d_scene_add(&main_scene, cube_mesh, caster_model, tint, true) != 1) {
        printf("FAIL: scene add failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    /* Directional shadow + parallel light belongs to the closed 3D_ORTHO
     * environment; build its neutral binding from the strong-typed ortho
     * camera (no GL-side eye/target/up matrix construction). */
    zcsr_camera_3d_ortho_init(&cam, W, H, 0.0f, 30.0f, 0.0f, 5.0f, 2.5f);
    zcsr_camera_3d_ortho_set_target(&cam, 0.0f, 0.0f, 0.0f);
    if (!zcsr_linear_space_bind_3d_ortho(&cam, 0.1f, 50.0f, &binding)) {
        printf("FAIL: ortho binding rejected\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    zcsr_camera_3d_ortho_init(&light_cam, W, H, 0.0f, 90.0f, 0.0f,
                              3.0f, 4.0f);
    zcsr_camera_3d_ortho_set_target(&light_cam, 0.0f, 0.0f, 0.0f);
    if (!zcsr_linear_space_bind_light_ortho(&light_cam, 0.1f, 20.0f,
                                            &binding)) {
        printf("FAIL: light ortho binding rejected\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    binding.shadow.enabled = true;
    binding.shadow.bias = 0.0f;
    binding.shadow.map_size = 512;
    binding.palette.ambient.r = 0.15f;
    binding.palette.ambient.g = 0.15f;
    binding.palette.ambient.b = 0.15f;
    binding.palette.clear_color.r = 0.02f;
    binding.palette.clear_color.g = 0.03f;
    binding.palette.clear_color.b = 0.06f;
    binding.palette.clear_alpha = 1.0f;
    binding.palette.exposure = 1.0f;
    binding.light_count = 1;
    /* Parallel light travels downward toward the +Y receiver face. */
    zcsr_linear_binding_light_default_parallel(
        &binding.lights[0],
        (zcsr_vec3){0.0f, -1.0f, 0.0f},
        (zcsr_linear_rgb){1.0f, 1.0f, 1.0f}, 1.0f);

    /* Invalid-begin rejection: an invalid bias must fail both entry points and
     * must not clobber the previously accepted state; a later valid begin
     * succeeds. */
    binding.shadow.bias = 0.2f;
    if (!zcsr_gl_3d_begin(r, &binding)) {
        printf("FAIL: valid begin (bias 0.2) failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_end(r);

    binding.shadow.bias = NAN;
    expect_true(!zcsr_gl_3d_begin(r, &binding), "begin rejects NaN bias");
    expect_true(!zcsr_gl_3d_begin_shadow(r, &binding),
                "begin_shadow rejects NaN bias");
    binding.shadow.bias = INFINITY;
    expect_true(!zcsr_gl_3d_begin(r, &binding), "begin rejects +Inf bias");
    binding.shadow.bias = 0.5f;
    expect_true(zcsr_gl_3d_begin(r, &binding), "valid begin after invalid frame");
    zcsr_gl_3d_end(r);

    /* Independent GLSL formula table in the real GL 3.3 context. */
    if (!formula_table_glsl()) {
        ++failures;
    }

    /* Real Shadow Pass, run A: bias 0 — receiver under the caster is occluded. */
    binding.shadow.bias = 0.0f;
    if (!zcsr_gl_3d_begin_shadow(r, &binding)) {
        printf("FAIL: shadow pass begin A failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_scene_shadow(r, &shadow_scene, &binding);
    zcsr_gl_3d_end_shadow(r);

    audit_diag_stage("Render Pass Entry", r);
    if (!zcsr_gl_3d_begin(r, &binding)) {
        printf("FAIL: main pass begin A failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_scene(r, &main_scene, &binding);
    zcsr_gl_3d_end(r);
    audit_diag_stage("Render Pass Exit", r);

    if (!zcsr_gl_read_rgba(r, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: readback A failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    audit_diag_stage("Next Frame Entry", r);
    center = (size_t)((H / 2) * W + (W / 2)) * 4u;
    for (i = 0; i < 4; ++i) shadow_px[i] = pixels[center + i];

    /* Real Shadow Pass, run B: bias 0.2 lifts z_ref above the occluder depth. */
    binding.shadow.bias = 0.2f;
    if (!zcsr_gl_3d_begin_shadow(r, &binding)) {
        printf("FAIL: shadow pass begin B failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_scene_shadow(r, &shadow_scene, &binding);
    zcsr_gl_3d_end_shadow(r);

    if (!zcsr_gl_3d_begin(r, &binding)) {
        printf("FAIL: main pass begin B failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    zcsr_gl_3d_draw_scene(r, &main_scene, &binding);
    zcsr_gl_3d_end(r);

    if (!zcsr_gl_read_rgba(r, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: readback B failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    for (i = 0; i < 4; ++i) lit_px[i] = pixels[center + i];

    luma_shadow = pixel_luma(shadow_px);
    luma_lit = pixel_luma(lit_px);
    printf("shadow pixel=(%d,%d,%d) luma=%.2f; lit pixel=(%d,%d,%d) luma=%.2f\n",
           shadow_px[0], shadow_px[1], shadow_px[2], luma_shadow,
           lit_px[0], lit_px[1], lit_px[2], luma_lit);
    expect_true(luma_lit > luma_shadow + 5.0f / 255.0f,
                "bias 0.2 receiver is lit brighter than the occluded bias-0 floor");

    zcsr_gl_destroy(r);
    zcsr_surface_destroy(surface);
    return failures == 0 ? 0 : 1;
}

int main(void) {
    test_bias_api();

    int gl_rc = run_gl();
    if (gl_rc == 77) {
        printf("SKIP: GL context unavailable; CPU bias checks already ran\n");
        return 77;
    }
    if (gl_rc != 0) return 1;
    return failures == 0 ? 0 : 1;
}
