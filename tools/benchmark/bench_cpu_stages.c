/* Repeatable CPU-stage benchmark for the pre-submission instance pipeline.
 *
 * This target is deliberately GL-free. It measures only the CPU stages that
 * run before any draw call:
 *   stage 1 — stable 32-bit key LSD radix sort (zcsr_sort_key_order)
 *   stage 2 — linear viewport cull over AABBs (zcsr_cull_linear)
 *
 * The GPU / draw segment is handled by the separate `zcsr_benchmark_gpu`
 * target in `bench_gpu_stages.c`: it creates a real GL context and records
 * renderer/GPU strings, wall draw time and GL timer samples. Keeping them
 * separate means a headless machine still gets valid CPU numbers.
 *
 * Usage: zcsr_benchmark [instances] [rounds]
 *   defaults: instances = 100000, rounds = 5
 *
 * The report records commit, compiler, optimization/build type, host system,
 * instance count and repeat count, then per-round milliseconds plus median,
 * min, max, mean, sample standard deviation and coefficient of variation for
 * each stage. Inputs are generated from a fixed seed, so two runs with the
 * same instance count process the same records.
 *
 * 中文对照：提交前 instance pipeline 的可复现 CPU 阶段基准。该 target 刻意不依赖 GL，
 * 只测量任何 draw call 之前的 CPU 阶段：stage 1 为稳定 32 位键 LSD 基数排序
 * （zcsr_sort_key_order），stage 2 为基于 AABB 的线性视口剔除（zcsr_cull_linear）。
 * GPU/draw 段由 bench_gpu_stages.c 中的独立 `zcsr_benchmark_gpu` target 处理；
 * 分开后，无头机器仍能得到有效的 CPU 数值。报告记录提交、编译器、优化/构建类型、
 * 主机系统、实例数量与重复次数，以及每轮毫秒数和各阶段的中位数、最小、最大、均值、
 * 样本标准差与变异系数；输入来自固定种子，相同实例数量的两次运行处理相同记录。
 */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "zcsr/instance_sort.h"
#include "zcsr/culling.h"

#ifndef ZCSR_BENCH_COMMIT
#  define ZCSR_BENCH_COMMIT "unknown"
#endif
#ifndef ZCSR_BENCH_SYSTEM
#  define ZCSR_BENCH_SYSTEM "unknown"
#endif
#ifndef ZCSR_BENCH_BUILD_TYPE
#  define ZCSR_BENCH_BUILD_TYPE "unknown"
#endif
#ifndef ZCSR_BENCH_COMPILER_ID
#  define ZCSR_BENCH_COMPILER_ID "unknown"
#endif
#ifndef ZCSR_BENCH_COMPILER_VERSION
#  define ZCSR_BENCH_COMPILER_VERSION "unknown"
#endif

#if defined(__clang__)
#  define ZCSR_BENCH_NATIVE_COMPILER "Clang " __clang_version__
#elif defined(__GNUC__)
#  define ZCSR_BENCH_NATIVE_COMPILER "GCC " __VERSION__
#elif defined(_MSC_VER)
#  define ZCSR_BENCH_NATIVE_COMPILER "MSVC"
#else
#  define ZCSR_BENCH_NATIVE_COMPILER "unknown"
#endif

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <unistd.h>
#  include <time.h>
#endif

#define ZCSR_BENCH_DEFAULT_INSTANCES 100000u
#define ZCSR_BENCH_DEFAULT_ROUNDS    5u

static double bench_now_seconds(void) {
#if defined(_WIN32)
    LARGE_INTEGER freq, counter;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

/* Fixed-seed xorshift32: the workload is identical between runs. */
static uint32_t bench_rng_state = 0x9E3779B9u;
static uint32_t bench_rng_next(void) {
    uint32_t x = bench_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    bench_rng_state = x;
    return x;
}

static int cmp_double(const void* a, const void* b) {
    double da = *(const double*)a;
    double db = *(const double*)b;
    return (da > db) - (da < db);
}

typedef struct {
    double* rounds;
    size_t  count;
    double  min_ms;
    double  max_ms;
    double  mean_ms;
    double  median_ms;
    double  stddev_ms;
    double  cv_pct;
} bench_stats;

static void bench_stats_compute(bench_stats* s) {
    double* sorted = malloc(s->count * sizeof(double));
    double sum = 0.0, var = 0.0;
    size_t i;
    if (sorted == NULL) {
        fprintf(stderr, "benchmark: out of memory\n");
        exit(2);
    }
    memcpy(sorted, s->rounds, s->count * sizeof(double));
    qsort(sorted, s->count, sizeof(double), cmp_double);
    s->min_ms = sorted[0];
    s->max_ms = sorted[s->count - 1];
    if (s->count % 2u == 1u) {
        s->median_ms = sorted[s->count / 2u];
    } else {
        s->median_ms = (sorted[s->count / 2u - 1u] + sorted[s->count / 2u]) / 2.0;
    }
    for (i = 0; i < s->count; ++i) sum += s->rounds[i];
    s->mean_ms = sum / (double)s->count;
    for (i = 0; i < s->count; ++i) {
        double d = s->rounds[i] - s->mean_ms;
        var += d * d;
    }
    if (s->count > 1u) var /= (double)(s->count - 1u); /* sample stddev */
    s->stddev_ms = sqrt(var);
    s->cv_pct = s->mean_ms > 0.0 ? (s->stddev_ms / s->mean_ms) * 100.0 : 0.0;
    free(sorted);
}

static void bench_stats_print(const char* name, const bench_stats* s) {
    printf("\n[%s]\n", name);
    printf("  rounds (ms):");
    for (size_t i = 0; i < s->count; ++i) printf(" %.3f", s->rounds[i]);
    printf("\n");
    printf("  median = %.3f ms | mean = %.3f ms | min = %.3f ms | max = %.3f ms\n",
           s->median_ms, s->mean_ms, s->min_ms, s->max_ms);
    printf("  sample stddev = %.3f ms | CV = %.2f%%\n", s->stddev_ms, s->cv_pct);
}

int main(int argc, char** argv) {
    uint32_t instances = ZCSR_BENCH_DEFAULT_INSTANCES;
    uint32_t rounds = ZCSR_BENCH_DEFAULT_ROUNDS;
    uint32_t i;
    uint32_t* keys;
    uint32_t* order;
    uint32_t* scratch;
    zcsr_aabb_t* boxes;
    uint32_t* visible;
    zcsr_view_t view;
    bench_stats sort_stats;
    bench_stats cull_stats;
    double* sort_times;
    double* cull_times;
    volatile uint64_t sink = 0u;
    size_t visible_count = 0u;
    char host[256] = "unknown";

    if (argc > 1) instances = (uint32_t)strtoul(argv[1], NULL, 10);
    if (argc > 2) rounds = (uint32_t)strtoul(argv[2], NULL, 10);
    if (instances == 0u) instances = 1u;
    if (rounds == 0u) rounds = 1u;

#if defined(_WIN32)
    {
        DWORD len = sizeof(host);
        GetComputerNameA(host, &len);
    }
#else
    gethostname(host, sizeof(host));
#endif

    keys = malloc(instances * sizeof(uint32_t));
    order = malloc(instances * sizeof(uint32_t));
    scratch = malloc(instances * sizeof(uint32_t));
    boxes = malloc(instances * sizeof(zcsr_aabb_t));
    visible = malloc(instances * sizeof(uint32_t));
    sort_times = malloc(rounds * sizeof(double));
    cull_times = malloc(rounds * sizeof(double));
    if (keys == NULL || order == NULL || scratch == NULL || boxes == NULL ||
        visible == NULL || sort_times == NULL || cull_times == NULL) {
        fprintf(stderr, "benchmark: out of memory\n");
        return 2;
    }

    /* World: 4096 x 4096 px. Fixed viewport 1024 x 768 centered on it. */
    for (i = 0; i < instances; ++i) {
        float cx = (float)(bench_rng_next() % 4096u);
        float cy = (float)(bench_rng_next() % 4096u);
        float w = 8.0f + (float)(bench_rng_next() % 64u);
        float h = 8.0f + (float)(bench_rng_next() % 64u);
        keys[i] = bench_rng_next();
        boxes[i].min_x = cx - w * 0.5f;
        boxes[i].min_y = cy - h * 0.5f;
        boxes[i].max_x = cx + w * 0.5f;
        boxes[i].max_y = cy + h * 0.5f;
    }
    view.min_x = 1536.0f;
    view.min_y = 1664.0f;
    view.max_x = 2560.0f;
    view.max_y = 2432.0f;

    printf("=== ZCSR pre-submission CPU-stage benchmark ===\n");
    printf("commit:        %s\n", ZCSR_BENCH_COMMIT);
    printf("system:        %s (%s)\n", ZCSR_BENCH_SYSTEM, host);
    {
        const char* build_type = ZCSR_BENCH_BUILD_TYPE[0]
            ? ZCSR_BENCH_BUILD_TYPE : "multi-config";
        printf("compiler:      %s %s (%s / %s)\n",
               ZCSR_BENCH_COMPILER_ID, ZCSR_BENCH_COMPILER_VERSION,
               ZCSR_BENCH_NATIVE_COMPILER, build_type);
    }
#ifdef NDEBUG
    printf("optimization:  Release (NDEBUG, assert compiled out)\n");
#else
    printf("optimization:  Debug (assert active)\n");
#endif
    printf("instances:     %u\n", instances);
    printf("rounds:        %u\n", rounds);
    printf("GL / draw stage: SKIPPED by design - no GL context is created;\n"
           "              this report covers pre-submission CPU stages only.\n");

    for (i = 0; i < rounds; ++i) {
        double t0 = bench_now_seconds();
        size_t got = zcsr_sort_key_order(keys, order, scratch, instances);
        double t1 = bench_now_seconds();
        sort_times[i] = (t1 - t0) * 1000.0;
        sink += order[0] ^ order[instances - 1u] ^ (uint32_t)got;

        t0 = bench_now_seconds();
        visible_count = zcsr_cull_linear(boxes, instances, &view, visible, instances);
        t1 = bench_now_seconds();
        cull_times[i] = (t1 - t0) * 1000.0;
        sink += visible_count;
    }

    sort_stats.rounds = sort_times;
    sort_stats.count = rounds;
    cull_stats.rounds = cull_times;
    cull_stats.count = rounds;
    bench_stats_compute(&sort_stats);
    bench_stats_compute(&cull_stats);

    bench_stats_print("stage 1: stable 32-bit key radix sort (CPU)", &sort_stats);
    bench_stats_print("stage 2: linear viewport cull over AABBs (CPU)", &cull_stats);

    printf("\nvisible in fixed viewport: %zu / %u\n", visible_count, instances);
    printf("sink (keeps results live): %llu\n", (unsigned long long)sink);

    free(keys);
    free(order);
    free(scratch);
    free(boxes);
    free(visible);
    free(sort_times);
    free(cull_times);
    return 0;
}
