#include "zcsr/platform.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int fail_if(int condition) {
    return condition ? 1 : 0;
}

#define CHECK(cond, code) do { if (fail_if(cond)) { \
    printf("test_platform FAIL at line %d: code %d (%s)\n", __LINE__, (code), #cond); \
    return (code); } } while (0)

static void test_dpi_callback(
    zcsr_surface* surface,
    float new_scale,
    void* user
) {
    int* count = (int*)user;
    (void)surface;
    if (isfinite(new_scale) && new_scale > 0.0f && count) {
        ++(*count);
    }
}

static void test_focus_callback(
    zcsr_surface* surface,
    zcsr_focus_event event,
    void* user
) {
    int* count = (int*)user;
    (void)surface;
    if (count && (event == ZCSR_FOCUS_GAINED || event == ZCSR_FOCUS_LOST)) {
        ++(*count);
    }
}

int main(void) {
    int count = zcsr_display_count();
    int i;
    int found_primary = 0;
    unsigned caps = zcsr_platform_capabilities();

    /* Pure size-limit conversion/validation runs without a display or surface,
     * including headless and Android builds. */
    {
        int pw = -1, ph = -1;
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 640, 1.0f, &pw, &ph) != true, 200);
        CHECK(pw != 1024 || ph != 640, 201);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 640, 1.25f, &pw, &ph) != true, 202);
        CHECK(pw != 1280 || ph != 800, 203);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 640, 1.5f, &pw, &ph) != true, 204);
        CHECK(pw != 1536 || ph != 960, 205);

        /* Every invalid DPI value uses 1.0, preserving the requested baseline. */
        {
            const float invalid_dpi[] = { 0.0f, -1.25f, NAN, INFINITY };
            for (i = 0; i < (int)(sizeof(invalid_dpi) / sizeof(invalid_dpi[0])); ++i) {
                CHECK(zcsr_platform_logical_min_size_to_physical(
                          1024, 640, invalid_dpi[i], &pw, &ph) != true, 206);
                CHECK(pw != 1024 || ph != 640, 207);
            }
        }

        /* Zero in either logical dimension clears the whole minimum pair. */
        pw = ph = 77;
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  0, 0, 1.5f, &pw, &ph) != true, 208);
        CHECK(pw != 0 || ph != 0, 209);
        pw = ph = 77;
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  0, 640, 1.5f, &pw, &ph) != true, 210);
        CHECK(pw != 0 || ph != 0, 211);
        pw = ph = 77;
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 0, 1.5f, &pw, &ph) != true, 212);
        CHECK(pw != 0 || ph != 0, 213);

        /* Negative logical dimensions fail closed and preserve both outputs. */
        pw = 123; ph = 456;
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  -1, 640, 1.0f, &pw, &ph) != false, 214);
        CHECK(pw != 123 || ph != 456, 215);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, -1, 1.0f, &pw, &ph) != false, 216);
        CHECK(pw != 123 || ph != 456, 217);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  INT_MAX, INT_MAX, 4.0f, &pw, &ph) != false, 218);
        CHECK(pw != 123 || ph != 456, 219);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 640, 1.0f, NULL, &ph) != false, 220);
        CHECK(zcsr_platform_logical_min_size_to_physical(
                  1024, 640, 1.0f, &pw, NULL) != false, 221);

        /* Physical limits: 0 disables only its own bound/axis; negatives and
         * contradictory positive ranges are rejected. */
        CHECK(zcsr_platform_validate_size_limits(0, 0, 0, 0) != true, 222);
        CHECK(zcsr_platform_validate_size_limits(0, 240, 1280, 720) != true, 223);
        CHECK(zcsr_platform_validate_size_limits(800, 600, 0, 0) != true, 224);
        CHECK(zcsr_platform_validate_size_limits(800, 0, 0, 720) != true, 225);
        CHECK(zcsr_platform_validate_size_limits(-1, 0, 0, 0) != false, 226);
        CHECK(zcsr_platform_validate_size_limits(0, -1, 0, 0) != false, 227);
        CHECK(zcsr_platform_validate_size_limits(0, 0, -1, 0) != false, 228);
        CHECK(zcsr_platform_validate_size_limits(0, 0, 0, -1) != false, 229);
        CHECK(zcsr_platform_validate_size_limits(800, 240, 400, 720) != false, 230);
        CHECK(zcsr_platform_validate_size_limits(320, 800, 1280, 400) != false, 231);
    }

    /* Headless builds have no display backend: nothing to assert against a
     * real window.  The capability word is the authoritative signal. */
    if (caps == 0u) {
        printf("platform: headless backend, no display/input capabilities; skipped\n");
        return 0;
    }

    /* Capability report is truthful for every real window backend. */
    CHECK((caps & ZCSR_PLATFORM_CAP_DISPLAY) == 0u, 100);
    CHECK((caps & ZCSR_PLATFORM_CAP_INPUT) == 0u, 101);
    CHECK((caps & ZCSR_PLATFORM_CAP_FOCUS_EVENTS) == 0u, 102);
    CHECK((caps & ZCSR_PLATFORM_CAP_CONTENT_SIZE) == 0u, 103);
    /* No backend claims an IME preedit UI or soft keyboard yet. */
    CHECK((caps & ZCSR_PLATFORM_CAP_SOFT_KEYBOARD) != 0u, 105);

    /* count() is always at least 1. */
    CHECK(count < 1, 1);

    /* Every valid index reads a fully initialized, sane record. */
    for (i = 0; i < count; ++i) {
        zcsr_display_info info;
        int j;
        int nul_found = 0;
        memset(&info, 0xCC, sizeof(info));
        CHECK(zcsr_display_get(i, &info) == false, 2);
        CHECK(info.width < 0 || info.height < 0, 3);
        CHECK(info.dpi_scale <= 0.0f, 4);
        if (info.is_primary) found_primary = 1;
        /* name must be NUL-terminated within the buffer. */
        for (j = 0; j < (int)sizeof(info.name); ++j) {
            if (info.name[j] == '\0') { nul_found = 1; break; }
        }
        CHECK(!nul_found, 5);
        /* is_primary is 0 or 1. */
        CHECK(info.is_primary != 0 && info.is_primary != 1, 6);
        printf("display %d: %s %dx%d refresh=%dHz dpi=%.2f primary=%d\n",
               i, info.name, info.width, info.height, info.refresh_hz,
               (double)info.dpi_scale, info.is_primary);
    }
    /* At least one display is primary when we have real records. */
    CHECK(!found_primary, 7);

    /* Out-of-range and negative indices fail and must not touch out. */
    {
        zcsr_display_info sentinel;
        memset(&sentinel, 0xDD, sizeof(sentinel));
        CHECK(zcsr_display_get(-1, &sentinel) != false, 8);
        CHECK(zcsr_display_get(count, &sentinel) != false, 9);
        CHECK(zcsr_display_get(count + 100, &sentinel) != false, 10);
    }
    /* NULL out fails. */
    CHECK(zcsr_display_get(0, NULL) != false, 11);

    /* Invalid surface / parameters must not crash and must fail cleanly. */
    {
        int w = 0x77, h = 0x88;
        CHECK(zcsr_surface_set_mode(NULL, ZCSR_WINDOW_WINDOWED) != false, 12);
        CHECK(zcsr_surface_set_mode(NULL, (zcsr_window_mode)99) != false, 13);
        CHECK(zcsr_surface_set_client_size(NULL, 100, 100) != false, 14);
        CHECK(zcsr_surface_set_client_size(NULL, 0, 100) != false, 15);
        CHECK(zcsr_surface_set_client_size(NULL, -5, 100) != false, 16);
        CHECK(zcsr_surface_move_to_display(NULL, 0) != false, 17);
        CHECK(zcsr_surface_move_to_display(NULL, 99999) != false, 18);
        zcsr_surface_get_client_size(NULL, &w, &h);
        CHECK(w != 0x77 || h != 0x88, 19); /* NULL surface leaves outputs */
        {
            float d = zcsr_surface_get_dpi_scale(NULL);
            CHECK(d <= 0.0f, 20);
        }
    }

    /* Real-window checks. These run only when a surface can be created;
     * on a headless machine (no X server) they are skipped. */
    {
        zcsr_rect bounds;
        bounds.x = 0; bounds.y = 0; bounds.w = 320; bounds.h = 120;
        zcsr_surface* s = zcsr_surface_create("test_platform", bounds);
        if (s) {
            int w = 0, h = 0;
            bool fs_ok;

            zcsr_surface_get_client_size(s, &w, &h);
            /* Client size should be positive on a created window. */
            CHECK(w <= 0 || h <= 0, 21);

            /* Non-positive sizes rejected. */
            CHECK(zcsr_surface_set_client_size(s, 0, 100) != false, 22);
            CHECK(zcsr_surface_set_client_size(s, 100, -1) != false, 23);

            /* A kiosk-style Wayland compositor can place a newly created
             * toplevel directly in FULLSCREEN. Normalize to WINDOWED before
             * asserting client-size behavior; the fullscreen rejection is
             * still covered below. */
            if (!zcsr_surface_set_mode(s, ZCSR_WINDOW_WINDOWED)) {
                printf("client-size check skipped: backend cannot enter windowed mode\n");
            } else {
                /* Set an explicit client size and read it back. */
                CHECK(zcsr_surface_set_client_size(s, 240, 160) == false, 24);
                {
                    int cw = 0, ch = 0;
                    zcsr_surface_get_client_size(s, &cw, &ch);
                    /* Allow a small tolerance for windowing backends. */
                    if (cw < 230 || cw > 250 || ch < 150 || ch > 170) {
                        printf("client size readback got %dx%d (expected ~240x160)\n",
                               cw, ch);
                        /* Not fatal on headless/tiling WMs; report only. */
                    }
                }
            }

            /* Moving to an invalid display must fail without moving. */
            CHECK(zcsr_surface_move_to_display(s, 99999) != false, 25);

            /* Enter fullscreen; then client size changes must be rejected. */
            fs_ok = zcsr_surface_set_mode(s, ZCSR_WINDOW_FULLSCREEN);
            /* Android returns false; desktop should accept. */
            if (fs_ok) {
                CHECK(zcsr_surface_set_client_size(s, 100, 100) != false, 26);
                /* move to invalid display while fullscreen must fail. */
                CHECK(zcsr_surface_move_to_display(s, 99999) != false, 27);
#if defined(__linux__)
                /* X11 with XRandR: request the refresh rate the display
                 * reports.  This is a real mode switch on servers that expose
                 * a non-zero dot clock (Xorg dummy/VNC, real GPUs); Xvfb
                 * reports 0 Hz, so the positive path is skipped there. */
                {
                    zcsr_display_info di;
                    if (zcsr_display_get(0, &di) &&
                        strcmp(di.name, "X11") == 0 && di.refresh_hz > 0) {
                        CHECK(zcsr_surface_set_refresh_hz(s, di.refresh_hz) != true, 44);
                    }
                }
#endif
                /* Re-requesting fullscreen must succeed and not corrupt state. */
                CHECK(zcsr_surface_set_mode(s, ZCSR_WINDOW_FULLSCREEN) == false, 28);
                /* Leave fullscreen back to windowed. */
                CHECK(zcsr_surface_set_mode(s, ZCSR_WINDOW_WINDOWED) == false, 29);
                /* After leaving fullscreen, client size is accepted again. */
                CHECK(zcsr_surface_set_client_size(s, 200, 200) != true, 30);
            }

            /* Invalid mode rejected. */
            CHECK(zcsr_surface_set_mode(s, (zcsr_window_mode)77) != false, 31);

            /* A2: DPI scale is finite/positive and callback can be registered. */
            {
                int dpi_callback_count = 0;
                float scale = zcsr_surface_get_dpi_scale(s);
                CHECK(!(isfinite(scale) && scale > 0.0f), 32);
                zcsr_surface_set_dpi_callback(
                    s,
                    test_dpi_callback,
                    &dpi_callback_count
                );
                CHECK(dpi_callback_count != 0, 33);
                zcsr_surface_set_dpi_callback(s, NULL, NULL);
            }

            /* A4: window size limits */
            {
                /* 34: valid limits return true */
                CHECK(zcsr_surface_set_size_limits(s, 320, 240, 1280, 720) != true, 34);
                /* 35: negative returns false */
                CHECK(zcsr_surface_set_size_limits(s, -1, 240, 1280, 720) != false, 35);
                /* 36: min_w > max_w returns false */
                CHECK(zcsr_surface_set_size_limits(s, 800, 240, 400, 720) != false, 36);
                /* 37: min_h > max_h returns false */
                CHECK(zcsr_surface_set_size_limits(s, 320, 800, 1280, 400) != false, 37);
                /* 38: all zero (no limits) returns true */
                CHECK(zcsr_surface_set_size_limits(s, 0, 0, 0, 0) != true, 38);
                /* 49: zero minimum width clears only that bound; other axes remain. */
                CHECK(zcsr_surface_set_size_limits(s, 0, 240, 1280, 720) != true, 49);
                /* 50: zero maximum is allowed even below a positive minimum. */
                CHECK(zcsr_surface_set_size_limits(s, 800, 600, 0, 0) != true, 50);
                CHECK(zcsr_surface_set_size_limits(s, 0, 0, 0, 0) != true, 51);
                /* 39: re-set valid limits returns true */
                CHECK(zcsr_surface_set_size_limits(s, 400, 300, 1024, 768) != true, 39);
                /* 40: enter fullscreen */
                CHECK(zcsr_surface_set_mode(s, ZCSR_WINDOW_FULLSCREEN) == false, 40);
                /* 41: change limits while fullscreen returns true */
                CHECK(zcsr_surface_set_size_limits(s, 200, 150, 800, 600) != true, 41);
                /* 42: leave fullscreen */
                CHECK(zcsr_surface_set_mode(s, ZCSR_WINDOW_WINDOWED) == false, 42);
                /* 43: Android rejects limits; Win32/Linux/macOS accept them. */
#if defined(__ANDROID__)
                CHECK(zcsr_surface_set_size_limits(s, 100, 100, 800, 600) != false, 43);
#else
                CHECK(zcsr_surface_set_size_limits(s, 100, 100, 800, 600) != true, 43);
#endif
                /* reset to no limits */
                zcsr_surface_set_size_limits(s, 0, 0, 0, 0);
            }

            /* A5: focus callback registration / replacement / unregistration */
            {
                int first_count = 0;
                int second_count = 0;
                /* 44: first registration does not invoke callback */
                zcsr_surface_set_focus_callback(s, test_focus_callback, &first_count);
                CHECK(first_count != 0, 44);
                /* 45: replacement does not invoke either callback */
                zcsr_surface_set_focus_callback(s, test_focus_callback, &second_count);
                CHECK(first_count != 0 || second_count != 0, 45);
                /* 46: NULL unregistration */
                zcsr_surface_set_focus_callback(s, NULL, NULL);
                CHECK(first_count != 0 || second_count != 0, 46);
                /* 47: re-register after unregister */
                zcsr_surface_set_focus_callback(s, test_focus_callback, &first_count);
                CHECK(first_count != 0, 47);
                /* 48: unregister before destroy */
                zcsr_surface_set_focus_callback(s, NULL, NULL);
                CHECK(first_count != 0, 48);
            }

            zcsr_surface_destroy(s);
            printf("test_platform: real-window checks ran\n");
        } else {
            printf("test_platform: no display server; real-window checks skipped\n");
        }
    }

    printf("test_platform: all checks passed\n");
    return 0;
}
