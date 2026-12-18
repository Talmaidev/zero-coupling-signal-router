/* tests/audit/test_gl_l2d_geo_readback.c — real GL 3.3 Core readback audit for
 * the Light2D G-buffer geometry submission path.
 *
 * Drives the production submission boundary
 * (zcsr_gl_l2d_geo_begin_2d / begin_2_5d / geo_face / tex_face / nmap_face /
 * geo_end) into a real renderer-owned four-attachment G-buffer, then reads the
 * albedo attachment back with glReadPixels (GL_RGBA/GL_FLOAT from the RGBA16F
 * G0) and compares the rasterized face pixel landing box against the CPU
 * camera projection (zcsr_camera_2d_world_to_px / zcsr_camera_2_5d_world_to_px).
 * Each production step and each raw readback call is surrounded by a glGetError
 * drain so the exact step that queues a GL error is attributable.
 *
 * Coverage matrix:
 *   2D     : center, near right/bottom boundary, non-integer world coords,
 *            three ppu scales (96 / 48 / 16).
 *   2.5D   : pitch 20 (ground + elevated), 45, 89.9, 89.999, 89.9999, and 90
 *            degrees; off-center positions; the 90 deg case verifies k = 0 and
 *            that the elevated projection matches the ground map.
 *
 * All submission goes through the public geo API only (geo_face / tex_face /
 * nmap_face on the matching 2D or 2.5D begin entry); the test does not depend
 * on any shader source, program layout or uniform name. Flat, textured and
 * normal-mapped faces are each submitted on both the 2D and 2.5D paths and
 * their rasterized landing boxes are compared against the CPU camera projection.
 *
 * Pixel comparison: the continuous CPU corner coordinates are compared against
 * the observed rasterized bbox edges with a +-2 px tolerance (pixel-center /
 * rasterization edge slack). An empty readback (all clear) is a hard FAIL;
 * there is no silent pass.
 *
 * Exit codes: 0 = all cases matched; 1 = pixel mismatch / empty draw;
 *   77 = no usable GL surface/context (CTest reports Skipped; never a silent
 *   success).
 */
#include "zcsr/gl_render.h"
#include "zcsr/gl_render_l2d_geo.h"
#include "zcsr/gl_render_light2d_ext.h"
#include "zcsr/camera_2d.h"
#include "zcsr/camera_2_5d.h"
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

#define RB_W 320
#define RB_H 240
#define RB_TOL_PX 2.0f

typedef enum { RB_KIND_2D, RB_KIND_25D } rb_kind;

typedef struct {
    rb_kind kind;
    const char* name;
    float ppu;
    float center_x;
    float center_y;
    float pitch_deg;   /* 2.5D only */
    float wx;          /* face center world x */
    float wy;          /* face center world y */
    float wz;          /* face plane height */
    float hx;          /* face half extent, world x */
    float hy;          /* face half extent, world y */
} rb_case;

static const rb_case rb_cases[] = {
    /* ---- 2D similarity camera, center / boundary / non-integer / zoom ---- */
    { RB_KIND_2D, "2d center ppu96", 96.0f, 0.0f, 0.0f, 0.0f,
      0.0f, 0.0f, 0.0f, 0.12f, 0.12f },
    { RB_KIND_2D, "2d boundary ppu96", 96.0f, 0.0f, 0.0f, 0.0f,
      1.30f, 1.00f, 0.0f, 0.08f, 0.08f },
    { RB_KIND_2D, "2d non-integer ppu48", 48.0f, 0.0f, 0.0f, 0.0f,
      0.37f, -0.81f, 0.0f, 0.15f, 0.15f },
    { RB_KIND_2D, "2d low-zoom ppu16", 16.0f, 0.0f, 0.0f, 0.0f,
      -2.0f, 1.5f, 0.0f, 0.60f, 0.60f },

    /* ---- 2.5D height-shear camera, ground / elevated / steep / top-down ---- */
    { RB_KIND_25D, "2.5d pitch20 ground", 96.0f, 0.0f, 0.0f, 20.0f,
      -0.20f, 0.15f, 0.0f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch20 elevated", 96.0f, 0.0f, 0.0f, 20.0f,
      0.0f, 0.05f, 0.15f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch45 elevated", 96.0f, 0.0f, 0.0f, 45.0f,
      0.20f, -0.10f, 0.25f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch89.9 elevated", 96.0f, 0.0f, 0.0f, 89.9f,
      -0.15f, 0.10f, 0.30f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch89.999 elevated", 96.0f, 0.0f, 0.0f, 89.999f,
      -0.10f, 0.12f, 0.30f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch89.9999 elevated", 96.0f, 0.0f, 0.0f, 89.9999f,
      0.12f, -0.08f, 0.30f, 0.12f, 0.12f },
    { RB_KIND_25D, "2.5d pitch90 k0", 96.0f, 0.0f, 0.0f, 90.0f,
      0.10f, -0.10f, 0.30f, 0.12f, 0.12f },
};

typedef struct {
    int min_x, max_x, min_y, max_y;
    int count;
} rb_box;

static int failures;

static void record_fail(const char* name, const char* what) {
    printf("FAIL: [%s] %s\n", name, what);
    ++failures;
}

/* Drain the GL error queue and return the first pending error (0 = clean).
 * The name/step pair distinguishes a test raw GL call from the production API
 * call that follows; a pending error reported right after a production step is
 * recorded against that production boundary. */
static GLenum rb_drain(const char* name, const char* step) {
    GLenum first = GL_NO_ERROR;
    GLenum e;
    while ((e = glGetError()) != GL_NO_ERROR) {
        if (first == GL_NO_ERROR) first = e;
    }
    if (first != GL_NO_ERROR) {
        printf("[GL-DRAIN] %s %s -> GL error 0x%04x\n", name, step,
               (unsigned)first);
    }
    return first;
}

/* Fail-closed production-step drain: any non-zero GL error queued by a
 * production API boundary is a hard FAIL (record_fail + failure count), not a
 * printed warning. Test-owned raw GL setup (readback) keeps rb_drain. */
static void rb_drain_prod(const char* name, const char* step) {
    GLenum err = rb_drain(name, step);
    if (err != GL_NO_ERROR) {
        char what[96];
        (void)snprintf(what, sizeof what, "GL error 0x%04x after %s",
                       (unsigned)err, step);
        record_fail(name, what);
    }
}

/* Face pixel test on the linear G0 readback: the face albedo R is ~1.0, the
 * cleared G0 is zero. A 0.15 linear threshold separates face pixels from air. */
static int rb_is_face(const float* px) {
    return px[0] > 0.15f;
}

/* Scan the float readback buffer (GL rows are bottom-up) into a y-down bbox. */
static void rb_scan(const float* pixels, rb_box* out) {
    int row, col;
    out->min_x = RB_W;
    out->max_x = -1;
    out->min_y = RB_H;
    out->max_y = -1;
    out->count = 0;
    for (row = 0; row < RB_H; ++row) {
        int y_down = RB_H - 1 - row;
        for (col = 0; col < RB_W; ++col) {
            const float* px = &pixels[(row * RB_W + col) * 4];
            if (rb_is_face(px)) {
                ++out->count;
                if (col < out->min_x) out->min_x = col;
                if (col > out->max_x) out->max_x = col;
                if (y_down < out->min_y) out->min_y = y_down;
                if (y_down > out->max_y) out->max_y = y_down;
            }
        }
    }
}

/* Read G0 (RGBA16F albedo) back as GL_FLOAT. Half-float attachments read most
 * reliably with a float type; ReadBuffer explicitly selects attachment 0 and
 * PACK_ALIGNMENT is forced to 1. Drains run before the setup, before the read,
 * and after the read so the exact step that queues an error is attributable.
 * Returns the post-readback drained error (0 = clean). */
static GLenum rb_readback(float* pixels, const char* tag) {
    GLenum post;
    rb_drain(tag, "pre-read");
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    rb_drain(tag, "raw-setup");
    glReadPixels(0, 0, RB_W, RB_H, GL_RGBA, GL_FLOAT, pixels);
    post = rb_drain(tag, "glReadPixels");
    return post;
}

/* Build the case camera and project its four corners to continuous screen
 * pixels (y-down). Shared by the flat and textured/nmap coverage paths so the
 * CPU reference is computed in exactly one place. Only public camera APIs are
 * used. */
static bool rb_project_case(const rb_case* c,
                            zcsr_camera_2d* cam2d, zcsr_camera_2_5d* cam25,
                            float exp_sx[4], float exp_sy[4],
                            float* exp_min_x, float* exp_max_x,
                            float* exp_min_y, float* exp_max_y) {
    float wx[4], wy[4];
    int i;
    wx[0] = c->wx - c->hx; wx[1] = c->wx + c->hx;
    wx[2] = c->wx + c->hx; wx[3] = c->wx - c->hx;
    wy[0] = c->wy - c->hy; wy[1] = c->wy - c->hy;
    wy[2] = c->wy + c->hy; wy[3] = c->wy + c->hy;

    if (c->kind == RB_KIND_2D) {
        if (!zcsr_camera_2d_init(cam2d, RB_W, RB_H, c->center_x, c->center_y,
                                 c->ppu)) return false;
        for (i = 0; i < 4; ++i) {
            if (!zcsr_camera_2d_world_to_px(cam2d, wx[i], wy[i],
                                            &exp_sx[i], &exp_sy[i])) return false;
        }
    } else {
        if (!zcsr_camera_2_5d_init(cam25, RB_W, RB_H, c->center_x, c->center_y,
                                   c->ppu, 0.0f) ||
            !zcsr_camera_2_5d_set_pitch_deg(cam25, c->pitch_deg)) return false;
        for (i = 0; i < 4; ++i) {
            if (!zcsr_camera_2_5d_world_to_px(cam25, wx[i], wy[i], c->wz,
                                              &exp_sx[i], &exp_sy[i])) return false;
        }
    }
    *exp_min_x = *exp_max_x = exp_sx[0];
    *exp_min_y = *exp_max_y = exp_sy[0];
    for (i = 1; i < 4; ++i) {
        if (exp_sx[i] < *exp_min_x) *exp_min_x = exp_sx[i];
        if (exp_sx[i] > *exp_max_x) *exp_max_x = exp_sx[i];
        if (exp_sy[i] < *exp_min_y) *exp_min_y = exp_sy[i];
        if (exp_sy[i] > *exp_max_y) *exp_max_y = exp_sy[i];
    }
    return true;
}

/* Run one camera case: CPU-project the face corners, submit through the
 * production geo path, read back the G-buffer, and compare landing boxes. */
static int rb_run_case(zcsr_gl_renderer* r, zcsr_gl_l2d_target target,
                       const rb_case* c, float* pixels) {
    float corners[12];
    float wx[4], wy[4];
    float albedo[4] = { 1.0f, 0.25f, 0.25f, 1.0f };
    float normal[3] = { 0.0f, 0.0f, 1.0f };
    float emissive[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float exp_sx[4], exp_sy[4];
    float exp_min_x, exp_max_x, exp_min_y, exp_max_y;
    zcsr_camera_2d cam2d;
    zcsr_camera_2_5d cam25;
    rb_box obs;
    int i;
    bool geo_ok;
    GLenum err;

    wx[0] = c->wx - c->hx; wx[1] = c->wx + c->hx;
    wx[2] = c->wx + c->hx; wx[3] = c->wx - c->hx;
    wy[0] = c->wy - c->hy; wy[1] = c->wy - c->hy;
    wy[2] = c->wy + c->hy; wy[3] = c->wy + c->hy;

    if (!rb_project_case(c, &cam2d, &cam25, exp_sx, exp_sy,
                         &exp_min_x, &exp_max_x, &exp_min_y, &exp_max_y)) {
        record_fail(c->name, "camera/world_to_px rejected");
        return 1;
    }

    /* 90 deg top-down: k must be 0 and the elevated projection must match
     * the ground plane projection exactly. */
    if (c->kind == RB_KIND_25D && c->pitch_deg >= 90.0f) {
        float gx, gy;
        if (cam25.height_shear != 0.0f) {
            record_fail(c->name, "90 deg pitch did not store k = 0");
        }
        zcsr_camera_2_5d_world_to_px(&cam25, c->wx, c->wy, 0.0f, &gx, &gy);
        if (fabsf(gx - (exp_sx[0] + exp_sx[2]) * 0.5f) > 1.0f ||
            fabsf(gy - (exp_sy[0] + exp_sy[2]) * 0.5f) > 1.0f) {
            record_fail(c->name, "k=0 projection differs from ground map");
        }
    }

    for (i = 0; i < 4; ++i) {
        corners[i * 3 + 0] = wx[i];
        corners[i * 3 + 1] = wy[i];
        corners[i * 3 + 2] = c->wz;
    }

    /* Clear the G-buffer for this case, then submit through the geo boundary. */
    if (!zcsr_gl_l2d_gbuffer_begin(r, target, RB_W, RB_H)) {
        record_fail(c->name, "gbuffer_begin failed");
        return 1;
    }
    rb_drain_prod(c->name, "gbuffer_begin");
    if (c->kind == RB_KIND_2D) {
        geo_ok = zcsr_gl_l2d_geo_begin_2d(r, &cam2d);
    } else {
        geo_ok = zcsr_gl_l2d_geo_begin_2_5d(r, &cam25);
    }
    rb_drain_prod(c->name, "geo_begin");
    if (!geo_ok) {
        record_fail(c->name, "geo_begin rejected a valid bound G-buffer");
        return 1;
    }
    if (!zcsr_gl_l2d_geo_face(r, corners, albedo, normal, emissive)) {
        record_fail(c->name, "geo_face rejected");
        zcsr_gl_l2d_geo_end(r);
        return 1;
    }
    rb_drain_prod(c->name, "geo_face");
    zcsr_gl_l2d_geo_end(r);
    rb_drain_prod(c->name, "geo_end");

    /* Real readback from the bound G-buffer albedo attachment. */
    err = rb_readback(pixels, c->name);
    if (err != GL_NO_ERROR) {
        printf("FAIL: [%s] gl error 0x%04x after readback\n", c->name,
               (unsigned)err);
        ++failures;
    }
    rb_scan(pixels, &obs);

    /* Empty draw is a hard FAIL, not a silent pass. */
    if (obs.count == 0) {
        record_fail(c->name, "readback empty: no face pixel drawn");
        return 1;
    }

    {
        float area_exp = (2.0f * c->hx * c->ppu) * (2.0f * c->hy * c->ppu);
        float min_count = area_exp * 0.45f;
        if (obs.count < (int)min_count) {
            printf("FAIL: [%s] only %d face pixels (expected ~%.0f)\n",
                   c->name, obs.count, area_exp);
            ++failures;
        }
    }

    /* Edge comparison against the continuous CPU landing box. */
    {
        float e_min_x = fabsf((float)obs.min_x - exp_min_x);
        float e_max_x = fabsf((float)obs.max_x - exp_max_x);
        float e_min_y = fabsf((float)obs.min_y - exp_min_y);
        float e_max_y = fabsf((float)obs.max_y - exp_max_y);
        int cx = (int)floorf((exp_min_x + exp_max_x) * 0.5f + 0.5f);
        int cy = (int)floorf((exp_min_y + exp_max_y) * 0.5f + 0.5f);

        printf("[CASE] %s\n", c->name);
        printf("  CPU expect corners: "
               "(%.1f,%.1f) (%.1f,%.1f) (%.1f,%.1f) (%.1f,%.1f)\n",
               exp_sx[0], exp_sy[0], exp_sx[1], exp_sy[1],
               exp_sx[2], exp_sy[2], exp_sx[3], exp_sy[3]);
        printf("  CPU expect bbox x[%.1f, %.1f] y[%.1f, %.1f]\n",
               exp_min_x, exp_max_x, exp_min_y, exp_max_y);
        printf("  GPU observed bbox x[%d, %d] y[%d, %d] count=%d\n",
               obs.min_x, obs.max_x, obs.min_y, obs.max_y, obs.count);
        printf("  edge err px: min_x=%.2f max_x=%.2f min_y=%.2f max_y=%.2f\n",
               e_min_x, e_max_x, e_min_y, e_max_y);

        if (e_min_x > RB_TOL_PX || e_max_x > RB_TOL_PX ||
            e_min_y > RB_TOL_PX || e_max_y > RB_TOL_PX) {
            record_fail(c->name, "observed face bbox outside CPU projection tolerance");
        }

        /* The projected face center must land on a covered pixel. */
        if (cx >= 0 && cx < RB_W && cy >= 0 && cy < RB_H) {
            const float* px =
                &pixels[((RB_H - 1 - cy) * RB_W + cx) * 4];
            if (!rb_is_face(px)) {
                printf("FAIL: [%s] projected center (%d,%d) is not face-colored\n",
                       c->name, cx, cy);
                ++failures;
            }
        }
    }
    return 0;
}

/* Submit one textured-class face under the given case, read back the
 * G-buffer and compare the observed bbox against the CPU projection computed
 * by rb_project_case. `use_nmap` selects nmap_face over tex_face. Only the
 * public geo API is used; no shader source, program layout or uniform name is
 * assumed. */
static int rb_submit_textured(zcsr_gl_renderer* r, zcsr_gl_l2d_target target,
                              const rb_case* c, float* pixels,
                              const zcsr_camera_2d* cam2d,
                              const zcsr_camera_2_5d* cam25,
                              const float corners[12],
                              const float exp_min_x, const float exp_max_x,
                              const float exp_min_y, const float exp_max_y,
                              zcsr_gl_texture albedo_tex,
                              zcsr_gl_texture normal_tex,
                              bool use_nmap, const char* sub) {
    static const float uv[8] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
    static const float tint[4] = { 1.0f, 0.25f, 0.25f, 1.0f };
    static const float normal[3] = { 0.0f, 0.0f, 1.0f };
    static const float tangent[3] = { 1.0f, 0.0f, 0.0f };
    static const float emissive[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    rb_box obs;
    bool geo_ok;
    GLenum err;

    if (!zcsr_gl_l2d_gbuffer_begin(r, target, RB_W, RB_H)) {
        record_fail(c->name, "gbuffer_begin failed");
        return 1;
    }
    rb_drain_prod(c->name, "textured gbuffer_begin");
    if (c->kind == RB_KIND_2D) {
        geo_ok = zcsr_gl_l2d_geo_begin_2d(r, cam2d);
    } else {
        geo_ok = zcsr_gl_l2d_geo_begin_2_5d(r, cam25);
    }
    rb_drain_prod(c->name, "textured geo_begin");
    if (!geo_ok) {
        record_fail(c->name, "geo_begin rejected");
        return 1;
    }

    if (use_nmap) {
        if (!zcsr_gl_l2d_geo_nmap_face(r, albedo_tex, normal_tex, corners, uv,
                                       tint, normal, tangent, emissive)) {
            record_fail(c->name, "nmap_face rejected");
        }
    } else {
        if (!zcsr_gl_l2d_geo_tex_face(r, albedo_tex, corners, uv, tint, normal,
                                      emissive)) {
            record_fail(c->name, "tex_face rejected");
        }
    }
    rb_drain_prod(c->name, "textured face");
    zcsr_gl_l2d_geo_end(r);
    rb_drain_prod(c->name, "textured geo_end");

    err = rb_readback(pixels, c->name);
    if (err != GL_NO_ERROR) {
        printf("FAIL: [%s/%s] gl error 0x%04x after readback\n",
               c->name, sub, (unsigned)err);
        ++failures;
    }
    rb_scan(pixels, &obs);
    if (obs.count == 0) {
        record_fail(c->name, "textured readback empty");
        return 1;
    }
    printf("[CASE] %s (%s): GPU bbox x[%d,%d] y[%d,%d] count=%d | "
           "CPU expect x[%.1f,%.1f] y[%.1f,%.1f]\n",
           c->name, sub, obs.min_x, obs.max_x, obs.min_y, obs.max_y, obs.count,
           exp_min_x, exp_max_x, exp_min_y, exp_max_y);
    if (fabsf((float)obs.min_x - exp_min_x) > RB_TOL_PX ||
        fabsf((float)obs.max_x - exp_max_x) > RB_TOL_PX ||
        fabsf((float)obs.min_y - exp_min_y) > RB_TOL_PX ||
        fabsf((float)obs.max_y - exp_max_y) > RB_TOL_PX) {
        record_fail(c->name, "textured bbox outside CPU projection tolerance");
    }
    return 0;
}

/* Exercise tex_face and nmap_face on one case (2D or 2.5D). The camera and the
 * expected landing box come from the shared CPU projection; the textured and
 * nmap programs are verified through the same glReadPixels path as the flat
 * cases. */
static int rb_run_textured_programs(zcsr_gl_renderer* r,
                                    zcsr_gl_l2d_target target,
                                    const rb_case* c,
                                    float* pixels) {
    static const unsigned char white_tex[2 * 2 * 4] = {
        255, 255, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 255
    };
    /* Neutral tangent-space normal map: (128,128,255) -> +Z. */
    static const unsigned char nmap_tex[2 * 2 * 4] = {
        128, 128, 255, 255, 128, 128, 255, 255,
        128, 128, 255, 255, 128, 128, 255, 255
    };
    zcsr_gl_texture albedo_tex = zcsr_gl_texture_create(r, white_tex, 2, 2);
    zcsr_gl_texture normal_tex = zcsr_gl_texture_create(r, nmap_tex, 2, 2);
    float corners[12];
    float wx[4], wy[4];
    float exp_sx[4], exp_sy[4];
    float exp_min_x, exp_max_x, exp_min_y, exp_max_y;
    zcsr_camera_2d cam2d;
    zcsr_camera_2_5d cam25;
    int i;

    if (albedo_tex == 0 || normal_tex == 0) {
        record_fail(c->name, "texture create failed for textured coverage");
        return 1;
    }

    if (!rb_project_case(c, &cam2d, &cam25, exp_sx, exp_sy,
                         &exp_min_x, &exp_max_x, &exp_min_y, &exp_max_y)) {
        record_fail(c->name, "camera init rejected (textured)");
        return 1;
    }

    wx[0] = c->wx - c->hx; wx[1] = c->wx + c->hx;
    wx[2] = c->wx + c->hx; wx[3] = c->wx - c->hx;
    wy[0] = c->wy - c->hy; wy[1] = c->wy - c->hy;
    wy[2] = c->wy + c->hy; wy[3] = c->wy + c->hy;
    for (i = 0; i < 4; ++i) {
        corners[i * 3 + 0] = wx[i];
        corners[i * 3 + 1] = wy[i];
        corners[i * 3 + 2] = c->wz;
    }

    (void)rb_submit_textured(r, target, c, pixels, &cam2d, &cam25, corners,
                             exp_min_x, exp_max_x, exp_min_y, exp_max_y,
                             albedo_tex, normal_tex, false, "tex_face");
    (void)rb_submit_textured(r, target, c, pixels, &cam2d, &cam25, corners,
                             exp_min_x, exp_max_x, exp_min_y, exp_max_y,
                             albedo_tex, normal_tex, true, "nmap_face");

    zcsr_gl_texture_destroy(r, albedo_tex);
    zcsr_gl_texture_destroy(r, normal_tex);
    return 0;
}

int main(void) {
    static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];
    static float pixels[RB_W * RB_H * 4];
    static const zcsr_gl_l2d_format formats[4] = {
        ZCSR_GL_L2D_FORMAT_RGBA16F,
        ZCSR_GL_L2D_FORMAT_RGBA16F,
        ZCSR_GL_L2D_FORMAT_RGBA8,
        ZCSR_GL_L2D_FORMAT_RGBA16F
    };
    zcsr_surface* surface;
    zcsr_gl_renderer* r;
    zcsr_gl_l2d_target target = ZCSR_GL_L2D_TARGET_INVALID;
    zcsr_rect bounds = { 0, 0, RB_W, RB_H };
    int i;

    surface = zcsr_surface_create("zcsr l2d geo readback audit", bounds);
    if (!surface) {
        printf("SKIP: no window surface available (headless session)\n");
        return 77;
    }
#if defined(_WIN32)
    SetWindowPos((HWND)zcsr_surface_native_handle(surface), 0, -10000, -10000,
                 RB_W, RB_H, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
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
    rb_drain_prod("renderer", "create");

    if (!zcsr_gl_l2d_target_create(r, RB_W, RB_H, formats, 4, &target)) {
        printf("FAIL: G-buffer target create rejected the four-attachment contract\n");
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }
    rb_drain_prod("target", "create");

    for (i = 0; i < (int)(sizeof(rb_cases) / sizeof(rb_cases[0])); ++i) {
        (void)rb_run_case(r, target, &rb_cases[i], pixels);
    }

    /* Textured + normal-mapped program coverage on both camera paths:
     * rb_cases[0] is the 2D center case; rb_cases[6] is the 2.5D pitch45
     * elevated case. Each runs tex_face and nmap_face through the same real
     * glReadPixels landing-box comparison as the flat cases. */
    (void)rb_run_textured_programs(r, target, &rb_cases[0], pixels);
    (void)rb_run_textured_programs(r, target, &rb_cases[6], pixels);

    zcsr_gl_l2d_target_destroy(r, target);
    zcsr_gl_destroy(r);
    zcsr_surface_destroy(surface);
    return failures == 0 ? 0 : 1;
}
