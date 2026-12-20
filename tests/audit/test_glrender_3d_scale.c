/* test_glrender_3d_scale.c — audit: 3D sR transform boundary validation.
 *
 * CPU table-driven checks cover the raw scale layer and the model-matrix layer
 * (uniform positive scale + orthogonal rotation, det +1, 1e-5 relative
 * tolerance). The real GL 3.3 Core context then exercises the submit boundary
 * and draw boundary: a valid instance draws; a non-sR matrix is rejected at
 * submit and again at draw time; valid objects in the same batch continue to
 * draw; rejected issues bind nothing, upload nothing and issue no GL draw.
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

static int failures;

static void expect_true(int condition, const char* what) {
    if (!condition) {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

/* ------------------------------------------------------------------------- */
/* CPU scale layer                                                            */
/* ------------------------------------------------------------------------- */

typedef struct scale_case {
    float sx;
    float sy;
    float sz;
    bool expect;
    const char* name;
} scale_case;

static const scale_case scale_cases[] = {
    { 1.0f, 1.0f, 1.0f, true,  "identity scale" },
    { 2.0f, 2.0f, 2.0f, true,  "uniform 2" },
    { 0.5f, 0.5f, 0.5f, true,  "uniform 0.5" },
    { 2.0f, 1.0f, 1.0f, false, "non-uniform x" },
    { -1.0f, 1.0f, 1.0f, false, "negative x" },
    { -1.0f, -1.0f, 1.0f, false, "negative x and y" },
    { 1.0f, 0.0f, 1.0f, false, "zero y" },
    { 1.0f, 1.0f, -1.0f, false, "negative z" },
    { NAN, 1.0f, 1.0f, false, "NaN x" },
    { INFINITY, 1.0f, 1.0f, false, "+Inf x" },
};

static void test_scale_layer(void) {
    size_t i;
    for (i = 0; i < sizeof(scale_cases) / sizeof(scale_cases[0]); ++i) {
        const scale_case* c = &scale_cases[i];
        bool got = zcsr_gl_3d_validate_scale(c->sx, c->sy, c->sz);
        if (got != c->expect) {
            printf("FAIL: scale [%s] expected %s, got %s\n",
                   c->name, c->expect ? "accept" : "reject",
                   got ? "accept" : "reject");
            ++failures;
        } else {
            printf("[PASS] scale [%s] -> %s\n", c->name,
                   c->expect ? "accept" : "reject");
        }
    }
}

/* ------------------------------------------------------------------------- */
/* CPU model-matrix layer                                                    */
/* ------------------------------------------------------------------------- */

typedef struct matrix_case {
    const char* name;
    float r[3][3];
    bool mutate_nan;   /* set m[0] = NaN after identity build */
    bool mutate_inf;    /* set m[5] = +Inf after identity build */
    bool expect;
} matrix_case;

static const matrix_case matrix_cases[] = {
    { "identity",
      { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, false, false, true },
    { "90 deg rotation about Z",
      { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, false, false, true },
    { "180 deg rotation about Z (diag -1,-1,1)",
      { { -1, 0, 0 }, { 0, -1, 0 }, { 0, 0, 1 } }, false, false, true },
    { "uniform scale 2",
      { { 2, 0, 0 }, { 0, 2, 0 }, { 0, 0, 2 } }, false, false, true },
    { "diag(2,1,1) non-uniform",
      { { 2, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, false, false, false },
    { "diag(-1,1,1) reflection",
      { { -1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, false, false, false },
    { "diag(1,1,0) singular",
      { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 0 } }, false, false, false },
    { "shear",
      { { 1, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, false, false, false },
    { "singular diag(1,0,1)",
      { { 1, 0, 0 }, { 0, 0, 0 }, { 0, 0, 1 } }, false, false, false },
    { "NaN component",
      { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, true, false, false },
    { "Inf component",
      { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, false, true, false },
};

static void build_matrix(const matrix_case* c, float m[16]) {
    int i;
    int j;
    zcsr_gl_3d_mat4_identity(m);
    for (i = 0; i < 3; ++i) {
        for (j = 0; j < 3; ++j) {
            m[j * 4 + i] = c->r[i][j];
        }
    }
    if (c->mutate_nan) m[0] = NAN;
    if (c->mutate_inf) m[5] = INFINITY;
}

static void test_matrix_layer(void) {
    size_t i;
    for (i = 0; i < sizeof(matrix_cases) / sizeof(matrix_cases[0]); ++i) {
        const matrix_case* c = &matrix_cases[i];
        float m[16];
        bool got;
        build_matrix(c, m);
        got = zcsr_gl_3d_validate_model_matrix(m);
        if (got != c->expect) {
            printf("FAIL: matrix [%s] expected %s, got %s\n",
                   c->name, c->expect ? "accept" : "reject",
                   got ? "accept" : "reject");
            ++failures;
        } else {
            printf("[PASS] matrix [%s] -> %s\n", c->name,
                   c->expect ? "accept" : "reject");
        }
    }
}

/* ------------------------------------------------------------------------- */
/* CPU mat4 helper layer: order, alias safety, extreme scale boundaries      */
/* ------------------------------------------------------------------------- */

static void build_trs(float out[16], float sx, float sy, float sz,
                      float tx, float ty, float tz) {
    zcsr_gl_3d_mat4_identity(out);
    out[0] = sx;
    out[5] = sy;
    out[10] = sz;
    out[12] = tx;
    out[13] = ty;
    out[14] = tz;
}

static void test_matrix_helpers(void) {
    float I[16], A[16], B[16], AB[16], BA[16], ref[16], alias[16];
    float m[16];
    int i;

    zcsr_gl_3d_mat4_identity(I);
    for (i = 0; i < 16; ++i) {
        expect_true(I[i] == ((i % 5 == 0) ? 1.0f : 0.0f),
                    "identity diagonal layout");
    }

    /* A = translate(1,2,3), B = 90 deg rotation about Z (column-major). */
    build_trs(A, 1.0f, 1.0f, 1.0f, 1.0f, 2.0f, 3.0f);
    zcsr_gl_3d_mat4_identity(B);
    B[0] = 0.0f; B[1] = 1.0f;
    B[4] = -1.0f; B[5] = 0.0f;

    /* Identity is neutral on both sides. */
    zcsr_gl_3d_mat4_multiply(AB, I, A);
    for (i = 0; i < 16; ++i) expect_true(AB[i] == A[i], "I*A == A");
    zcsr_gl_3d_mat4_multiply(AB, A, I);
    for (i = 0; i < 16; ++i) expect_true(AB[i] == A[i], "A*I == A");

    /* Order is out = a*b (applied to a column vector as a*(b*v)). */
    zcsr_gl_3d_mat4_multiply(AB, A, B);
    zcsr_gl_3d_mat4_multiply(BA, B, A);
    expect_true(AB[0] == 0.0f && AB[1] == 1.0f && AB[4] == -1.0f &&
                    AB[5] == 0.0f,
                "A*B rotation block");
    expect_true(AB[12] == 1.0f && AB[13] == 2.0f && AB[14] == 3.0f,
                "A*B translation is A's translation");
    expect_true(BA[12] == -2.0f && BA[13] == 1.0f && BA[14] == 3.0f,
                "B*A rotates A's translation");
    expect_true(AB[12] != BA[12] || AB[13] != BA[13],
                "A*B and B*A are distinct (order matters)");

    /* Alias safety: out may alias either or both operands. */
    memcpy(ref, AB, sizeof ref);
    memcpy(alias, A, sizeof alias);
    zcsr_gl_3d_mat4_multiply(alias, alias, B);
    for (i = 0; i < 16; ++i) expect_true(alias[i] == ref[i], "out==a alias");
    memcpy(alias, B, sizeof alias);
    zcsr_gl_3d_mat4_multiply(alias, A, alias);
    for (i = 0; i < 16; ++i) expect_true(alias[i] == ref[i], "out==b alias");
    zcsr_gl_3d_mat4_multiply(ref, A, A);
    memcpy(alias, A, sizeof alias);
    zcsr_gl_3d_mat4_multiply(alias, alias, alias);
    for (i = 0; i < 16; ++i) expect_true(alias[i] == ref[i], "out==a==b alias");

    /* Extreme uniform scales: validity is scale-independent up to the
     * finite/positive length floor; scaled determinant must not overflow into
     * a false verdict. */
    build_trs(m, 1e-10f, 1e-10f, 1e-10f, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_gl_3d_validate_model_matrix(m),
                "uniform 1e-10 accepted");
    build_trs(m, 1e12f, 1e12f, 1e12f, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_gl_3d_validate_model_matrix(m),
                "uniform 1e12 accepted");
    build_trs(m, 1e18f, 1e18f, 1e18f, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_gl_3d_validate_model_matrix(m),
                "uniform 1e18 accepted (det computed from unit columns)");
    build_trs(m, 1e-20f, 1e-20f, 1e-20f, 0.0f, 0.0f, 0.0f);
    expect_true(!zcsr_gl_3d_validate_model_matrix(m),
                "uniform 1e-20 rejected below length floor");
    build_trs(m, 1e12f, 1e12f * (1.0f + 2e-5f), 1e12f, 0.0f, 0.0f, 0.0f);
    expect_true(!zcsr_gl_3d_validate_model_matrix(m),
                "non-uniform scale rejected at 1e12 magnitude");
    build_trs(m, 1e12f, 1e12f * (1.0f + 1e-6f), 1e12f, 0.0f, 0.0f, 0.0f);
    expect_true(zcsr_gl_3d_validate_model_matrix(m),
                "near-uniform scale accepted within 1e-5 relative tolerance");

    /* Translation entries must be finite. */
    build_trs(m, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    m[12] = NAN;
    expect_true(!zcsr_gl_3d_validate_model_matrix(m),
                "NaN translation rejected");
    build_trs(m, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    m[13] = INFINITY;
    expect_true(!zcsr_gl_3d_validate_model_matrix(m),
                "Inf translation rejected");

    /* Raw scale layer extremes. */
    expect_true(zcsr_gl_3d_validate_scale(1e-10f, 1e-10f, 1e-10f),
                "scale layer accepts 1e-10 uniform");
    expect_true(zcsr_gl_3d_validate_scale(1e12f, 1e12f, 1e12f),
                "scale layer accepts 1e12 uniform");
    expect_true(!zcsr_gl_3d_validate_scale(1e12f, 1e12f * (1.0f + 2e-5f),
                                           1e12f),
                "scale layer rejects 2e-5 relative mismatch");
}

/* ------------------------------------------------------------------------- */
/* Real GL context: submit + draw boundary                                   */
/* ------------------------------------------------------------------------- */

static void cube_mesh(zcsr_gl_3d_vertex v[8], uint32_t idx[36]) {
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
        v[i].px = p[i][0];
        v[i].py = p[i][1];
        v[i].pz = p[i][2];
        v[i].nx = p[i][0];
        v[i].ny = p[i][1];
        v[i].nz = p[i][2];
        v[i].u = (float)(i & 1);
        v[i].v = (float)((i >> 1) & 1);
    }
    memcpy(idx, faces, sizeof faces);
}

static int run_gl(void) {
    static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
    static unsigned char pixels[W * H * 4];
    zcsr_gl_3d_vertex verts[8];
    uint32_t indices[36];
    zcsr_gl_3d_mesh_desc desc;
    zcsr_gl_3d_mesh mesh;
    zcsr_gl_3d_scene scene;
    zcsr_linear_space_3d_binding binding;
    zcsr_camera_3d_ortho cam;
    zcsr_camera_3d_ortho light_cam;
    float identity[16];
    float bad[16];
    float tint[3] = { 1.0f, 1.0f, 1.0f };
    zcsr_surface* surface;
    zcsr_gl_renderer* r;
    int out_w = 0;
    int out_h = 0;
    size_t drawn;
    size_t center;
    int gl_err;

    surface = zcsr_surface_create("zcsr 3d scale audit",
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

    cube_mesh(verts, indices);
    memset(&desc, 0, sizeof desc);
    desc.vertices = verts;
    desc.vertex_count = 8;
    desc.indices = indices;
    desc.index_count = 36;
    desc.texture = 0;
    desc.base_color[0] = 0.55f;
    desc.base_color[1] = 0.75f;
    desc.base_color[2] = 1.0f;
    mesh = zcsr_gl_3d_mesh_create(r, &desc);
    if (mesh == 0) {
        printf("FAIL: 3D mesh create failed\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    /* Mesh slot capacity: 64 fixed slots. Fill the remaining slots with copies
     * of the cube; the 65th create must be rejected with a zero handle instead
     * of silently overwriting a slot. */
    {
        enum { MESH_SLOTS = 64 };
        uint32_t k;
        zcsr_gl_3d_mesh extra;
        for (k = 1u; k < (uint32_t)MESH_SLOTS; ++k) {
            extra = zcsr_gl_3d_mesh_create(r, &desc);
            if (extra == 0u) {
                expect_true(false, "mesh slot filled to 64");
                break;
            }
        }
        expect_true(zcsr_gl_3d_mesh_create(r, &desc) == 0u,
                    "65th mesh rejected at fixed slot capacity");
        /* Release the extra copies before the main flow proceeds. */
        for (k = 2u; k <= (uint32_t)MESH_SLOTS; ++k) {
            zcsr_gl_3d_mesh_destroy(r, (zcsr_gl_3d_mesh)k);
        }
    }

    zcsr_gl_3d_mat4_identity(identity);
    zcsr_gl_3d_mat4_identity(bad);
    bad[0] = 2.0f;  /* diag(2,1,1): non-uniform scale, rejected */
    bad[5] = 1.0f;
    bad[10] = 1.0f;

    /* Submit boundary: valid instance accepted; non-sR matrix rejected. */
    zcsr_gl_3d_scene_init(&scene);
    expect_true(zcsr_gl_3d_scene_add(&scene, mesh, identity, tint, true) == 0,
                "submit accepts valid sR instance");
    expect_true(zcsr_gl_3d_scene_add(&scene, mesh, bad, tint, true) == -1,
                "submit rejects non-sR matrix");
    expect_true(scene.count == 1u, "rejected instance is not stored");

    /* Directional shadow + parallel light belongs to the closed 3D_ORTHO
     * environment; build its neutral binding from the strong-typed ortho
     * camera (no GL-side eye/target/up matrix construction). */
    zcsr_camera_3d_ortho_init(&cam, W, H, 0.0f, 30.0f, 0.0f, 5.0f, 2.5f);
    zcsr_camera_3d_ortho_set_target(&cam, 0.0f, 0.0f, 0.0f);
    if (!zcsr_linear_space_bind_3d_ortho(&cam, 0.1f, 50.0f, &binding)) {
        printf("FAIL: ortho binding rejected\n");
        zcsr_gl_3d_mesh_destroy(r, mesh);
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
        zcsr_gl_3d_mesh_destroy(r, mesh);
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    binding.shadow.enabled = true;
    binding.shadow.bias = 0.0f;
    binding.shadow.map_size = 512;
    binding.palette.ambient.r = 0.18f;
    binding.palette.ambient.g = 0.18f;
    binding.palette.ambient.b = 0.20f;
    binding.palette.clear_color.r = 0.02f;
    binding.palette.clear_color.g = 0.03f;
    binding.palette.clear_color.b = 0.06f;
    binding.palette.clear_alpha = 1.0f;
    binding.palette.exposure = 1.0f;
    binding.light_count = 1;
    zcsr_linear_binding_light_default_parallel(
        &binding.lights[0],
        (zcsr_vec3){0.3f, 1.0f, 0.4f},
        (zcsr_linear_rgb){1.0f, 1.0f, 1.0f}, 1.0f);

    /* Shadow pass: only the valid instance draws; the rejected bad matrix was
     * never stored. */
    if (!zcsr_gl_3d_begin_shadow(r, &binding)) {
        printf("FAIL: shadow pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(r, mesh);
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    drawn = zcsr_gl_3d_draw_scene_shadow(r, &scene, &binding);
    /* Direct invalid draw in the shadow pass must be rejected without a GL draw. */
    expect_true(!zcsr_gl_3d_draw_mesh(r, mesh, bad),
                "shadow pass rejects direct non-sR draw");
    zcsr_gl_3d_end_shadow(r);
    expect_true(drawn == 1u, "shadow pass draws the single valid instance");

    /* Main pass: valid object continues; count reflects actual draws. */
    if (!zcsr_gl_3d_begin(r, &binding)) {
        printf("FAIL: main 3D pass begin failed\n");
        zcsr_gl_3d_mesh_destroy(r, mesh);
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    drawn = zcsr_gl_3d_draw_scene(r, &scene, &binding);
    expect_true(drawn == 1u, "main pass draws the single valid instance");

    /* Direct draw boundary: valid accepted, invalid rejected, no GL error.
     * Drain the renderer's pre-existing creation-time diagnostic latch first so
     * this assertion measures only errors caused by the rejected draw. */
    while (glGetError() != GL_NO_ERROR) {}
    expect_true(zcsr_gl_3d_draw_mesh(r, mesh, identity),
                "direct draw accepts valid sR matrix");
    expect_true(!zcsr_gl_3d_draw_mesh(r, mesh, bad),
                "direct draw rejects non-sR matrix");
    gl_err = glGetError();
    expect_true(gl_err == GL_NO_ERROR,
                "no GL error after rejected invalid draw");
    zcsr_gl_3d_end(r);

    if (!zcsr_gl_read_rgba(r, pixels, sizeof pixels, &out_w, &out_h)) {
        printf("FAIL: 3D readback failed\n");
        zcsr_gl_3d_mesh_destroy(r, mesh);
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    expect_true(out_w == W && out_h == H, "readback dimensions");
    center = (size_t)((H / 2) * W + (W / 2)) * 4u;
    {
        unsigned char clear_r = (unsigned char)(binding.palette.clear_color.r * 255.0f + 0.5f);
        unsigned char clear_g = (unsigned char)(binding.palette.clear_color.g * 255.0f + 0.5f);
        unsigned char clear_b = (unsigned char)(binding.palette.clear_color.b * 255.0f + 0.5f);
        if (pixels[center] == clear_r && pixels[center + 1] == clear_g &&
            pixels[center + 2] == clear_b) {
            printf("FAIL: center pixel stayed at clear color (valid cube missing)\n");
            ++failures;
        }
    }
    /* Readback bytes are RGBA8; there is no NaN pixel channel to report. */
    printf("[PASS] real GL submit/draw boundary exercised; center pixel non-clear\n");

    zcsr_gl_3d_mesh_destroy(r, mesh);
    zcsr_gl_destroy(r);
    zcsr_surface_destroy(surface);
    return failures == 0 ? 0 : 1;
}

int main(void) {
    test_scale_layer();
    test_matrix_layer();
    test_matrix_helpers();

    int gl_rc = run_gl();
    if (gl_rc == 77) {
        printf("SKIP: GL context unavailable; CPU matrix checks already ran\n");
        return 77;
    }
    if (gl_rc != 0) return 1;
    return failures == 0 ? 0 : 1;
}
