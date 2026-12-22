/* Optional GPU-path benchmark. This target creates a real desktop GL context and
 * measures the draw/present path; it is NOT part of CTest and is not run in
 * headless CI. Run it on a machine with a display:
 *
 *   zcsr_benchmark_gpu [instances] [frames]
 *
 * The CPU-stage benchmark remains tools/benchmark/bench_cpu_stages.c; keeping
 * them separate prevents a missing display from turning CPU numbers into
 * "failed" or silently skipping the GPU segment.
 *
 * Reported wall time is one present-to-present interval. When the driver
 * exposes GL_TIME_ELAPSED, the accumulated GPU timer is printed separately.
 * Both are machine-specific; the renderer/GPU strings are part of the record.
 *
 * 中文对照：可选 GPU path 基准。该 target 创建真实桌面 GL context 并测量 draw/present
 * path；不属于 CTest，也不在无头 CI 中运行，需在有显示的机器上执行。CPU 阶段基准保留在
 * tools/benchmark/bench_cpu_stages.c；分开可避免缺少显示把 CPU 数值变成 "failed"，或
 * 静默跳过 GPU 段。报告的 wall time 是一次 present 到 present 的间隔；driver 暴露
 * GL_TIME_ELAPSED 时，累计 GPU timer 会单独打印。两者都与机器相关，renderer/GPU 字符串
 * 也是记录的一部分。
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#  include <windows.h>
#else
#  include <time.h>
#endif

#include "zcsr/gl_render.h"
#include "zcsr/platform.h"

#ifndef ZCSR_BENCH_COMMIT
#  define ZCSR_BENCH_COMMIT "unknown"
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

#define ZCSR_GPU_BENCH_DEFAULT_INSTANCES 100000u
#define ZCSR_GPU_BENCH_DEFAULT_FRAMES    30u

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

static int cmp_double(const void* a, const void* b) {
    double x = *(const double*)a;
    double y = *(const double*)b;
    return (x > y) - (x < y);
}

int main(int argc, char** argv) {
    size_t instances = ZCSR_GPU_BENCH_DEFAULT_INSTANCES;
    size_t frames = ZCSR_GPU_BENCH_DEFAULT_FRAMES;
    zcsr_surface* surface;
    zcsr_gl_renderer* renderer;
    zcsr_gl_texture texture;
    zcsr_gl_instance* batch;
    void* renderer_buffer;
    uint8_t pixels[4 * 4];
    size_t renderer_bytes;
    size_t i, f;
    double* wall_ms;
    double gpu_ms_total = 0.0;
    size_t gpu_samples = 0;
    bool timer = false;
    zcsr_gl_gpu_info info;

    if (argc > 1) instances = (size_t)strtoull(argv[1], NULL, 10);
    if (argc > 2) frames = (size_t)strtoull(argv[2], NULL, 10);
    if (instances == 0u || instances > 1000000u) instances = ZCSR_GPU_BENCH_DEFAULT_INSTANCES;
    if (frames < 3u || frames > 1000u) frames = ZCSR_GPU_BENCH_DEFAULT_FRAMES;

    printf("zcsr GPU benchmark commit=%s build=%s compiler=%s %s\n",
           ZCSR_BENCH_COMMIT, ZCSR_BENCH_BUILD_TYPE,
           ZCSR_BENCH_COMPILER_ID, ZCSR_BENCH_COMPILER_VERSION);
    printf("instances=%zu frames=%zu (window 1280x720, vsync off)\n", instances, frames);

    surface = zcsr_surface_create("zcsr GPU benchmark", (zcsr_rect){0, 0, 1280, 720});
    if (!surface) {
        fprintf(stderr, "benchmark_gpu: zcsr_surface_create failed (no desktop display?)\n");
        return 2;
    }
    renderer_bytes = zcsr_gl_renderer_bytes_required();
    renderer_buffer = malloc(renderer_bytes);
    if (!renderer_buffer) {
        zcsr_surface_destroy(surface);
        fprintf(stderr, "benchmark_gpu: malloc renderer buffer failed\n");
        return 2;
    }
    renderer = zcsr_gl_create(surface, renderer_buffer, renderer_bytes);
    if (!renderer) {
        free(renderer_buffer);
        zcsr_surface_destroy(surface);
        fprintf(stderr, "benchmark_gpu: zcsr_gl_create failed (GL 3.3 core unavailable)\n");
        return 2;
    }
    zcsr_gl_set_vsync(renderer, false);

    memset(pixels, 255, sizeof(pixels));
    texture = zcsr_gl_texture_create(renderer, pixels, 2, 2);
    if (texture == 0) {
        zcsr_gl_destroy(renderer);
        free(renderer_buffer);
        zcsr_surface_destroy(surface);
        fprintf(stderr, "benchmark_gpu: texture create failed\n");
        return 2;
    }

    batch = (zcsr_gl_instance*)calloc(instances, sizeof(*batch));
    wall_ms = (double*)calloc(frames, sizeof(*wall_ms));
    if (!batch || !wall_ms) {
        free(batch);
        free(wall_ms);
        zcsr_gl_texture_destroy(renderer, texture);
        zcsr_gl_destroy(renderer);
        free(renderer_buffer);
        zcsr_surface_destroy(surface);
        fprintf(stderr, "benchmark_gpu: instance/timing allocation failed\n");
        return 2;
    }
    for (i = 0; i < instances; ++i) {
        batch[i].cx = (float)(i % 1280u);
        batch[i].cy = (float)((i * 37u) % 720u);
        batch[i].w = 8.0f;
        batch[i].h = 8.0f;
        batch[i].u0 = 0.0f; batch[i].v0 = 0.0f;
        batch[i].u1 = 1.0f; batch[i].v1 = 1.0f;
        batch[i].r = 1.0f; batch[i].g = 1.0f; batch[i].b = 1.0f; batch[i].a = 1.0f;
        batch[i].z = (float)(i % 16u);
        batch[i].tex = texture;
    }

    timer = true;
    for (f = 0; f < frames; ++f) {
        double t0, t1;
        float gpu_sample = 0.0f;
        zcsr_gl_clear(renderer, 0.05f, 0.05f, 0.08f, 1.0f);
        if (timer && !zcsr_gl_gpu_timer_begin(renderer)) timer = false;
        t0 = bench_now_seconds();
        (void)zcsr_gl_draw_instances(renderer, texture, batch, instances);
        t1 = bench_now_seconds();
        if (timer) {
            (void)zcsr_gl_gpu_timer_end(renderer);
            if (zcsr_gl_gpu_timer_last_ms(renderer, &gpu_sample)) {
                gpu_ms_total += (double)gpu_sample;
                gpu_samples++;
            }
        }
        zcsr_gl_present(renderer);
        wall_ms[f] = (t1 - t0) * 1000.0;
    }

    qsort(wall_ms, frames, sizeof(*wall_ms), cmp_double);
    printf("wall draw ms: median=%.3f min=%.3f max=%.3f\n",
           wall_ms[frames / 2u], wall_ms[0], wall_ms[frames - 1u]);
    if (gpu_samples > 0u) {
        printf("gpu timer ms: mean=%.3f samples=%zu (GL_TIME_ELAPSED)\n",
               gpu_ms_total / (double)gpu_samples, gpu_samples);
    } else {
        printf("gpu timer: unavailable (no GL_TIME_ELAPSED in this context)\n");
    }
    if (zcsr_gl_query_gpu_info(renderer, &info)) {
        printf("gpu: vendor_class=%d driver_class=%d renderer=%s\n",
               (int)info.vendor, (int)info.driver, info.renderer_string);
    }

    free(batch);
    free(wall_ms);
    zcsr_gl_texture_destroy(renderer, texture);
    zcsr_gl_destroy(renderer);
    free(renderer_buffer);
    zcsr_surface_destroy(surface);
    return 0;
}
