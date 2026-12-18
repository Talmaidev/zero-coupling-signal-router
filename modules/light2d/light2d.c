#include "zcsr/light2d.h"
#include "zcsr/linear_space/light2d_bridge.h"
#include "zcsr/gl_render_light2d_ext.h"
#include "zcsr/diagnostics.h"

#include <math.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <limits.h>

#define ZCSR_L2D_FIRST_TEXTURE_UNIT 4

/* MSVC's C mode does not define max_align_t in <stddef.h> under strict /std:c17; derive the
 * practical maximum alignment from fundamental types instead (the context stores only
 * pointers, floats and integers, which need at most this alignment). */
typedef union zcsr_l2d_align_probe {
    double d;
    unsigned long long u;
    void* p;
} zcsr_l2d_align_probe;
#define ZCSR_L2D_MAX_ALIGN _Alignof(zcsr_l2d_align_probe)

/* Public contract order: Albedo, Position, Normal, Emissive (HDR).
 * G0 is linear RGBA16F: the geometry pass writes linear albedo directly and
 * the composite samples it without an implicit sRGB decode. */
static const zcsr_gl_l2d_format zcsr_l2d_gbuffer_formats[4] = {
    ZCSR_GL_L2D_FORMAT_RGBA16F,
    ZCSR_GL_L2D_FORMAT_RGBA16F,
    ZCSR_GL_L2D_FORMAT_RGBA8,
    ZCSR_GL_L2D_FORMAT_RGBA16F
};

typedef enum zcsr_light2d_phase {
    ZCSR_L2D_PHASE_IDLE = 0,
    ZCSR_L2D_PHASE_GEOMETRY,
    ZCSR_L2D_PHASE_LIGHTING,
    ZCSR_L2D_PHASE_DONE
} zcsr_light2d_phase;

/* Packed per-occluder attributes mirroring zcsr_light2d_occluder (fixed
 * capacity block in the caller buffer). */
typedef struct {
    float height;
    float factor;
    float distance;
    unsigned char flags; /* bit0 reverse, bit1 self_shadow, bit2 auto_disable */
} zcsr_l2d_occluder_attr;

#define ZCSR_L2D_OCC_REVERSE    0x01u
#define ZCSR_L2D_OCC_SELF       0x02u
#define ZCSR_L2D_OCC_AUTO_OFF   0x04u

struct zcsr_light2d_ctx {
    zcsr_gl_renderer* renderer;
    zcsr_light_quality quality;
    zcsr_light_quality max_quality;
    int width;
    int height;
    zcsr_gl_l2d_target gbuffer;
    zcsr_light* lights;
    float* uniform_staging; /* [0, max_lights*4): LightData; next half: LightColor */
    size_t max_lights;
    size_t light_count;
    zcsr_light2d_phase phase;
    bool state_saved;
    zcsr_light2d_options options;
    zcsr_light2d_scene_lighting scene_lighting;
    zcsr_light2d_env_input env_input; /* minimal coordinator-selected input */
    bool env_input_bound; /* false = lighting phase fails closed */
    const zcsr_camera_2d* camera_2d;     /* caller's LIVE 2D camera, or NULL */
    const zcsr_camera_2_5d* camera_2_5d; /* caller's LIVE 2.5D camera, or NULL */
    size_t occluder_count;
    size_t max_occluders;
    size_t max_occluder_verts;
    uint8_t* occluder_verts; /* [max_occluders]: vertex counts */
    float* occluder_xy;      /* flat [max_occluders][max_occluder_verts][2] */
    zcsr_l2d_occluder_attr* occluder_attrs;
    float* mask_px;          /* [max_occluder_verts*2] scratch for one polygon */
    float* box_staging;      /* [max_occluders*8] ray-shadow AABB + height upload */
};

/* Map the minimal env input to the GPU carrier formula mode. 1 = ENV_2D,
 * 2 = ENV_2_5D. Light2D never resolves this through the environment selector;
 * the kind arrives through the coordinator's minimal input. */
static int zcsr_l2d_env_gpu_kind(const zcsr_light2d_env_input* in)
{
    switch (in->kind) {
    case ZCSR_LIGHT2D_ENV_2D: return 1;
    case ZCSR_LIGHT2D_ENV_2_5D: return 2;
    default: return 0;
    }
}

/* Read pixels-per-unit from the bound typed camera (used for world-unit ->
 * pixel distance scaling). Returns false when no matching camera is bound. */
static bool zcsr_l2d_camera_ppu(const zcsr_light2d_ctx* ctx, float* out_ppu)
{
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2D) {
        const zcsr_camera_2d* cam = ctx->camera_2d;
        if (cam == NULL) return false;
        *out_ppu = cam->px_per_unit;
        return true;
    }
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2_5D) {
        const zcsr_camera_2_5d* cam = ctx->camera_2_5d;
        if (cam == NULL) return false;
        *out_ppu = cam->px_per_unit;
        return true;
    }
    return false;
}

/* Project a ground-plane world point (wz = 0) through the bound typed camera's
 * own forward — the single camera projection source. Light2D must not rebuild
 * the affine locally.
 *
 * Per the light2d.h contract the viewport is ALWAYS the context's own
 * transactionally-resized width/height: the bound camera's view fields are
 * copied to a local and overridden with ctx->width/height before the camera
 * forward runs, so a mismatched camera viewport can never shift the center.
 * Returns false and writes nothing when no matching camera is bound or the
 * point/result is non-finite. */
static bool zcsr_l2d_ground_project(const zcsr_light2d_ctx* ctx,
                                    float wx, float wy,
                                    float* out_px, float* out_py)
{
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2D) {
        zcsr_camera_2d cam;
        if (ctx->camera_2d == NULL) return false;
        cam = *ctx->camera_2d;
        cam.view_w = ctx->width;
        cam.view_h = ctx->height;
        return zcsr_camera_2d_world_to_px(&cam, wx, wy, out_px, out_py);
    }
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2_5D) {
        zcsr_camera_2_5d cam;
        if (ctx->camera_2_5d == NULL) return false;
        cam = *ctx->camera_2_5d;
        cam.view_w = ctx->width;
        cam.view_h = ctx->height;
        return zcsr_camera_2_5d_world_to_px(&cam, wx, wy, 0.0f, out_px, out_py);
    }
    return false;
}

/* True when the bound typed camera matches the bound environment kind. */
static bool zcsr_l2d_camera_matches_env(const zcsr_light2d_ctx* ctx)
{
    if (!ctx->env_input_bound) return false;
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2D) return ctx->camera_2d != NULL;
    if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2_5D) return ctx->camera_2_5d != NULL;
    return false;
}

bool zcsr_light2d_env_input_make(zcsr_light2d_env_kind kind,
                                 zcsr_light2d_env_input* out)
{
    zcsr_light2d_env_input canonical;
    if (out == NULL) return false;
    memset(&canonical, 0, sizeof(canonical));
    switch (kind) {
    case ZCSR_LIGHT2D_ENV_2D:
        canonical.kind = ZCSR_LIGHT2D_ENV_2D;
        canonical.allow_point = true;
        canonical.allow_parallel = true;
        canonical.allow_spot = false;
        canonical.require_ray_shadows = false;
        canonical.require_normals = false;
        break;
    case ZCSR_LIGHT2D_ENV_2_5D:
        canonical.kind = ZCSR_LIGHT2D_ENV_2_5D;
        canonical.allow_point = true;
        canonical.allow_parallel = false;
        canonical.allow_spot = false;
        canonical.require_ray_shadows = true;
        canonical.require_normals = true;
        break;
    default:
        return false;
    }
    *out = canonical;
    return true;
}

bool zcsr_light2d_env_input_is_valid(const zcsr_light2d_env_input* in)
{
    if (in == NULL) return false;
    switch (in->kind) {
    case ZCSR_LIGHT2D_ENV_2D:
        return in->allow_point && in->allow_parallel && !in->allow_spot &&
               !in->require_ray_shadows && !in->require_normals;
    case ZCSR_LIGHT2D_ENV_2_5D:
        return in->allow_point && !in->allow_parallel && !in->allow_spot &&
               in->require_ray_shadows && in->require_normals;
    default:
        return false;
    }
}

bool zcsr_light2d_env_input_supported(const zcsr_light2d_env_input* in,
                                     zcsr_light_quality quality)
{
    if (!zcsr_light2d_env_input_is_valid(in)) return false;
    return quality == ZCSR_LIGHT_QUALITY_HIGH ||
           quality == ZCSR_LIGHT_QUALITY_ULTRA;
}

bool zcsr_light2d_env_input_accepts_light(const zcsr_light2d_env_input* in,
                                         const zcsr_light* light)
{
    if (in == NULL || light == NULL) return false;
    switch (in->kind) {
    case ZCSR_LIGHT2D_ENV_2D:
    case ZCSR_LIGHT2D_ENV_2_5D:
        if (light->type == ZCSR_LIGHT_POINT) return in->allow_point;
        if (light->type == ZCSR_LIGHT_PARALLEL) return in->allow_parallel;
        if (light->type == ZCSR_LIGHT_SPOT) return in->allow_spot;
        return false;
    default:
        return false;
    }
}

bool zcsr_light2d_env_kind_from_linear_env(zcsr_linear_env_id env_id,
                                          zcsr_light2d_env_kind* out)
{
    if (out == NULL) return false;
    switch (env_id) {
    case ZCSR_LINEAR_ENV_2D:
        *out = ZCSR_LIGHT2D_ENV_2D;
        return true;
    case ZCSR_LINEAR_ENV_2_5D:
        *out = ZCSR_LIGHT2D_ENV_2_5D;
        return true;
    default:
        /* 3D environments do not map onto the 2D / 2.5D Light2D contract. */
        return false;
    }
}

static bool zcsr_l2d_valid_quality(zcsr_light_quality q)
{
    return q >= ZCSR_LIGHT_QUALITY_LOW && q <= ZCSR_LIGHT_QUALITY_ULTRA;
}

/* Example preset only; these numbers are not engine ceilings. */
#define ZCSR_L2D_EXAMPLE_OCCLUDERS 64u
#define ZCSR_L2D_EXAMPLE_OCCLUDER_VERTS 16u

static size_t zcsr_l2d_preset_lights(zcsr_light_quality q)
{
    switch (q) {
    case ZCSR_LIGHT_QUALITY_LOW: return 16u;
    case ZCSR_LIGHT_QUALITY_MEDIUM: return 32u;
    case ZCSR_LIGHT_QUALITY_HIGH: return 64u;
    case ZCSR_LIGHT_QUALITY_ULTRA: return 64u;
    default: return 0u;
    }
}

void zcsr_light2d_limits_default(zcsr_light_quality preset,
                                 zcsr_light2d_limits* out)
{
    if (out == NULL) return;
    out->max_lights = zcsr_l2d_preset_lights(preset);
    out->max_occluders = ZCSR_L2D_EXAMPLE_OCCLUDERS;
    out->max_occluder_verts = ZCSR_L2D_EXAMPLE_OCCLUDER_VERTS;
}

static bool zcsr_l2d_limits_valid(const zcsr_light2d_limits* limits)
{
    if (limits == NULL || limits->max_lights == 0u) return false;
    if (limits->max_occluders == 0u) return true;
    if (limits->max_occluder_verts < 3u) return false;
    /* occluder vertex counts are stored in uint8_t */
    if (limits->max_occluder_verts > 255u) return false;
    return true;
}

static bool zcsr_l2d_quality_implemented(zcsr_light_quality q)
{
    /* Four switchable tiers, two real pipelines:
     *   LOW / MEDIUM  -> forward accumulation (no G-buffer)
     *   HIGH / ULTRA  -> G-buffer deferred
     * Capacity is caller-owned; within one pipeline the tier only selects the
     * default light/shadow buffer resolution and the ULTRA bloom default. */
    return zcsr_l2d_valid_quality(q);
}

static bool zcsr_l2d_add_size(size_t a, size_t b, size_t* out)
{
    if (out == NULL || a > SIZE_MAX - b) return false;
    *out = a + b;
    return true;
}

static bool zcsr_l2d_mul_size(size_t a, size_t b, size_t* out)
{
    if (out == NULL || (a != 0u && b > SIZE_MAX / a)) return false;
    *out = a * b;
    return true;
}

static bool zcsr_l2d_align_size(size_t value, size_t alignment, size_t* out)
{
    size_t remainder;
    size_t add;
    if (out == NULL || alignment == 0u) return false;
    remainder = value % alignment;
    if (remainder == 0u) {
        *out = value;
        return true;
    }
    add = alignment - remainder;
    return zcsr_l2d_add_size(value, add, out);
}

static bool zcsr_l2d_layout(const zcsr_light2d_limits* limits,
                            size_t* lights_offset,
                            size_t* staging_offset,
                            size_t* occluders_offset,
                            size_t* occluder_xy_offset,
                            size_t* occluder_attrs_offset,
                            size_t* mask_px_offset,
                            size_t* box_staging_offset,
                            size_t* inner_bytes)
{
    size_t offset;
    size_t bytes;
    size_t staging_floats;
    size_t staging_bytes;
    const size_t light_alignment = _Alignof(zcsr_light);
    const size_t float_alignment = _Alignof(float);
    const size_t attr_alignment = _Alignof(zcsr_l2d_occluder_attr);

    if (!zcsr_l2d_limits_valid(limits)) return false;
    if (!zcsr_l2d_align_size(sizeof(struct zcsr_light2d_ctx),
                             light_alignment, &offset)) return false;
    if (lights_offset != NULL) *lights_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_lights, sizeof(zcsr_light), &bytes)) return false;
    if (!zcsr_l2d_add_size(offset, bytes, &offset)) return false;
    if (!zcsr_l2d_align_size(offset, float_alignment, &offset)) return false;
    if (staging_offset != NULL) *staging_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_lights, 8u, &staging_floats)) return false;
    if (!zcsr_l2d_mul_size(staging_floats, sizeof(float), &staging_bytes)) return false;
    if (!zcsr_l2d_add_size(offset, staging_bytes, &offset)) return false;

    /* occluder block: vertex counts, flat polygon coordinates, attributes */
    if (occluders_offset != NULL) *occluders_offset = offset;
    if (!zcsr_l2d_add_size(offset, limits->max_occluders, &offset)) return false;
    if (!zcsr_l2d_align_size(offset, float_alignment, &offset)) return false;
    if (occluder_xy_offset != NULL) *occluder_xy_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_occluders, limits->max_occluder_verts, &bytes)) return false;
    if (!zcsr_l2d_mul_size(bytes, 2u, &bytes)) return false;
    if (!zcsr_l2d_mul_size(bytes, sizeof(float), &bytes)) return false;
    if (!zcsr_l2d_add_size(offset, bytes, &offset)) return false;
    if (!zcsr_l2d_align_size(offset, attr_alignment, &offset)) return false;
    if (occluder_attrs_offset != NULL) *occluder_attrs_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_occluders,
                           sizeof(zcsr_l2d_occluder_attr), &bytes)) return false;
    if (!zcsr_l2d_add_size(offset, bytes, &offset)) return false;

    /* one-polygon pixel scratch, then the ray-shadow upload block */
    if (!zcsr_l2d_align_size(offset, float_alignment, &offset)) return false;
    if (mask_px_offset != NULL) *mask_px_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_occluder_verts, 2u, &bytes)) return false;
    if (!zcsr_l2d_mul_size(bytes, sizeof(float), &bytes)) return false;
    if (!zcsr_l2d_add_size(offset, bytes, &offset)) return false;
    if (!zcsr_l2d_align_size(offset, float_alignment, &offset)) return false;
    if (box_staging_offset != NULL) *box_staging_offset = offset;
    if (!zcsr_l2d_mul_size(limits->max_occluders, 8u, &bytes)) return false;
    if (!zcsr_l2d_mul_size(bytes, sizeof(float), &bytes)) return false;
    if (!zcsr_l2d_add_size(offset, bytes, &offset)) return false;

    if (inner_bytes != NULL) *inner_bytes = offset;
    return true;
}

size_t zcsr_light2d_buffer_bytes_required_ex(const zcsr_light2d_limits* limits)
{
    size_t inner_bytes;
    size_t total;
    const size_t alignment_slack = ZCSR_L2D_MAX_ALIGN - 1u;

    if (!zcsr_l2d_layout(limits, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                         &inner_bytes)) return 0u;
    if (!zcsr_l2d_add_size(inner_bytes, alignment_slack, &total)) return 0u;
    return total;
}

size_t zcsr_light2d_buffer_bytes_required(zcsr_light_quality max_quality)
{
    zcsr_light2d_limits limits;
    zcsr_light2d_limits_default(max_quality, &limits);
    return zcsr_light2d_buffer_bytes_required_ex(&limits);
}

static bool zcsr_l2d_validate_light(const zcsr_light* light)
{
    if (light == NULL) return false;
    if (light->type != ZCSR_LIGHT_POINT &&
        light->type != ZCSR_LIGHT_PARALLEL &&
        light->type != ZCSR_LIGHT_SPOT) return false;
    if (!isfinite(light->x) || !isfinite(light->y) || !isfinite(light->height) ||
        !isfinite(light->radius) || !isfinite(light->decay) ||
        !isfinite(light->dir_x) || !isfinite(light->dir_y) || !isfinite(light->dir_z) ||
        !isfinite(light->inner_angle) || !isfinite(light->outer_angle) ||
        !isfinite(light->r) || !isfinite(light->g) ||
        !isfinite(light->b) || !isfinite(light->a)) return false;
    if (light->r < 0.0f || light->g < 0.0f || light->b < 0.0f || light->a < 0.0f) return false;
    if (light->decay < 0.0f) return false;
    /* Radius measures radial falloff; PARALLEL has no falloff and ignores
     * radius/position per the light2d.h contract, so its radius may stay zero. */
    if (light->type != ZCSR_LIGHT_PARALLEL && light->radius <= 0.0f) return false;
    if (light->type == ZCSR_LIGHT_PARALLEL || light->type == ZCSR_LIGHT_SPOT) {
        const float d2 = light->dir_x * light->dir_x + light->dir_y * light->dir_y +
                         light->dir_z * light->dir_z;
        if (d2 < 1e-12f) return false; /* zero-length direction is meaningless */
    }
    if (light->type == ZCSR_LIGHT_SPOT) {
        /* cone radians: non-negative, inner no wider than outer, within pi/2. */
        if (light->inner_angle < 0.0f || light->outer_angle < 0.0f) return false;
        if (light->inner_angle > light->outer_angle) return false;
        if (light->outer_angle > 1.5707963f) return false;
    }
    return true;
}

static void zcsr_l2d_finish_failed_pass(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return;
    if (ctx->state_saved) {
        (void)zcsr_gl_l2d_state_pop(ctx->renderer);
        ctx->state_saved = false;
    }
    ctx->light_count = 0u;
    ctx->phase = ZCSR_L2D_PHASE_DONE;
}

zcsr_light2d_ctx* zcsr_light2d_create(zcsr_gl_renderer* renderer,
                                      zcsr_light_quality initial_quality,
                                      zcsr_light_quality max_quality,
                                      int width,
                                      int height,
                                      void* buffer,
                                      size_t bytes)
{
    zcsr_light2d_limits limits;
    zcsr_light2d_limits_default(max_quality, &limits);
    if (limits.max_lights == 0u) return NULL;
    return zcsr_light2d_create_ex(renderer, initial_quality, max_quality,
                                  &limits, width, height, buffer, bytes);
}

zcsr_light2d_ctx* zcsr_light2d_create_ex(zcsr_gl_renderer* renderer,
                                         zcsr_light_quality initial_quality,
                                         zcsr_light_quality max_quality,
                                         const zcsr_light2d_limits* limits,
                                         int width,
                                         int height,
                                         void* buffer,
                                         size_t bytes)
{
    size_t required;
    size_t lights_offset;
    size_t staging_offset;
    size_t occluders_offset;
    size_t occluder_xy_offset;
    size_t occluder_attrs_offset;
    size_t mask_px_offset;
    size_t box_staging_offset;
    size_t inner_bytes;
    size_t skip;
    size_t alignment;
    uintptr_t address;
    uint8_t* aligned_buffer;
    struct zcsr_light2d_ctx* ctx;

    if (renderer == NULL || buffer == NULL || width <= 0 || height <= 0) return NULL;
    if (!zcsr_l2d_valid_quality(initial_quality) || !zcsr_l2d_valid_quality(max_quality)) return NULL;
    if (initial_quality > max_quality) return NULL;
    if (!zcsr_l2d_quality_implemented(initial_quality)) return NULL;
    if (!zcsr_l2d_limits_valid(limits)) return NULL;
    required = zcsr_light2d_buffer_bytes_required_ex(limits);
    if (required == 0u || bytes < required) return NULL;

    if (!zcsr_l2d_layout(limits, &lights_offset, &staging_offset,
                         &occluders_offset, &occluder_xy_offset,
                         &occluder_attrs_offset, &mask_px_offset,
                         &box_staging_offset, &inner_bytes)) return NULL;

    alignment = ZCSR_L2D_MAX_ALIGN;
    address = (uintptr_t)buffer;
    skip = (size_t)((alignment - (address % alignment)) % alignment);
    if (skip > bytes || inner_bytes > bytes - skip) return NULL;
    aligned_buffer = (uint8_t*)buffer + skip;
    ctx = (struct zcsr_light2d_ctx*)aligned_buffer;
    memset(ctx, 0, sizeof(*ctx));

    ctx->renderer = renderer;
    ctx->quality = initial_quality;
    ctx->max_quality = max_quality;
    ctx->width = width;
    ctx->height = height;
    ctx->max_lights = limits->max_lights;
    ctx->max_occluders = limits->max_occluders;
    ctx->max_occluder_verts = limits->max_occluder_verts;
    ctx->lights = (zcsr_light*)(aligned_buffer + lights_offset);
    ctx->uniform_staging = (float*)(void*)(aligned_buffer + staging_offset);
    ctx->gbuffer = ZCSR_GL_L2D_TARGET_INVALID;
    ctx->phase = ZCSR_L2D_PHASE_IDLE;
    ctx->options.shadows = true;
    ctx->options.normals = true;
    ctx->options.gain = 1.0f;
    ctx->options.light_scale_pct = 50;
    ctx->options.bloom = false;
    ctx->options.ray_shadows = false;
    zcsr_light2d_scene_lighting_default(&ctx->scene_lighting);
    /* ULTRA 起始档：默认全分辨率光/影缓冲 + bloom（与 set_quality 的切档默认一致） */
    if (initial_quality == ZCSR_LIGHT_QUALITY_ULTRA) {
        ctx->options.light_scale_pct = 100;
        ctx->options.bloom = true;
    }
    ctx->camera_2d = NULL;
    ctx->camera_2_5d = NULL;
    ctx->occluder_count = 0u;
    ctx->occluder_verts = aligned_buffer + occluders_offset;
    ctx->occluder_xy = (float*)(void*)(aligned_buffer + occluder_xy_offset);
    ctx->occluder_attrs = (zcsr_l2d_occluder_attr*)(void*)
        (aligned_buffer + occluder_attrs_offset);
    ctx->mask_px = (float*)(void*)(aligned_buffer + mask_px_offset);
    ctx->box_staging = (float*)(void*)(aligned_buffer + box_staging_offset);

    if (max_quality >= ZCSR_LIGHT_QUALITY_HIGH) {
        zcsr_gl_capabilities caps;
        if (!zcsr_gl_query_capabilities(renderer, &caps)) {
            ZCSR_LOG_ERROR("light2d", "capability query unavailable; deferred path rejected");
            memset(ctx, 0, sizeof(*ctx));
            return NULL;
        }
        if (!(caps.core_33 || caps.gles3) || !caps.float_color_buffer || !caps.mrt4) {
            ZCSR_LOG_ERROR("light2d",
                           "deferred path requires GL3.3/GLES3 + RGBA16F color + MRT4 "
                           "(core33=%s gles3=%s float_color=%s mrt4=%s); "
                           "use LOW/MEDIUM path A instead",
                           caps.core_33 ? "yes" : "no",
                           caps.gles3 ? "yes" : "no",
                           caps.float_color_buffer ? "yes" : "no",
                           caps.mrt4 ? "yes" : "no");
            memset(ctx, 0, sizeof(*ctx));
            return NULL;
        }
        if (!zcsr_gl_l2d_target_create(renderer, width, height,
                                       zcsr_l2d_gbuffer_formats, 4u,
                                       &ctx->gbuffer) ||
            ctx->gbuffer == ZCSR_GL_L2D_TARGET_INVALID) {
            if (ctx->gbuffer != ZCSR_GL_L2D_TARGET_INVALID) {
                zcsr_gl_l2d_target_destroy(renderer, ctx->gbuffer);
            }
            memset(ctx, 0, sizeof(*ctx));
            return NULL;
        }
    }
    return ctx;
}

void zcsr_light2d_destroy(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return;
    if (ctx->state_saved) {
        (void)zcsr_gl_l2d_state_pop(ctx->renderer);
        ctx->state_saved = false;
    }
    if (ctx->gbuffer != ZCSR_GL_L2D_TARGET_INVALID) {
        zcsr_gl_l2d_target_destroy(ctx->renderer, ctx->gbuffer);
        ctx->gbuffer = ZCSR_GL_L2D_TARGET_INVALID;
    }
    memset(ctx, 0, sizeof(*ctx));
}

bool zcsr_light2d_resize(zcsr_light2d_ctx* ctx, int width, int height)
{
    if (ctx == NULL || width <= 0 || height <= 0) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (width == ctx->width && height == ctx->height) return true;
    if (ctx->gbuffer != ZCSR_GL_L2D_TARGET_INVALID) {
        if (!zcsr_gl_l2d_target_resize(ctx->renderer, ctx->gbuffer, width, height)) return false;
    }
    ctx->width = width;
    ctx->height = height;
    return true;
}

bool zcsr_light2d_set_quality(zcsr_light2d_ctx* ctx, zcsr_light_quality quality)
{
    if (ctx == NULL || !zcsr_l2d_valid_quality(quality)) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (ctx->env_input_bound &&
        quality != ZCSR_LIGHT_QUALITY_HIGH &&
        quality != ZCSR_LIGHT_QUALITY_ULTRA) {
        return false;
    }
    if (quality > ctx->max_quality || !zcsr_l2d_quality_implemented(quality)) return false;
    if ((quality == ZCSR_LIGHT_QUALITY_HIGH || quality == ZCSR_LIGHT_QUALITY_ULTRA)
        && ctx->gbuffer == ZCSR_GL_L2D_TARGET_INVALID) return false;
    ctx->quality = quality;
    ctx->light_count = 0u;
    /* 切到 ULTRA 时把重开销项提到该档默认：全分辨率光/影缓冲 + bloom。
     * 切回其它档不主动回退，避免覆盖调用方 set_options 的结果。 */
    if (quality == ZCSR_LIGHT_QUALITY_ULTRA) {
        ctx->options.light_scale_pct = 100;
        ctx->options.bloom = true;
    }
    return true;
}

bool zcsr_light2d_begin_geometry(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    ctx->light_count = 0u;
    ctx->phase = ZCSR_L2D_PHASE_GEOMETRY;

    if (ctx->quality == ZCSR_LIGHT_QUALITY_HIGH || ctx->quality == ZCSR_LIGHT_QUALITY_ULTRA) {
        if (ctx->gbuffer == ZCSR_GL_L2D_TARGET_INVALID ||
            !zcsr_gl_l2d_state_push(ctx->renderer)) {
            ctx->phase = ZCSR_L2D_PHASE_DONE;
            return false;
        }
        ctx->state_saved = true;
        if (!zcsr_gl_l2d_gbuffer_begin(ctx->renderer, ctx->gbuffer,
                                       ctx->width, ctx->height)) {
            zcsr_l2d_finish_failed_pass(ctx);
            return false;
        }
    }
    return true;
}

bool zcsr_light2d_begin_lighting(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL || ctx->phase != ZCSR_L2D_PHASE_GEOMETRY) return false;
    /* Fail closed: the coordinator-selected input and its matching camera
     * must be explicitly bound before the lighting phase. There is no
     * built-in fallback formula to fall back to. */
    if (!zcsr_l2d_camera_matches_env(ctx)) {
        ctx->phase = ZCSR_L2D_PHASE_DONE;
        return false;
    }

    if (ctx->quality == ZCSR_LIGHT_QUALITY_LOW || ctx->quality == ZCSR_LIGHT_QUALITY_MEDIUM) {
        if (!zcsr_gl_l2d_state_push(ctx->renderer)) {
            ctx->phase = ZCSR_L2D_PHASE_DONE;
            return false;
        }
        ctx->state_saved = true;
    } else if (ctx->quality == ZCSR_LIGHT_QUALITY_HIGH || ctx->quality == ZCSR_LIGHT_QUALITY_ULTRA) {
        if (!zcsr_gl_l2d_bind_default_target(ctx->renderer, ctx->width, ctx->height) ||
            !zcsr_gl_l2d_bind_target_textures(ctx->renderer, ctx->gbuffer,
                                              ZCSR_L2D_FIRST_TEXTURE_UNIT)) {
            zcsr_l2d_finish_failed_pass(ctx);
            return false;
        }
    } else {
        ctx->phase = ZCSR_L2D_PHASE_DONE;
        return false;
    }

    ctx->phase = ZCSR_L2D_PHASE_LIGHTING;
    return true;
}

bool zcsr_light2d_add_light(zcsr_light2d_ctx* ctx, const zcsr_light* light)
{
    if (ctx == NULL || ctx->phase != ZCSR_L2D_PHASE_LIGHTING) return false;
    if (!zcsr_l2d_validate_light(light)) return false;
    if (ctx->env_input_bound &&
        !zcsr_light2d_env_input_accepts_light(&ctx->env_input, light)) {
        return false;
    }
    if (ctx->light_count >= ctx->max_lights) {
        ZCSR_LOG_WARN("light2d", "light storage full (%zu); add rejected",
                      ctx->max_lights);
        return false;
    }
    ctx->lights[ctx->light_count] = *light;
    ++ctx->light_count;
    return true;
}

bool zcsr_light2d_clear_lights(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    ctx->light_count = 0u;
    return true;
}

bool zcsr_light2d_set_scene_lighting(zcsr_light2d_ctx* ctx,
                                  const zcsr_light2d_scene_lighting* scene_lighting)
{
    if (ctx == NULL || scene_lighting == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (!zcsr_light2d_scene_lighting_is_valid(scene_lighting)) return false;
    ctx->scene_lighting = *scene_lighting;
    return true;
}

void zcsr_light2d_get_scene_lighting(const zcsr_light2d_ctx* ctx,
                                  zcsr_light2d_scene_lighting* out)
{
    if (out == NULL) return;
    if (ctx == NULL) {
        zcsr_light2d_scene_lighting_default(out);
        return;
    }
    *out = ctx->scene_lighting;
}

bool zcsr_light2d_set_env_input(zcsr_light2d_ctx* ctx,
                                const zcsr_light2d_env_input* in)
{
    int gpu_kind;
    if (ctx == NULL || in == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (!zcsr_light2d_env_input_is_valid(in)) return false;
    if (!zcsr_light2d_env_input_supported(in, ctx->quality)) return false;
    /* Rebinding the environment resets the camera association: a camera bound
     * for the previous kind no longer applies, and a matching camera must be
     * set again before lighting. Pairing is enforced by the match check in
     * begin_lighting. */
    ctx->camera_2d = NULL;
    ctx->camera_2_5d = NULL;
    gpu_kind = zcsr_l2d_env_gpu_kind(in);
    if (gpu_kind == 0 || !zcsr_gl_l2d_set_light_env_kind(ctx->renderer, gpu_kind)) {
        return false;
    }
    ctx->env_input = *in;
    ctx->env_input_bound = true;
    if (in->kind == ZCSR_LIGHT2D_ENV_2D) {
        ctx->options.ray_shadows = false;
        ctx->options.normals = false;
    } else if (in->kind == ZCSR_LIGHT2D_ENV_2_5D) {
        ctx->options.ray_shadows = true;
        ctx->options.normals = true;
    }
    return true;
}

void zcsr_light2d_get_env_input(const zcsr_light2d_ctx* ctx,
                                zcsr_light2d_env_input* out)
{
    if (out == NULL) return;
    if (ctx == NULL) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = ctx->env_input;
}

bool zcsr_light2d_set_options(zcsr_light2d_ctx* ctx, const zcsr_light2d_options* options)
{
    if (ctx == NULL || options == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (!isfinite(options->gain) || options->gain < 0.0f) return false;
    if (options->light_scale_pct != 25 && options->light_scale_pct != 50 &&
        options->light_scale_pct != 100) return false;
    if (ctx->env_input_bound) {
        if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2D &&
            (options->ray_shadows || options->normals)) return false;
        if (ctx->env_input.kind == ZCSR_LIGHT2D_ENV_2_5D &&
            (!options->ray_shadows || !options->normals)) return false;
    }
    ctx->options = *options;
    return true;
}

void zcsr_light2d_get_options(const zcsr_light2d_ctx* ctx, zcsr_light2d_options* out)
{
    if (out == NULL) return;
    if (ctx == NULL) {
        zcsr_light2d_options defaults;
        defaults.shadows = true;
        defaults.normals = true;
        defaults.gain = 1.0f;
        defaults.light_scale_pct = 50;
        defaults.bloom = false;
        defaults.ray_shadows = false;
        *out = defaults;
        return;
    }
    *out = ctx->options;
}

bool zcsr_light2d_set_camera_2d(zcsr_light2d_ctx* ctx,
                               const zcsr_camera_2d* camera)
{
    if (ctx == NULL || camera == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (!isfinite(camera->center_x) || !isfinite(camera->center_y)) return false;
    if (!isfinite(camera->px_per_unit) || camera->px_per_unit <= 0.0f) return false;
    if (ctx->env_input_bound &&
        ctx->env_input.kind != ZCSR_LIGHT2D_ENV_2D) return false;
    /* stores the LIVE pointer: pan/zoom edits apply next frame, no re-set */
    ctx->camera_2d = camera;
    ctx->camera_2_5d = NULL;
    return true;
}

bool zcsr_light2d_set_camera_2_5d(zcsr_light2d_ctx* ctx,
                                 const zcsr_camera_2_5d* camera)
{
    if (ctx == NULL || camera == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (!isfinite(camera->center_x) || !isfinite(camera->center_y)) return false;
    if (!isfinite(camera->px_per_unit) || camera->px_per_unit <= 0.0f) return false;
    if (ctx->env_input_bound &&
        ctx->env_input.kind != ZCSR_LIGHT2D_ENV_2_5D) return false;
    /* stores the LIVE pointer: pan/zoom edits apply next frame, no re-set */
    ctx->camera_2_5d = camera;
    ctx->camera_2d = NULL;
    return true;
}

const zcsr_camera_2d* zcsr_light2d_get_camera_2d(const zcsr_light2d_ctx* ctx)
{
    return (ctx == NULL) ? NULL : ctx->camera_2d;
}

const zcsr_camera_2_5d* zcsr_light2d_get_camera_2_5d(const zcsr_light2d_ctx* ctx)
{
    return (ctx == NULL) ? NULL : ctx->camera_2_5d;
}

zcsr_gl_l2d_target zcsr_light2d_gbuffer_handle(const zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return ZCSR_GL_L2D_TARGET_INVALID;
    return ctx->gbuffer;
}

bool zcsr_light2d_add_occluder(zcsr_light2d_ctx* ctx, const zcsr_light2d_occluder* occluder)
{
    size_t i;
    float* dst;
    zcsr_l2d_occluder_attr* attr;
    if (ctx == NULL || occluder == NULL || occluder->xy == NULL) return false;
    if (ctx->phase != ZCSR_L2D_PHASE_IDLE && ctx->phase != ZCSR_L2D_PHASE_DONE) return false;
    if (occluder->count < 3u || occluder->count > ctx->max_occluder_verts) return false;
    if (ctx->occluder_count >= ctx->max_occluders) {
        ZCSR_LOG_WARN("light2d", "occluder storage full (%zu); add rejected",
                      ctx->max_occluders);
        return false;
    }
    for (i = 0u; i < occluder->count * 2u; ++i) {
        if (!isfinite(occluder->xy[i])) return false;
    }
    if (!isfinite(occluder->height) || !isfinite(occluder->factor) ||
        !isfinite(occluder->distance)) return false;
    if (occluder->factor <= 0.0f || occluder->factor > 1.0f) return false;
    dst = ctx->occluder_xy +
        ctx->occluder_count * ctx->max_occluder_verts * 2u;
    for (i = 0u; i < occluder->count * 2u; ++i) dst[i] = occluder->xy[i];
    ctx->occluder_verts[ctx->occluder_count] = (uint8_t)occluder->count;
    attr = &ctx->occluder_attrs[ctx->occluder_count];
    attr->height = occluder->height;
    attr->factor = occluder->factor;
    attr->distance = occluder->distance;
    attr->flags = (unsigned char)
        ((occluder->reverse ? ZCSR_L2D_OCC_REVERSE : 0u) |
         (occluder->self_shadow ? ZCSR_L2D_OCC_SELF : 0u) |
         (occluder->auto_disable ? ZCSR_L2D_OCC_AUTO_OFF : 0u));
    ++ctx->occluder_count;
    return true;
}

void zcsr_light2d_clear_occluders(zcsr_light2d_ctx* ctx)
{
    if (ctx == NULL) return;
    ctx->occluder_count = 0u;
}

static bool zcsr_l2d_draw_low(zcsr_light2d_ctx* ctx)
{
    size_t i;
    bool ok = true;

    if (!zcsr_gl_l2d_set_program(ctx->renderer, ZCSR_GL_L2D_PROGRAM_RADIAL) ||
        !zcsr_gl_l2d_set_blend_mode(ctx->renderer, ZCSR_GL_L2D_BLEND_ADDITIVE)) {
        return false;
    }
    for (i = 0u; i < ctx->light_count; ++i) {
        const zcsr_light* light = &ctx->lights[i];
        float qx = light->x - light->radius;
        float qy = light->y - light->radius;
        float qsize = light->radius * 2.0f;
        bool light_ok = true;
        /* parallel lights have no radial quad — HIGH quality only */
        if (light->type != ZCSR_LIGHT_POINT) continue;
        /* Derived quad coords can overflow to infinity even from finite inputs; reject the
         * pass explicitly instead of feeding GL non-finite geometry. */
        if (!isfinite(qx) || !isfinite(qy) || !isfinite(qsize)) return false;
        light_ok = zcsr_gl_l2d_uniform_1f(ctx->renderer, "u_Radius", light->radius) && light_ok;
        light_ok = zcsr_gl_l2d_uniform_1f(ctx->renderer, "u_Decay", light->decay) && light_ok;
        light_ok = zcsr_gl_l2d_uniform_4f(ctx->renderer, "u_LightColor",
                                          light->r, light->g, light->b, light->a) && light_ok;
        if (!light_ok || !zcsr_gl_l2d_draw_quad(ctx->renderer, qx, qy, qsize, qsize)) {
            ok = false;
        }
    }
    return ok;
}

/* Renders every occluder into the current shadow mask with the reference
 * engine's Block/Wall/Self semantics: per-occluder height gating, finite
 * extrusion bands, reverse extrusion, self-shadow fills. Point lights select
 * back-facing edges by the winding-independent centroid test and extrude
 * radially; parallel lights select edges facing away from the travel
 * direction and extrude along it. Everything is projected to pixels through
 * the camera first. */
static void zcsr_l2d_emit_occluders(zcsr_light2d_ctx* ctx,
                                    const zcsr_light* light,
                                    float lx_px, float ly_px,
                                    float dir_x, float dir_y,
                                    float dir3_z,
                                    float shadow_length_scale)
{
    float ppu;
    const int parallel = (light->type == ZCSR_LIGHT_PARALLEL) ? 1 : 0;
    size_t o, j;
    if (!zcsr_l2d_camera_ppu(ctx, &ppu)) return;
    for (o = 0u; o < ctx->occluder_count; ++o) {
        const float* poly = ctx->occluder_xy +
            o * ctx->max_occluder_verts * 2u;
        const zcsr_l2d_occluder_attr* attr = &ctx->occluder_attrs[o];
        const unsigned int n = ctx->occluder_verts[o];
        const int reverse = (attr->flags & ZCSR_L2D_OCC_REVERSE) ? 1 : 0;
        float cx = 0.0f;
        float cy = 0.0f;
        float dist_px;
        /* distance: world units -> px; <= 0 means the infinite wedge.
         * Parallel lights derive the ground shadow length from the vertical
         * component of the travel direction: L = height * |dir_xy| / |dir_z|.
         * A per-occluder explicit distance still wins (wall-style bands). */
        if (attr->distance > 0.0f) {
            dist_px = attr->distance * ppu;
        } else if (parallel) {
            dist_px = zcsr_light2d_parallel_shadow_length_px(
                attr->height, dir_x, dir_y, dir3_z,
                shadow_length_scale, ppu);
            if (dist_px <= 0.0f) continue; /* zero-height/scale casts no band */
        } else {
            dist_px = 100000.0f;
        }

        /* auto_disable: an occluder at/above the light's height is lit and
         * casts nothing (reference light_is_above_block). */
        if ((attr->flags & ZCSR_L2D_OCC_AUTO_OFF) && attr->height >= light->height) {
            continue;
        }

        for (j = 0u; j < (size_t)n; ++j) {
            cx += poly[j * 2u];
            cy += poly[j * 2u + 1u];
        }
        cx /= (float)n;
        cy /= (float)n;

        if (attr->flags & ZCSR_L2D_OCC_SELF) {
            /* SelfShadow: cover the polygon itself while the light is ABOVE
             * the occluder (or always when auto_disable is off). */
            const int covered = (attr->flags & ZCSR_L2D_OCC_AUTO_OFF)
                ? (light->height > attr->height) : 1;
            if (covered) {
                float* pxs = ctx->mask_px;
                int all_ok = 1;
                for (j = 0u; j < (size_t)n; ++j) {
                    float ax, ay;
                    if (!zcsr_l2d_ground_project(ctx,
                                                  poly[j * 2u],
                                                  poly[j * 2u + 1u],
                                                  &ax, &ay)) {
                        all_ok = 0;
                        break;
                    }
                    pxs[j * 2u] = ax;
                    pxs[j * 2u + 1u] = ay;
                }
                if (all_ok) {
                    (void)zcsr_gl_l2d_shadow_fill(ctx->renderer, pxs,
                                                  (size_t)n, attr->factor);
                }
            }
            continue;
        }

        for (j = 0u; j < (size_t)n; ++j) {
            const size_t k = (j + 1u) % (size_t)n;
            float ax, ay, bx, by;
            float nx, ny;
            int emit;
            if (!zcsr_l2d_ground_project(ctx, poly[j * 2u], poly[j * 2u + 1u],
                                         &ax, &ay)) continue;
            if (!zcsr_l2d_ground_project(ctx, poly[k * 2u], poly[k * 2u + 1u],
                                         &bx, &by)) continue;
            nx = -(by - ay);
            ny = bx - ax;
            if (parallel) {
                /* edge normal vs the travel direction: facing away casts */
                const float d = nx * dir_x + ny * dir_y;
                emit = reverse ? (d < 0.0f) : (d > 0.0f);
            } else {
                float gx, gy;
                float sc, sl;
                if (!zcsr_l2d_ground_project(ctx, cx, cy, &gx, &gy)) continue;
                sc = nx * (gx - ax) + ny * (gy - ay);
                sl = nx * (lx_px - ax) + ny * (ly_px - ay);
                emit = reverse ? (sc * sl > 0.0f) : (sc * sl < 0.0f);
            }
            if (emit) {
                (void)zcsr_gl_l2d_shadow_edge(ctx->renderer, ax, ay, bx, by,
                                              attr->factor, reverse, dist_px);
            }
        }
    }
}

static float zcsr_l2d_parallel_shadow_max_px(const zcsr_light2d_ctx* ctx,
                                             float dir3_z,
                                             float shadow_length_scale,
                                             float ppu)
{
    const float horizontal =
        sqrtf(fmaxf(0.0f, 1.0f - dir3_z * dir3_z));
    float max_px = 1.0f;
    size_t i;
    if (fabsf(dir3_z) <= 1e-6f) return 100000.0f;
    for (i = 0u; i < ctx->occluder_count; ++i) {
        const zcsr_l2d_occluder_attr* attr = &ctx->occluder_attrs[i];
        float candidate;
        if (attr->distance > 0.0f) {
            candidate = attr->distance * ppu;
        } else {
            candidate = zcsr_light2d_parallel_shadow_length_px(
                attr->height, horizontal, 0.0f, dir3_z,
                shadow_length_scale, ppu);
        }
        if (candidate > max_px) max_px = candidate;
    }
    return max_px;
}

static bool zcsr_l2d_draw_high(zcsr_light2d_ctx* ctx)
{
    /* World-unit falloff uses the reference tile scale; the shader's radial
     * 1/(dist+1) needs no separate distance-scale upload. */
    float ppu;
    if (!zcsr_l2d_camera_ppu(ctx, &ppu)) return false;
    int scale = ctx->options.light_scale_pct;
    /* Widen before multiplying: width is an int up to INT_MAX and scale is
     * 25/50/100, so the unscaled product can overflow int. The quotient is
     * <= INT_MAX again because scale <= 100. */
    int buf_w = (int)(((int64_t)ctx->width * (int64_t)scale) / 100);
    int buf_h = (int)(((int64_t)ctx->height * (int64_t)scale) / 100);
    size_t i;
    bool ok = true;

    if (buf_w <= 0) buf_w = 1;
    if (buf_h <= 0) buf_h = 1;

    if (!zcsr_gl_l2d_set_light_env_kind(
            ctx->renderer, zcsr_l2d_env_gpu_kind(&ctx->env_input))) {
        return false;
    }

    /* Light accumulation: one additive pass per light at the reduced buffer scale.
     * Shadow-casting lights render their mask first; shadow_end leaves it bound on
     * unit 8 for the immediately following light_emit. */
    if (!zcsr_gl_l2d_lightbuf_begin(ctx->renderer, buf_w, buf_h,
                                    ctx->width, ctx->height,
                                    ctx->options.gain, ppu,
                                    ctx->options.normals ? 1 : 0)) {
        return false;
    }

    /* ray_shadows: upload every occluder as footprint AABB + height (2 vec4
     * each) and let the light shader run the per-pixel segment-vs-prism test;
     * the 2D extrusion mask is bypassed. The texture capacity is
     * ctx->max_occluders, not an engine constant. */
    if (ctx->options.ray_shadows && ctx->occluder_count > 0u) {
        size_t box_count = 0u;
        size_t v;
        for (i = 0u; i < ctx->occluder_count; ++i) {
            const float* poly = ctx->occluder_xy +
                i * ctx->max_occluder_verts * 2u;
            const unsigned int n = ctx->occluder_verts[i];
            float min_x = poly[0];
            float min_y = poly[1];
            float max_x = poly[0];
            float max_y = poly[1];
            for (v = 1u; v < (size_t)n; ++v) {
                if (poly[v * 2u] < min_x) min_x = poly[v * 2u];
                if (poly[v * 2u] > max_x) max_x = poly[v * 2u];
                if (poly[v * 2u + 1u] < min_y) min_y = poly[v * 2u + 1u];
                if (poly[v * 2u + 1u] > max_y) max_y = poly[v * 2u + 1u];
            }
            ctx->box_staging[box_count * 8u + 0u] = min_x;
            ctx->box_staging[box_count * 8u + 1u] = min_y;
            ctx->box_staging[box_count * 8u + 2u] = max_x;
            ctx->box_staging[box_count * 8u + 3u] = max_y;
            ctx->box_staging[box_count * 8u + 4u] = ctx->occluder_attrs[i].height;
            ctx->box_staging[box_count * 8u + 5u] = 0.0f;
            ctx->box_staging[box_count * 8u + 6u] = 0.0f;
            ctx->box_staging[box_count * 8u + 7u] = 0.0f;
            ++box_count;
        }
        if (!zcsr_gl_l2d_set_ray_boxes(ctx->renderer, ctx->box_staging,
                                       box_count, ctx->max_occluders)) {
            return false;
        }
    }
    if (!zcsr_gl_l2d_uniform_1i(ctx->renderer, "u_ray_shadows",
                                (ctx->options.ray_shadows &&
                                 ctx->occluder_count > 0u) ? 1 : 0)) {
        return false;
    }

    {
        zcsr_light sun_light;
        const bool has_sun = zcsr_light2d_sun_to_light(&ctx->scene_lighting.sun,
                                                       &sun_light);
        const size_t total = ctx->light_count + (has_sun ? 1u : 0u);
        for (i = 0u; i < total; ++i) {
            const bool from_scene_lighting = (i >= ctx->light_count);
            const zcsr_light* light = from_scene_lighting
                ? &sun_light : &ctx->lights[i];
            const float shadow_scale = from_scene_lighting
                ? ctx->scene_lighting.sun.shadow_length_scale : 1.0f;
            const bool cast_shadow = from_scene_lighting
                ? ctx->scene_lighting.sun.cast_shadow : true;
            const int parallel = (light->type == ZCSR_LIGHT_PARALLEL) ? 1 : 0;
            const int spot = (light->type == ZCSR_LIGHT_SPOT) ? 1 : 0;
            float px, py;
            if (!zcsr_l2d_ground_project(ctx, light->x, light->y, &px, &py)) continue;
            float dir_x = 0.0f;
            float dir_y = 0.0f;
            float dir3_x = 0.0f;
            float dir3_y = 0.0f;
            float dir3_z = 1.0f;
            float max_shadow_px = 100000.0f;
            zcsr_gl_l2d_light_draw draw;
            int use_shadow = 0;

            if (parallel) {
                const float len3 = sqrtf(light->dir_x * light->dir_x +
                                         light->dir_y * light->dir_y +
                                         light->dir_z * light->dir_z);
                /* Mirror the spot-branch guard: a zero-length direction keeps
                 * the default (0,0,1) vector instead of dividing by zero. The
                 * upstream validator already rejects d2 < 1e-12; this is defense
                 * in depth against a future bypass. */
                if (len3 > 1e-6f) {
                    dir3_x = light->dir_x / len3;
                    dir3_y = light->dir_y / len3;
                    dir3_z = light->dir_z / len3;
                }
                /* shadow extrusion follows the in-plane projection */
                dir_x = dir3_x;
                dir_y = dir3_y;
                {
                    const float len2 = sqrtf(dir_x * dir_x + dir_y * dir_y);
                    if (len2 > 1e-6f) {
                        dir_x /= len2;
                        dir_y /= len2;
                    } else {
                        dir_x = 0.0f;
                        dir_y = 0.0f;
                    }
                }
                max_shadow_px = zcsr_l2d_parallel_shadow_max_px(
                    ctx, dir3_z, shadow_scale, ppu);
            } else if (spot) {
                /* Normalize the cone aim direction; point falloff still applies. */
                const float len3 = sqrtf(light->dir_x * light->dir_x +
                                         light->dir_y * light->dir_y +
                                         light->dir_z * light->dir_z);
                if (len3 > 1e-6f) {
                    dir3_x = light->dir_x / len3;
                    dir3_y = light->dir_y / len3;
                    dir3_z = light->dir_z / len3;
                }
            }

            if (ctx->options.shadows && ctx->occluder_count > 0u && cast_shadow &&
                !(ctx->options.ray_shadows && !parallel)) {
                use_shadow = 1;
                if (!zcsr_gl_l2d_shadow_begin(ctx->renderer, buf_w, buf_h,
                                              ctx->width, ctx->height,
                                              px, py, dir_x, dir_y,
                                              max_shadow_px, parallel)) {
                    return false;
                }
                zcsr_l2d_emit_occluders(ctx, light, px, py, dir_x, dir_y,
                                        dir3_z, shadow_scale);
                if (!zcsr_gl_l2d_shadow_end(ctx->renderer)) {
                    return false;
                }
            }

            draw.quad_x = px;
            draw.quad_y = py;
            draw.wx = light->x;
            draw.wy = light->y;
            draw.height = light->height;
            draw.radius = light->radius;
            draw.decay = light->decay;
            draw.dir_x = dir3_x;
            draw.dir_y = dir3_y;
            draw.dir_z = dir3_z;
            draw.inner_angle = light->inner_angle;
            draw.outer_angle = light->outer_angle;
            draw.parallel = parallel;
            draw.spot = spot;
            /* per-light intensity: color rgb x a, like the reference engine's
             * light_color.w x gain */
            draw.cr = light->r * light->a;
            draw.cg = light->g * light->a;
            draw.cb = light->b * light->a;
            draw.use_shadow = use_shadow;
            ok = zcsr_gl_l2d_light_emit(ctx->renderer, &draw);
            if (!ok) return false;
        }
    }

    if (!zcsr_gl_l2d_lightbuf_end(ctx->renderer)) return false;

    /* Composite to the engine-owned composite FBO first (lightbuf_end leaves
     * the light FBO bound). The post-process hook runs after this draw, then
     * the result is presented to the default window target. */
    if (!zcsr_gl_l2d_bind_composite_target(ctx->renderer, ctx->width, ctx->height)) {
        return false;
    }
    ok = zcsr_gl_l2d_set_program(ctx->renderer, ctx->options.bloom
                                 ? ZCSR_GL_L2D_PROGRAM_DEFERRED_BLOOM
                                 : ZCSR_GL_L2D_PROGRAM_DEFERRED);
    if (ok && ctx->options.bloom) {
        ok = zcsr_gl_l2d_uniform_2f(ctx->renderer, "u_LightRes",
                                    (float)buf_w, (float)buf_h);
    }
    ok = zcsr_gl_l2d_set_blend_mode(ctx->renderer, ZCSR_GL_L2D_BLEND_OPAQUE) && ok;
    ok = zcsr_gl_l2d_uniform_1i(ctx->renderer, "u_Albedo", ZCSR_L2D_FIRST_TEXTURE_UNIT + 0) && ok;
    ok = zcsr_gl_l2d_uniform_1i(ctx->renderer, "u_Emissive", ZCSR_L2D_FIRST_TEXTURE_UNIT + 3) && ok;
    ok = zcsr_gl_l2d_uniform_1i(ctx->renderer, "u_Light", ZCSR_L2D_FIRST_TEXTURE_UNIT + 4) && ok;
    ok = zcsr_gl_l2d_uniform_3f(ctx->renderer, "u_Ambient",
                                ctx->scene_lighting.ambient_r,
                                ctx->scene_lighting.ambient_g,
                                ctx->scene_lighting.ambient_b) && ok;
    ok = zcsr_gl_l2d_uniform_1f(ctx->renderer, "u_Exposure",
                                ctx->scene_lighting.exposure) && ok;
    ok = zcsr_gl_l2d_uniform_1f(ctx->renderer, "u_AmbientScale",
                                1.0f - ctx->scene_lighting.ambient_occlusion) && ok;
    ok = zcsr_gl_l2d_bind_light_texture(ctx->renderer, ZCSR_L2D_FIRST_TEXTURE_UNIT + 4) && ok;
    if (ok) ok = zcsr_gl_l2d_draw_fullscreen_quad(ctx->renderer);
    if (ok) ok = zcsr_gl_l2d_finalize_composite(ctx->renderer,
                                                 ctx->width, ctx->height);
    return ok;
}

bool zcsr_light2d_end_lighting(zcsr_light2d_ctx* ctx)
{
    bool ok;
    bool pop_ok = true;
    if (ctx == NULL || ctx->phase != ZCSR_L2D_PHASE_LIGHTING) return false;

    if (ctx->quality == ZCSR_LIGHT_QUALITY_LOW || ctx->quality == ZCSR_LIGHT_QUALITY_MEDIUM) {
        ok = zcsr_l2d_draw_low(ctx);
    } else if (ctx->quality == ZCSR_LIGHT_QUALITY_HIGH || ctx->quality == ZCSR_LIGHT_QUALITY_ULTRA) {
        ok = zcsr_l2d_draw_high(ctx);
    } else {
        ok = false;
    }

    if (ctx->state_saved) {
        pop_ok = zcsr_gl_l2d_state_pop(ctx->renderer);
        ctx->state_saved = false;
    }
    ctx->light_count = 0u;
    ctx->phase = ZCSR_L2D_PHASE_DONE;
    return ok && pop_ok;
}
