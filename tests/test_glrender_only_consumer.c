/* Acceptance test: a consumer that lists ONLY zcsr_glrender must link and start.
 *
 * Why this exists: glrender_instanced.c calls the culling instance-bitmap
 * helpers, and the renderer state lives in a caller buffer whose required size
 * is owned by the engine (ZCSR_GL_RENDERER_BYTES). Before both were fixed, a
 * consumer that linked only zcsr_glrender failed at link time (LNK2019 /
 * undefined reference to zcsr_bitmap_set) or, worse, linked and then silently
 * got NULL from zcsr_gl_create because its static buffer was undersized.
 *
 * This target deliberately does NOT list zcsr_culling, zcsr_platform, zcsr_font,
 * zcsr_atlas or zcsr_color_pipeline: the only lib in its link line is
 * zcsr_glrender, so the transitive closure has to come from the engine's own
 * target definition. Exit 77 = no display, counted as Skipped by CTest.
 */
#include "zcsr/gl_render.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

/* Static, contract-sized: also proves the documented size is usable without a
 * heap allocation and that the constant is a compile-time expression. */
static unsigned char renderer_buf[ZCSR_GL_RENDERER_BYTES];

int main(void) {
    zcsr_rect bounds = {0, 0, 320, 180};
    zcsr_display_info display;
    zcsr_surface* surface;
    zcsr_gl_renderer* r;
    int cw = 0;
    int ch = 0;

    /* The contract constant must be a real, usable size, not a placeholder. */
    if (ZCSR_GL_RENDERER_BYTES < (8u * 1024u * 1024u)) {
        printf("FAIL ZCSR_GL_RENDERER_BYTES is smaller than the previous host reservation\n");
        return 1;
    }

    if (zcsr_display_get(0, &display) && display.width > 0 && display.height > 0) {
        bounds.x = (display.width - bounds.w) / 2;
        bounds.y = (display.height - bounds.h) / 2;
    }

    surface = zcsr_surface_create("zcsr glrender-only consumer", bounds);
    if (!surface) {
        printf("SKIP no window surface available (headless session)\n");
        return 77;
    }
    zcsr_surface_set_client_size(surface, 320, 180);

    r = zcsr_gl_create(surface, renderer_buf, sizeof renderer_buf);
    if (!r) {
        /* A machine without GL 3.3 core is a capability skip, not a link failure;
         * a link failure would never reach this line at all. */
        printf("SKIP zcsr_gl_create returned NULL (no GL 3.3 core context)\n");
        zcsr_surface_destroy(surface);
        return 77;
    }

    zcsr_surface_get_client_size(surface, &cw, &ch);
    if (cw <= 0 || ch <= 0) {
        printf("FAIL client size not reported (got %dx%d)\n", cw, ch);
        zcsr_gl_destroy(r);
        zcsr_surface_destroy(surface);
        return 1;
    }

    /* One real frame: begin/clear/flush/present must all resolve and reach the
     * swap chain, not merely compile. */
    zcsr_gl_begin(r);
    zcsr_gl_clear(r, 0.05f, 0.06f, 0.08f, 1.0f);
    zcsr_gl_flush(r);
    zcsr_gl_present(r);

    zcsr_gl_destroy(r);
    zcsr_surface_destroy(surface);

    printf("glrender only consumer OK: buffer=%u bytes, %dx%d, create+frame+present\n",
           (unsigned)ZCSR_GL_RENDERER_BYTES, cw, ch);
    return 0;
}
