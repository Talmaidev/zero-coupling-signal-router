/* Self-test: compile-time X-macro router dispatches correctly, no heap. */
#include "zcsr/signal.h"
#include <stdio.h>
#include <string.h>

static int         ok_calls = 0, cancel_calls = 0;
static const char* last_payload = 0;

static bool on_ok(const char* p)     { ok_calls++;     last_payload = p; return true; }
static bool on_cancel(const char* p) { cancel_calls++; last_payload = p; return true; }

/* Duplicate-registration / malformed-entry probe table, built directly against
 * the public zcsr_conn layout (no router macro): two slots on the same signal,
 * a NULL-signal entry, a NULL-slot entry, and a prefix sibling tag. */
static int dup_a = 0, dup_b = 0, probe_calls = 0;

static bool dup_slot_a(const char* p) { (void)p; dup_a++;   return true; }
static bool dup_slot_b(const char* p) { (void)p; dup_b++;   return true; }
static bool probe_slot(const char* p) { (void)p; probe_calls++; return true; }

static const zcsr_conn probe_table[] = {
    { "dup.sig",  dup_slot_a },
    { "dup.sig",  dup_slot_b },   /* same signal registered twice: both fire */
    { NULL,       probe_slot },   /* NULL signal: skipped, must not crash */
    { "probe",    NULL },         /* NULL slot: skipped, must not crash */
    { "dup.sigx", dup_slot_a },   /* prefix sibling: must not match "dup.sig" */
};

#define UI_CONNS(X)            \
    X("btn.ok",     on_ok)     \
    X("btn.cancel", on_cancel)
ZCSR_DEFINE_ROUTER(ui, UI_CONNS)

int main(void) {
    int fails = 0;

    ui_emit("btn.ok", "P1");
    if (ok_calls != 1 || cancel_calls != 0) { printf("FAIL: ok dispatch\n"); fails++; }
    if (!last_payload || strcmp(last_payload, "P1") != 0) { printf("FAIL: payload passthrough\n"); fails++; }

    ui_emit("btn.cancel", "P2");
    if (cancel_calls != 1) { printf("FAIL: cancel dispatch\n"); fails++; }

    ui_emit("btn.unknown", "P3"); /* no matching connection -> nothing fires */
    if (ok_calls != 1 || cancel_calls != 1) { printf("FAIL: unknown signal fired a slot\n"); fails++; }

    /* Duplicate registration: every slot on the matching signal fires, in order. */
    zcsr_emit(probe_table, sizeof(probe_table) / sizeof(probe_table[0]), "dup.sig", "D");
    if (dup_a != 1 || dup_b != 1) { printf("FAIL: duplicate slots did not both fire\n"); fails++; }
    if (probe_calls != 0) { printf("FAIL: NULL-signal entry fired\n"); fails++; }

    /* Prefix sibling must not false-match after the hash gate (strcmp recheck). */
    zcsr_emit(probe_table, sizeof(probe_table) / sizeof(probe_table[0]), "dup.sigx", "X");
    if (dup_a != 2) { printf("FAIL: prefix sibling matched the wrong tag\n"); fails++; }

    /* Null table / null signal are no-ops, no crash. */
    zcsr_emit(NULL, 4, "dup.sig", "D");
    zcsr_emit(probe_table, sizeof(probe_table) / sizeof(probe_table[0]), NULL, "D");

    if (fails == 0) printf("test_signal: PASS (compile-time router dispatch ok)\n");
    return fails ? 1 : 0;
}
