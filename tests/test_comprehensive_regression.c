/* Comprehensive regression: one engine test that pins the hardening done
 * across the WIP closure, covering both the audiomix stream lifecycle and the
 * file_service mount/path contract.
 *
 * Audiomix A1 lifecycle:
 *   - attach -> feed -> stop: a second attach must not reuse the channel while
 *     it still holds stream ownership; detach releases it afterwards.
 *   - zcsr_mix_stop_channel's boolean return value is asserted here (the
 *     existing test_audiomix call site leaves it unchecked by design).
 *
 * file_service:
 *   - read-only mounts reject writes and deletes;
 *   - mount-root traversal escapes are refused;
 *   - an undersized resolve buffer is an argument error (no silent truncation);
 *   - a POSIX "/" root mount accepts absolute children;
 *   - recursive directory creation keeps the root prefix (Windows drive letter
 *     and POSIX leading "/") and creates the full nested path.
 */
#include "zcsr/audio_mix.h"
#include "zcsr/file_service.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#else
#include <unistd.h>
#include <time.h>
#endif

static int failures;

#define CHECK(cond, name) do { \
    if (!(cond)) { printf("FAIL %s (line %d)\n", (name), __LINE__); ++failures; } \
} while (0)

static void sleep_ms(unsigned int ms)
{
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000u;
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

/* --- audiomix A1 stream lifecycle --------------------------------------- */

static void test_stream_lifecycle(void)
{
    zcsr_mixer* mixer = zcsr_mix_start();
    if (!mixer) {
        printf("SKIP stream lifecycle: mixer backend unavailable\n");
        return;
    }

    int channel = zcsr_mix_attach_stream(mixer);
    CHECK(channel >= 0, "first stream attach succeeds");
    if (channel < 0) { zcsr_mix_stop(mixer); return; }

    int16_t pcm[128 * 2];
    memset(pcm, 0, sizeof(pcm));

    size_t fed = zcsr_mix_feed_stream(mixer, channel, pcm, 128);
    CHECK(fed > 0, "feeding frames into an active stream channel succeeds");

    /* The stop_channel boolean return is checked here: pushing the STOP command
     * onto the command ring can fail (ring full), and that must not be ignored. */
    bool stopped = zcsr_mix_stop_channel(mixer, channel);
    CHECK(stopped, "stop_channel reports success when the command was queued");

    /* Allow the worker to drain the STOP_CHANNEL command so the channel parks
     * before the ownership assertions below. */
    sleep_ms(40u);

    /* After stop (without detach) the channel still holds stream ownership, so
     * a second attach must not hand this channel back out. */
    int other = zcsr_mix_attach_stream(mixer);
    CHECK(other != channel, "re-attach does not reuse a stopped-but-undetached channel");

    /* The ACTIVE gate refuses new PCM on the parked channel. */
    CHECK(zcsr_mix_feed_stream(mixer, channel, pcm, 8) == 0,
          "feed into a stopped channel is rejected");

    if (other >= 0) {
        CHECK(zcsr_mix_stream_detach(mixer, other), "detach the auxiliary channel");
    }

    /* detach releases ownership; afterwards the channel may be attached again. */
    CHECK(zcsr_mix_stream_detach(mixer, channel), "detach the primary stream channel");
    int reused = zcsr_mix_attach_stream(mixer);
    CHECK(reused >= 0, "attach succeeds again after detach");
    if (reused >= 0) {
        CHECK(zcsr_mix_stream_detach(mixer, reused), "detach the reused channel");
    }

    zcsr_mix_stop(mixer);
}

/* --- file_service mount / path contract --------------------------------- */

static void test_file_service_contracts(void)
{
    zcsr_file_service_t* fs = zcsr_file_service_create();
    CHECK(fs != NULL, "file service creates");
    if (!fs) return;

    char cwd[1024];
#if defined(_WIN32)
    if (!_getcwd(cwd, sizeof(cwd))) {
        cwd[0] = '\0';
    }
#else
    if (!getcwd(cwd, sizeof(cwd))) {
        cwd[0] = '\0';
    }
#endif

    /* Writable relative mount: used to verify recursive mkdir and containment. */
    zcsr_file_result_t rc = zcsr_file_service_mount(fs, "ws", "zcsr_comp_regression", false);
    CHECK(rc == ZCSR_FILE_OK, "mount writable relative root");

    /* Recursive mkdir under the relative prefix; the nested path must exist. */
    rc = zcsr_dir_create_recursive(fs, "ws://alpha/beta/gamma");
    CHECK(rc == ZCSR_FILE_OK, "recursive mkdir creates nested directories");

    bool exists = false;
    rc = zcsr_file_exists(fs, "ws://alpha/beta/gamma", &exists);
    CHECK(rc == ZCSR_FILE_OK && exists, "created nested directory exists");

    /* Recursive mkdir under an absolute drive path: the Windows drive prefix
     * ("C:/") must be preserved instead of being stripped. */
    if (cwd[0] != '\0') {
        char abs_base[1024];
        snprintf(abs_base, sizeof(abs_base), "%s/zcsr_comp_regression", cwd);
        rc = zcsr_file_service_mount(fs, "wd", abs_base, false);
        CHECK(rc == ZCSR_FILE_OK, "mount writable absolute drive root");

        rc = zcsr_dir_create_recursive(fs, "wd://delta/epsilon");
        CHECK(rc == ZCSR_FILE_OK, "recursive mkdir keeps the drive prefix");

        exists = false;
        rc = zcsr_file_exists(fs, "wd://delta/epsilon", &exists);
        CHECK(rc == ZCSR_FILE_OK && exists, "drive-prefix nested directory exists");
    }

#if !defined(_WIN32)
    /* POSIX: an absolute leading-slash path keeps the "/" prefix through the
     * recursive creation. */
    rc = zcsr_dir_create_recursive(fs, "/tmp/zcsr_comp_regression_posix/a/b");
    CHECK(rc == ZCSR_FILE_OK, "recursive mkdir keeps the POSIX leading slash");
#endif

    /* Read-only mount: writes and deletes are refused with ACCESS. */
    rc = zcsr_file_service_mount(fs, "ro", "zcsr_comp_regression", true);
    CHECK(rc == ZCSR_FILE_OK, "mount read-only root");

    zcsr_file_t* file = NULL;
    rc = zcsr_file_open_write(fs, "ro://readonly.txt", &file);
    CHECK(rc == ZCSR_FILE_ERR_ACCESS, "write through a read-only mount is refused");
    rc = zcsr_file_delete(fs, "ro://alpha/beta/gamma");
    CHECK(rc == ZCSR_FILE_ERR_ACCESS, "delete through a read-only mount is refused");

    /* Mount escape: "../" traversal must be rejected by segment containment. */
    char resolved[256];
    rc = zcsr_file_service_resolve(fs, "ws://../../escape", resolved, sizeof(resolved));
    CHECK(rc == ZCSR_FILE_ERR_ACCESS, "double-dot escape outside the mount is refused");
    rc = zcsr_file_service_resolve(fs, "ws://../alpha", resolved, sizeof(resolved));
    CHECK(rc == ZCSR_FILE_ERR_ACCESS, "single-dotdot escape outside the mount is refused");

    /* Truncation: an undersized output buffer is an argument error, not a
     * silently truncated path. */
    char tiny[8];
    rc = zcsr_file_service_resolve(fs, "ws://some/long/segment/path", tiny, sizeof(tiny));
    CHECK(rc == ZCSR_FILE_ERR_ARGUMENT, "undersized resolve buffer is an argument error");

    /* POSIX "/" root mount: every absolute child resolves inside it. */
    rc = zcsr_file_service_mount(fs, "root", "/", false);
    CHECK(rc == ZCSR_FILE_OK, "mount POSIX root '/'");
    char root_out[256];
    rc = zcsr_file_service_resolve(fs, "root://tmp/child", root_out, sizeof(root_out));
    CHECK(rc == ZCSR_FILE_OK, "absolute child resolves inside the '/' root");
    CHECK(strcmp(root_out, "/tmp/child") == 0, "root mount keeps the leading '/'");

    /* A missing entry maps to false + OK (NOT_FOUND); existing maps to true + OK. */
    exists = true;
    rc = zcsr_file_exists(fs, "ws://does/not/exist", &exists);
    CHECK(rc == ZCSR_FILE_OK && !exists, "missing entry reports false without error");

    zcsr_file_service_destroy(fs);
}

int main(void)
{
    test_stream_lifecycle();
    test_file_service_contracts();

    if (failures > 0) {
        printf("comprehensive_regression: %d check(s) failed\n", failures);
        return 1;
    }
    puts("comprehensive_regression: all checks passed");
    return 0;
}
