#include "zcsr/platform_predicates.h"
#ifndef ZCSR_GLRENDER_INTERNAL_H
#define ZCSR_GLRENDER_INTERNAL_H
/* Module-private shared C contract for the GL renderer. This is NOT a public contract — it is
 * included only by the translation units of modules/glrender.
 *
 * Boundary: this header carries opaque types, forward declarations and pure C internal
 * contracts only. It introduces NO OS/GL platform header and NO platform handle type
 * (HWND/HDC/HGLRC/EGLDisplay/EGLSurface/EGLContext/GLXContext/GLXFBConfig/wl_egl_window*, ...):
 * native handles are stored as opaque void* slots here and cast back to their concrete
 * types inside the per-platform leaf translation units. The GL loader and GL types live in
 * glrender_gl.h, which only the GL-calling translation units include.
 *
 * The zero-coupling guard (tools/check_no_cross_includes.sh) bans "../" and "modules/" includes;
 * a same-directory internal header like this one is allowed and never leaves the module.
 */

#include "zcsr/gl_render.h"
#include "zcsr/gl_render3d.h"
#include "zcsr/gl_render_light2d_ext.h"
#include "zcsr/culling.h"
#include "zcsr/render_tier.h"
#include "glrender_layout.h"
#include "zcsr/instance_sort.h"

/* `Ruling N` labels in this header are defined in docs/DECISIONS.md. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Write-side instance sanitize (finite + range checks) is compiled out of every
 * Release build unless this is explicitly defined to 1. When 0 the instanced
 * hot path carries no per-instance isfinite scan over the 168 B struct. */
#ifndef ZCSR_DEBUG_VALIDATE
#define ZCSR_DEBUG_VALIDATE 0
#endif

/* Instance VBO ring size. The ring advances one slot per FRAME (not per upload
 * chunk): all batches submitted in the same frame write consecutive byte ranges
 * of the same slot; a slot is reused only after the driver has had a full frame
 * to consume the previous draw, so an in-flight draw is never overwritten. */
#define ZCSR_GL_INSTANCE_SLOTS 8

/* ---- Ruling 2: cull-gate threshold (single definition, no scattered literals) ----
 * A full rescan costs ~14.6 ns/instance; dropping one instance saves ~13.9 ns
 * GPU work + ~16.8 ns upload ≈ 30 ns. Break-even 14.6 / 30 ≈ 49%, so the
 * full-cull sweep only kicks in once the culled fraction reaches 0.5. */
#ifndef ZCSR_CULL_FULL_SCAN_RATIO
#define ZCSR_CULL_FULL_SCAN_RATIO 0.5f
#endif

#ifndef ZCSR_UNLIKELY
#if ZCSR_COMPILER_IS_GNU_STYLE
#define ZCSR_UNLIKELY(cond) __builtin_expect(!!(cond), 0)
#else
#define ZCSR_UNLIKELY(cond) (!!(cond))
#endif
#endif

/* ---- Ruling 6: compile-time instance layout tier (assembly, not a per-frame arg).
 * The axis itself is resolved once in glrender_layout.h; code below uses the
 * semantic capabilities, never the ZCSR_LAYOUT_* literal. ---- */

/* ---- Ruling 8: compile-time color pipeline tier (assembly, not a per-frame arg) ---- */
#ifndef ZCSR_COLOR_TIER
#define ZCSR_COLOR_TIER ZCSR_COLOR_OPT_LINEAR_HDR
#endif

/* ---- Ruling 9: persistent-mapped three-slot ring.
 * Admission is a runtime capability decision (contract §8.1); the compile-time
 * option guard remains only for assembly compatibility. */
#ifndef ZCSR_INST_PERSISTENT_RING
#define ZCSR_INST_PERSISTENT_RING 0
#endif
#define ZCSR_INST_PERSISTENT_SLOTS 3

/* Persistent-mapped storage enums, GLSL version strings and the framebuffer-sRGB
 * toggle live in glrender_gl.h next to the vendored GL loader; this contract
 * header stays free of GL types and platform headers. */

/* Per-draw instance capacity. This is an init/build-time parameter, not an
 * algorithm choice: the default is 65,535; a build may override it with
 * -DZCSR_GL_MAX_INSTANCES=... . Chunking count is decided by the caller's loop;
 * the engine never splits a batch on its own behalf. A request no larger than
 * the capacity is drawn in one glDrawArraysInstanced call; the internal loop
 * below exists only as an overflow guard for count > capacity. */
#ifndef ZCSR_GL_MAX_INSTANCES
#define ZCSR_GL_MAX_INSTANCES 65535
#endif

/* Runtime-classified GPU identity. This is diagnostic state, not a feature gate:
 * Intel and AMD iGPUs both take the same GL 3.3 Core path, and no vendor-specific
 * algorithm is selected here. The classification exists so a driver/backend
 * problem can be identified from the one startup line instead of guessed. */
typedef enum {
    ZCSR_GL_GPU_UNKNOWN = 0,
    ZCSR_GL_GPU_INTEL,
    ZCSR_GL_GPU_AMD,
    ZCSR_GL_GPU_NVIDIA,
    ZCSR_GL_GPU_APPLE,
    ZCSR_GL_GPU_SOFTWARE
} zcsr_gl_gpu_vendor;

typedef enum {
    ZCSR_GL_DRIVER_GENERIC = 0,
    ZCSR_GL_DRIVER_IRIS,
    ZCSR_GL_DRIVER_I965,
    ZCSR_GL_DRIVER_RADEONSI,
    ZCSR_GL_DRIVER_ZINK,
    ZCSR_GL_DRIVER_LLVMPIPE,
    ZCSR_GL_DRIVER_NOUVEAU,
    ZCSR_GL_DRIVER_NVIDIA,
    ZCSR_GL_DRIVER_APPLE,
    ZCSR_GL_DRIVER_MESA
} zcsr_gl_gpu_driver;

/* Internal platform creation failure classes (not public API). Leaves record
 * the stage/detail/platform error code; glrender.c logs them uniformly. */
typedef enum {
    ZCSR_GL_PLATFORM_FAIL_NONE = 0,
    ZCSR_GL_PLATFORM_FAIL_DISPLAY_INIT,
    ZCSR_GL_PLATFORM_FAIL_CONFIG,
    ZCSR_GL_PLATFORM_FAIL_BOOTSTRAP_CONTEXT,
    ZCSR_GL_PLATFORM_FAIL_CREATE_CONTEXT_EXT,
    ZCSR_GL_PLATFORM_FAIL_CONTEXT_REQUEST,
    ZCSR_GL_PLATFORM_FAIL_MAKE_CURRENT,
    ZCSR_GL_PLATFORM_FAIL_GLAD_LOAD,
    ZCSR_GL_PLATFORM_FAIL_CONTEXT_VALIDATION,
    ZCSR_GL_PLATFORM_FAIL_CAPABILITY,
    ZCSR_GL_PLATFORM_FAIL_MODULE_INIT
} zcsr_gl_platform_failure;

#if ZCSR_PLATFORM_IS_WINDOWS && !defined(_WIN64)
#  define ZCSR_GL_INTERNAL_APIENTRY __stdcall
#else
#  define ZCSR_GL_INTERNAL_APIENTRY
#endif
typedef void (ZCSR_GL_INTERNAL_APIENTRY *zcsr_internal_gl_clip_control_fn)(
    unsigned int origin, unsigned int depth);

enum {
    ZCSR_GL_MAX_SPRITES = 10000,
    ZCSR_GL_MAX_VERTICES = ZCSR_GL_MAX_SPRITES * 6,
    ZCSR_GL_MAX_TEXTURES = 1024
};

/* Interleaved vertex: pos(2) + uv(2) + color(4) + mode(1) + amount(1) = 10 floats. */
typedef struct {
    float x, y;
    float u, v;
    float r, g, b, a;
    float mode, amount;
} zcsr_gl_vertex;

typedef struct {
    unsigned int id;
    int w, h;
    bool in_use;
    zcsr_texture_color_space color_space;
    bool has_alpha;
} zcsr_gl_tex_entry;

#define ZCSR_GL_3D_MAX_MESHES 64

typedef struct {
    unsigned int vao;
    unsigned int vbo;
    unsigned int ebo;
    uint32_t vertex_count;
    uint32_t index_count;
    zcsr_gl_texture texture;
    float base_color[3];
    float bounds_min[3];
    float bounds_max[3];
    bool pbr;
    float metallic;
    float roughness;
    float opacity;
    bool in_use;
} zcsr_gl_3d_mesh_slot;

/* One contiguous run of vertices sharing one texture = one glDrawArrays call. */
typedef struct {
    unsigned int texture;
    size_t first;
    size_t count;
} zcsr_gl_draw;

/* Compile-time ceiling over every tier's instance stride (FULL is the widest
 * record at 168 B). Defined after the instance-record headers are included. */
#define ZCSR_GL_MAX_INSTANCE_STRIDE 168u
_Static_assert(ZCSR_GL_MAX_INSTANCES > 0,
               "the instance count ceiling must be non-zero");
_Static_assert(ZCSR_GL_MAX_INSTANCE_STRIDE > 0,
               "the instance stride ceiling must be non-zero");
_Static_assert((size_t)ZCSR_GL_MAX_INSTANCES <= SIZE_MAX / ZCSR_GL_MAX_INSTANCE_STRIDE,
               "one instance slot cannot be expressed in size_t");
_Static_assert(ZCSR_GL_LAYOUT_STRIDE <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "active tier stride exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_gl_instance_plain) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "plain tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_instance_pos_uv) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "POS_UV tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_instance_compact) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "COMPACT tier record exceeds the instance stride ceiling");
_Static_assert(sizeof(zcsr_gl_instance) <= ZCSR_GL_MAX_INSTANCE_STRIDE,
               "FULL tier record exceeds the instance stride ceiling");

/* ---- Light2D extension (implementation in glrender_light2d_ext.c) -------------------------- */
enum {
    ZCSR_GL_L2D_MAX_TARGETS = 2,      /* MRT slot handles are slot index + 1; 0 = invalid */
    ZCSR_GL_L2D_MAX_ATTACHMENTS = 4,  /* contract order: Albedo, Position, Normal, Emissive */
    ZCSR_GL_L2D_STATE_DEPTH = 8,      /* save/restore stack depth */
    ZCSR_GL_L2D_STATE_TEX_UNITS = 7   /* texture units 4..10 touched by the extension */
};

/* One MRT G-buffer target: up to 4 color attachments on one FBO. iformat/attachments are
 * remembered so target_resize can rebuild the same configuration transactionally. */
typedef struct {
    unsigned int fbo;
    unsigned int tex[ZCSR_GL_L2D_MAX_ATTACHMENTS];
    int w, h;
    int iformat[ZCSR_GL_L2D_MAX_ATTACHMENTS];
    int attachments;
    bool in_use;
} zcsr_gl_l2d_mrt;

/* Snapshot of every GL state field the extension touches across a frame: bound draw FBO,
 * viewport, blend (enable + equation + func, RGB and Alpha), current program, active texture
 * unit and the 2D bindings on units 4..10. draw_quad/draw_fullscreen_quad additionally restore
 * the VAO and ARRAY_BUFFER bindings locally per call. */
typedef struct {
    int fbo;
    int viewport[4];
    bool blend;
    int blend_equation_rgb, blend_equation_alpha;
    int blend_src_rgb, blend_dst_rgb, blend_src_alpha, blend_dst_alpha;
    int active_texture;
    unsigned int textures[ZCSR_GL_L2D_STATE_TEX_UNITS];
    unsigned int program;
} zcsr_gl_l2d_state;

/* The opaque renderer, laid out here so both translation units see the same fields. Everything
 * per-instance lives in the caller-provided buffer (no malloc); the only platform-varying
 * members are the native context handles at the tail, selected by the same compile-time gates
 * as the platform.h contract.
 *
 * Contract boundary: this renderer is single-process/single-context/single-thread. The GL
 * dispatch pointers and the POS_UV staging array are file-scope (see DEV-004); they are not
 * per-renderer state. A second renderer or a parallel render thread is unsupported until
 * glad and that array are made instance-owned as one architectural change. */
struct zcsr_gl_renderer {
    /* ---- platform-independent state ---- */
    zcsr_surface* surface;
    int width;
    int height;
    /* Runtime GL identity, filled once after the context is current. */
    zcsr_gl_gpu_vendor gpu_vendor;
    zcsr_gl_gpu_driver gpu_driver;
    bool gpu_software;
    bool gpu_probed;
    char gpu_vendor_string[64];
    char gpu_renderer_string[160];
    char gpu_version_string[64];
    /* Runtime GL capability gate, filled once next to the GPU identity. */
    bool caps_probed;
    bool cap_core_33;
    bool cap_gles3;
    bool cap_float_color;
    bool cap_srgb8_color;
    int  cap_max_color_attachments;
    int  cap_max_draw_buffers;
    zcsr_gl_vertex vertices[ZCSR_GL_MAX_VERTICES];
    size_t vertex_count;
    zcsr_gl_draw draws[ZCSR_GL_MAX_SPRITES];
    size_t draw_count;
    zcsr_gl_tex_entry textures[ZCSR_GL_MAX_TEXTURES];
    /* O5: direct lookup table for texture handle -> textures[] slot.
     * 2048 slots (2x pool size, <50% load), open addressing. key=0 means empty. */
    uint32_t tex_index_key[2048];
    uint16_t tex_index_val[2048];
    unsigned int program;
    unsigned int vao;
    unsigned int vbo;
    unsigned int white_tex;
    unsigned int font_tex;
    /* Optional TTF text backend (see zcsr_gl_set_font_atlas). NULL = built-in 8x8 bitmap. */
    struct zcsr_font_atlas* font_atlas;
    /* Default sampling for textures created through zcsr_gl_texture_create
     * (driven by a game setting such as "Texture Quality"). */
    bool default_filter_linear;
    unsigned int fbo;
    zcsr_gl_texture target;
    int uniform_view;
    int uniform_tex;

    /* ---- Unified linear frame target ----------------------------------------
     * Path A and Path B both render into this RGBA16F linear target. It is
     * resolved to the window exactly once by zcsr_gl_present / read_rgba
     * through the color pipeline LUT. No path writes display-encoded pixels
     * directly to the default framebuffer anymore. */
    unsigned int frame_fbo;
    unsigned int frame_tex;
    unsigned int frame_depth_tex;
    int frame_w;
    int frame_h;
    unsigned int frame_prog;
    unsigned int frame_vao;
    int frame_loc_tex;
    int frame_loc_lut;

    /* ---- 3D baseline (gl_render3d.h; lazily initialized on first 3D use) ----
     * The depth attachment lives on the unified linear frame, so the 3D pass
     * writes the same RGBA16F target that present/readback already encode. */
    bool g3d_initialized;
    bool g3d_active;
    bool g3d_shadow_active;
    bool g3d_has_shadows;
    bool g3d_shadow_ready;
    bool g3d_scissor_saved;
    bool g3d_scissor_was_enabled;
    /* Validated shadow bias cached at begin time; an invalid frame never
     * overwrites this previously accepted value. */
    float g3d_shadow_bias;
    unsigned int g3d_prog;
    unsigned int g3d_shadow_prog;
    int g3d_loc_mvp;
    int g3d_loc_model;
    int g3d_loc_ambient;
    int g3d_loc_albedo;
    int g3d_loc_tint;
    int g3d_loc_has_tex;
    int g3d_loc_shadow_map;
    int g3d_loc_light_vp;
    int g3d_loc_shadow_texel;
    int g3d_loc_shadow_bias;
    int g3d_loc_shadows;
    int g3d_loc_exposure;
    int g3d_loc_grade_amount;
    int g3d_loc_grade_color;
    int g3d_loc_light_count;
    int g3d_loc_light_pos;
    int g3d_loc_light_dir;
    int g3d_loc_light_color;
    int g3d_loc_light_params;
    int g3d_loc_camera_pos;
    int g3d_loc_pbr;
    int g3d_loc_metallic;
    int g3d_loc_roughness;
    int g3d_loc_opacity;
    int g3d_shadow_loc_light_mvp;
    unsigned int g3d_shadow_fbo;
    unsigned int g3d_shadow_tex;
    int g3d_shadow_size;
    float g3d_view_proj[16];
    float g3d_light_vp[16];
    zcsr_gl_3d_mesh_slot g3d_meshes[ZCSR_GL_3D_MAX_MESHES];

    /* ---- instanced rendering resources (unit quad + per-instance VBO) ---- */
    unsigned int inst_program;
    unsigned int inst_program_mul;
    unsigned int inst_vao;
    unsigned int inst_vao_mul;
    unsigned int color_ramp_tex;
    int color_ramp_rows;
    unsigned int inst_corner_vbo;
    unsigned int inst_ebo;
    unsigned int inst_vbo;
    bool inst_skip_upload;      /* diagnostic: keep GPU VBO contents, skip glBufferSubData */
    bool inst_orphan;           /* diagnostic: discard VBO storage before each upload */
    unsigned int inst_slot;     /* current ring slot; rotates once per frame, not per batch */
    size_t inst_frame_off;      /* bytes already written into inst_slot this frame */
    bool inst_current_mul;      /* current run uses the multiply-only program/VAO */
    int inst_uniform_view;
    int inst_uniform_tex;
    int inst_uniform_ramp;
    int inst_uniform_view_mul;
    int inst_uniform_tex_mul;
    int inst_uniform_ramp_mul; /* ruling 10: ramp location recorded per program */

    /* ---- plain instanced entry: own program / VAO / corner VBO / instance VBO.
     * FULL / POS_UV tiers only; zeroed by zcsr_gl_create's memset. The plain VBO
     * is its own DynamicDraw ring, independent of the general instanced ring. */
    unsigned int plain_program;
    unsigned int plain_vao;
    unsigned int plain_corner_vbo;
    unsigned int plain_vbo;
    unsigned int plain_slot;    /* rotating plain ring slot; mirrors inst_slot */
    size_t plain_frame_off;     /* bytes already written into plain_slot this frame */
    int plain_uniform_view;
    int plain_uniform_tex;

    /* The six-domain GL state cache lives at the tail of this struct. */

    /* Instanced selection surface (rulings 1/3/4). Pass 1 writes the culling
     * bitmap and the 4 B index array; pass 2 walks only the index array instead
     * of re-scanning the 168 B instance structs. inst_stage holds one gathered
     * upload chunk (retained instances copied out of their possibly non-
     * consecutive source slots). It is a 168 B FULL/POS_UV staging array: the
     * COMPACT tier gathers 36 B records through its own static stage and does
     * not carry this array. */
    uint8_t  inst_vis[ZCSR_CULL_BITMAP_BYTES];
    uint32_t inst_sel[ZCSR_CULL_BITMAP_CAPACITY];
#if ZCSR_LAYOUT_HAS_GENERIC_ENTRY
    zcsr_gl_instance inst_stage[ZCSR_GL_MAX_INSTANCES];
#endif
    size_t   stat_inst_scanned;      /* instances seen in pass 1 */
    size_t   stat_inst_touch_bytes;  /* 4 B index-array bytes walked in pass 2 */
    size_t   stat_inst_upload_bytes; /* 168 B struct bytes gathered for upload */
    size_t   stat_inst_skipped;      /* rejected instances (debug sanitize / error path) */
    /* Ruling 2: gate classification counters, accumulated inside the existing
     * select traversal (no extra pass). */
    size_t   stat_inst_dead;         /* debug sanitize / ramp-unbound error rejects */
    size_t   stat_inst_offscreen;    /* quad fully outside the viewport */
    size_t   stat_inst_alpha0;        /* modulation alpha <= 0 */
    int      stat_inst_cull_path;     /* 0 = bitmap path, 1 = full_cull sweep */
    size_t   stat_inst_upload_calls; /* glBufferSubData driver-upload calls (ruling 9) */
    size_t   stat_inst_map_writes;   /* batches written into the persistent mapping */
void*    inst_persist_map;        /* persistent coherent ring mapping */
    bool     inst_persist_ready;      /* init-time capability decision; NOT a per-frame switch */

    /* ---- optional GPU elapsed-time query (desktop GL 3.3) ---- */
    unsigned int gpu_timer_queries[2];
    int gpu_timer_write;
    int gpu_timer_read;
    bool gpu_timer_active;
    bool gpu_timer_pending;

    /* ---- Light2D extension (driven by modules/light2d through the public
     * gl_render_light2d_ext.h contract; state is zeroed by zcsr_gl_create's memset) ---- */
    zcsr_gl_l2d_mrt l2d_targets[ZCSR_GL_L2D_MAX_TARGETS];
    int l2d_state_depth;
    zcsr_gl_l2d_state l2d_state_stack[ZCSR_GL_L2D_STATE_DEPTH];
    unsigned int l2d_prog_radial;
    unsigned int l2d_prog_deferred;
    unsigned int l2d_prog_bloom;
    unsigned int fsq_vao;
    unsigned int fsq_vbo;
    int l2d_radial_loc_view;
    int l2d_radial_loc_radius;
    int l2d_radial_loc_decay;
    int l2d_radial_loc_color;
    int l2d_bloom_loc_ambient;
    int l2d_bloom_loc_albedo;
    int l2d_bloom_loc_emissive;
    int l2d_bloom_loc_light;
    int l2d_bloom_loc_lightres;
    int l2d_deferred_loc_ambient;
    int l2d_deferred_loc_albedo;
    int l2d_deferred_loc_position;
    int l2d_deferred_loc_normal;
    int l2d_deferred_loc_emissive;
    int l2d_deferred_loc_shadow;
    int l2d_deferred_loc_viewsize;
    int l2d_deferred_loc_lightcount;
    int l2d_deferred_loc_lightdata;
    int l2d_deferred_loc_lightcolor;
    /* Display-transfer LUT: the unified linear frame pass samples this once at
     * present/readback; deferred and bloom composites stay linear. */
    unsigned int l2d_color_lut_tex;
    unsigned int l2d_ray_tex;          /* 2D RGBA32F ray-box texel buffer, unit 10 */
    size_t l2d_ray_capacity;           /* boxes the current texture can hold */
    size_t l2d_ray_box_count;          /* boxes uploaded this frame */
    int l2d_light_loc_boxes_count;     /* u_BoxCount */
    int l2d_light_loc_boxes_tex;       /* u_Boxes sampler */
    int l2d_light_loc_env_kind;        /* u_env_kind: 1 ENV_2D, 2 ENV_2_5D */
    int l2d_light_env_kind;            /* active linear environment kind */
    const zcsr_color_pipeline_desc* color_pipeline;
    bool path_a_tint_linear; /* false: display input decoded on CPU upload; true: caller passes linear */
    /* Light2d v2 (JoyECS-style): shadow-mask pass + light accumulation buffer. */
    unsigned int l2d_prog_shadow;
    unsigned int l2d_prog_light;
    unsigned int l2d_shadow_fbo;
    unsigned int l2d_shadow_tex;
    int l2d_shadow_w, l2d_shadow_h;
    unsigned int l2d_light_fbo;
    unsigned int l2d_light_tex;
    int l2d_light_w, l2d_light_h;
    int l2d_shadow_loc_light;
    int l2d_shadow_loc_view;
    int l2d_shadow_loc_factor;
    int l2d_shadow_loc_dir;      /* u_dir: parallel extrusion direction */
    int l2d_shadow_loc_distance; /* u_distance: extrusion length (px) */
    int l2d_shadow_loc_parallel; /* u_parallel: 1 = parallel light mode */
    int l2d_shadow_loc_reverse;  /* u_reverse: extrude toward the light */
    int l2d_light_loc_light;
    int l2d_light_loc_view;
    int l2d_light_loc_viewpos;
    int l2d_light_loc_color;
    int l2d_light_loc_radius;
    int l2d_light_loc_decay;
    int l2d_light_loc_gain;
    int l2d_light_loc_normal;
    int l2d_light_loc_shadow;
    int l2d_light_loc_use_shadow;
    int l2d_light_loc_normals_on;
    int l2d_light_loc_light_z;   /* u_light_z: flame height above the plane */
    int l2d_light_loc_shadowres; /* u_shadowres: mask size for the 5-tap bias */
    int l2d_light_loc_position;  /* u_Position sampler (unit 5, world 3D) */
    int l2d_light_loc_px_per_unit; /* camera zoom: px per world unit */
    int l2d_light_loc_parallel;  /* u_parallel: 1 = parallel light */
    int l2d_light_loc_dir3;      /* u_dir3: parallel unit travel direction */
    float l2d_px_per_unit;       /* active zoom for world->px quad sizing */
    int l2d_view_w, l2d_view_h;  /* view size for parallel fullscreen quads */

    /* ---- Composite post-process FBO: deferred/bloom shader draws here first,
     * then optional game hook reads it, then blit to default framebuffer. ---- */
    int tex_quality;           /* 0=nearest 1=linear 2=linear+mips */
    unsigned int l2d_comp_fbo;
    unsigned int l2d_comp_tex;
    int l2d_comp_w, l2d_comp_h;
    /* MSAA: the scene is drawn into a multisample renderbuffer; at finalize it
     * blits and resolves to comp_tex.
     * MSAA：场景画进多重采样 renderbuffer，finalize 时 blit 解析到 comp_tex。 */
    unsigned int l2d_msaa_fbo;
    unsigned int l2d_msaa_rb;
    int l2d_msaa_samples;      /* 0/2/4; 0 = disabled / 0/2/4，0=关 */
    int l2d_msaa_w, l2d_msaa_h;
    unsigned int l2d_blit_prog;  /* simple textured fullscreen copy */
    int l2d_blit_loc_sampler;
    zcsr_l2d_post_process_fn l2d_post_cb;
    void* l2d_post_ud;

    /* ---- G-buffer geometry submission (gl_render_l2d_geo.h). The lazy
     * programs/VAOs/VBOs and saved GL state live in the glrender_l2d_geo.c
     * file-scope registry (g_geo), not in this renderer struct; released from
     * zcsr_gl_core_destroy via zcsr_gl_l2d_geo_cleanup. ---- */
    int l2d_deferred_loc_light; /* u_Light sampler in the composite fs */

    /* ---- native platform context (exactly one platform leaf compiles) ----
     * Every native handle is an opaque void* slot here; the concrete Win32 / EGL /
     * GLX / Wayland / Cocoa types appear only inside the matching platform leaf,
     * which casts back on store/load. This header never names a platform handle
     * type and includes no platform header. */
#if ZCSR_PLATFORM_IS_ANDROID
    void* display;        /* EGLDisplay  */
    void* egl_surface;    /* EGLSurface  */
    void* ctx;            /* EGLContext  */
    bool  egl_initialized;
#elif ZCSR_PLATFORM_IS_LINUX
#  if defined(ZCSR_LINUX_BACKEND_X11)
    /* X11/GLX: Display* and XID are stored as void* / integer; the backend file
     * owns consistency.
     * X11/GLX：Display* 与 XID 以 void* / 整数保存，后端文件负责一致性。 */
    void*         glx_display;   /* Display*       */
    unsigned long glx_window;    /* Window (XID)   */
    void*         glx_context;   /* GLXContext     */
    void*         glx_fbconfig;  /* GLXFBConfig    */
    int           glx_swap_interval_set;
#  elif defined(ZCSR_LINUX_BACKEND_WAYLAND)
    void* egl_display;    /* EGLDisplay            */
    void* egl_surface;    /* EGLSurface            */
    void* egl_context;    /* EGLContext            */
    void* egl_window;     /* struct wl_egl_window* */
    bool  egl_initialized;
#  endif
#elif ZCSR_PLATFORM_IS_WINDOWS
    void* hwnd;           /* HWND   */
    void* hdc;            /* HDC    */
    void* ctx;            /* HGLRC  */
#elif ZCSR_PLATFORM_IS_MACOS
    /* NSOpenGLContext*, retained across the C/ObjC boundary with bridge casts in glrender_cocoa.m
     * (__bridge_retained on store, __bridge_transfer on release). Stored as void* so this header
     * and the pure-C translation units never need ObjC syntax. */
    void* ctx;
#endif

    /* ---- tail-appended ring latch/fences and six-domain cache (§7.3, §8.2, §9) ---- */
    bool     render_failed;           /* latch; set by ring invariant/sync failures */
    bool     inst_diag_drew;          /* diagnostic reads pending a fence */
    unsigned int inst_wraps;          /* in-frame ring wraps; reset at advance_frame */
    void*    inst_slot_fence[ZCSR_INST_PERSISTENT_SLOTS]; /* opaque GLsync per slot */

    bool          st_vp_valid;
    int           st_cache_vp_w;
    int           st_cache_vp_h;
    bool          st_program_valid;
    unsigned int  st_cache_program;
    bool          st_uview_valid;
    int           st_uniform_view_w;
    int           st_uniform_view_h;
    bool          st_vao_valid;
    unsigned int  st_cache_vao;
    bool          st_tex0_valid;
    unsigned int  st_cache_tex0;
    bool          st_tex1_valid;
    unsigned int  st_cache_tex1;

    /* ---- deployment context validation and platform failure classification ---- */
    bool expected_api_gles;
    int  expected_version_major;
    int  expected_version_minor;
    bool expected_core_profile;
    zcsr_gl_platform_failure platform_failure;
    const char* platform_failure_stage;
    const char* platform_failure_detail;
    long platform_failure_code;
    bool context_validated;
    bool context_is_gles;
    int  context_version_major;
    int  context_version_minor;
    int  context_glsl_major;
    int  context_glsl_minor;
    bool context_core_profile;

    /* Per-renderer capability reporting mirrors (formerly file-scope statics). */
    bool  cap_gpu_timer_report;
    bool  cap_base_instance_report;
    bool  cap_indirect_report;
    int   cap_max_texture_size_report;
    int   cap_max_msaa_samples_report;
    float cap_max_anisotropy_report;
    bool  cap_linear_workflow_report;

    /* Clip Control belongs to this renderer/context lifecycle; re-probed on
     * every creation and cleared with the context. */
    zcsr_internal_gl_clip_control_fn clip_control_slot;
    bool clip_control_available;
    bool clip_control_probed;
};

static inline void zcsr_gl_platform_expect(zcsr_gl_renderer* r, bool gles,
                                           int major, int minor, bool core) {
    if (!r) return;
    r->expected_api_gles = gles;
    r->expected_version_major = major;
    r->expected_version_minor = minor;
    r->expected_core_profile = core;
    r->platform_failure = ZCSR_GL_PLATFORM_FAIL_NONE;
    r->platform_failure_stage = NULL;
    r->platform_failure_detail = NULL;
    r->platform_failure_code = 0;
}

static inline void zcsr_gl_platform_fail(zcsr_gl_renderer* r,
                                         zcsr_gl_platform_failure kind,
                                         const char* stage,
                                         const char* detail,
                                         long platform_code) {
    if (!r) return;
    if (r->platform_failure == ZCSR_GL_PLATFORM_FAIL_NONE) {
        r->platform_failure = kind;
        r->platform_failure_stage = stage;
        r->platform_failure_detail = detail;
        r->platform_failure_code = platform_code;
    }
}

static inline void zcsr_gl_state_cache_invalidate_drawable(zcsr_gl_renderer* r) {
    if (!r) return;
    r->st_vp_valid = false;
    r->st_uview_valid = false;
    r->st_cache_vp_w = 0;
    r->st_cache_vp_h = 0;
    r->st_uniform_view_w = 0;
    r->st_uniform_view_h = 0;
}

static inline void zcsr_gl_state_cache_invalidate_textures(zcsr_gl_renderer* r) {
    if (!r) return;
    r->st_tex0_valid = false;
    r->st_tex1_valid = false;
    r->st_cache_tex0 = 0;
    r->st_cache_tex1 = 0;
}

static inline void zcsr_gl_state_cache_invalidate(zcsr_gl_renderer* r) {
    if (!r) return;
    r->st_vp_valid = false;
    r->st_program_valid = false;
    r->st_uview_valid = false;
    r->st_vao_valid = false;
    r->st_tex0_valid = false;
    r->st_tex1_valid = false;
    r->st_cache_vp_w = 0;
    r->st_cache_vp_h = 0;
    r->st_cache_program = 0;
    r->st_uniform_view_w = 0;
    r->st_uniform_view_h = 0;
    r->st_cache_vao = 0;
    r->st_cache_tex0 = 0;
    r->st_cache_tex1 = 0;
}

/* ---- Platform backend -----------------------------------------------------------------------
 * One definition of each exists in exactly one per-platform leaf translation unit
 * (WGL / Android-EGL / GLX / Wayland-EGL / headless / Cocoa); CMake selects that
 * leaf for the active target. zcsr_gl_create/destroy (shared, in glrender.c) call
 * these around the GL setup.
 *
 * platform_init: create a GL 3.3 Core context on the surface, make it current, and load the GL
 *                function table (glad). Return false on any failure (no usable GL on this surface).
 * platform_destroy: tear down the context and release the platform connection (DC / X display).
 */
bool zcsr_gl_platform_init(zcsr_gl_renderer* r, zcsr_surface* surface);
void zcsr_gl_platform_destroy(zcsr_gl_renderer* r);
bool zcsr_gl_make_current(zcsr_gl_renderer* r);
void zcsr_gl_update_size(zcsr_gl_renderer* r);
void zcsr_gl_swap(zcsr_gl_renderer* r);
void zcsr_gl_platform_set_vsync(zcsr_gl_renderer* r, bool on);

/* Query GL_VENDOR/GL_RENDERER/GL_VERSION once the context is current. Never
 * fails the renderer: an unknown or software driver stays on the generic path
 * and is only reported in the startup diagnostic. */
void zcsr_gl_detect_gpu(zcsr_gl_renderer* r);
/* Unified actual-context validation after platform_init made the final
 * context current and glad loaded its base entries, before GPU/cap probing or
 * any renderer module init. On failure it records the failure class/stage on
 * r and returns false. */
bool zcsr_gl_validate_context(zcsr_gl_renderer* r);
void zcsr_gl_detect_capabilities(zcsr_gl_renderer* r);
/* Clears module-local actual-context/per-context resolver state at the end of
 * a renderer lifecycle (never a process-level capability cache). */
void zcsr_gl_context_state_reset(void);

/* ---- Core (shader/program/VAO/VBO/FBO/white-tex/texture CRUD/clear/set_target) -------------- */
/* Shared shader helpers (used by both core sprite-program and instanced program). */
void zcsr_gl_log_object_info(const char* label, unsigned int object, bool is_program);
unsigned int zcsr_gl_compile(unsigned int type, const char* src);

bool zcsr_gl_core_init(zcsr_gl_renderer* r);
void zcsr_gl_core_destroy(zcsr_gl_renderer* r);
/* Unified linear frame: created after l2d init (the LUT lives there), resized
 * on demand, encoded once at present/readback. */
bool zcsr_gl_frame_init(zcsr_gl_renderer* r);
void zcsr_gl_frame_destroy(zcsr_gl_renderer* r);
bool zcsr_gl_frame_bind(zcsr_gl_renderer* r);
bool zcsr_gl_frame_encode(zcsr_gl_renderer* r);

/* ---- 3D baseline (public contract in zcsr/gl_render3d.h) ------------------- */
bool zcsr_gl_3d_init(zcsr_gl_renderer* r);
void zcsr_gl_3d_destroy(zcsr_gl_renderer* r);
/* Bind the active target: target==0 means the linear frame, otherwise the
 * host RTT texture. Applies the matching GL_FRAMEBUFFER_SRGB state. */
bool zcsr_gl_bind_active_target(zcsr_gl_renderer* r);
/* glrender_l2d_geo.c: releases the lazily-created geometry program/VAO/VBO
 * (GL context must be current — core destroy runs inside one). */
void zcsr_gl_l2d_geo_cleanup(zcsr_gl_renderer* r);
zcsr_gl_tex_entry* zcsr_gl_find_tex(zcsr_gl_renderer* r, zcsr_gl_texture t);
zcsr_gl_tex_entry* zcsr_gl_free_tex(zcsr_gl_renderer* r);
/* Path A now renders into the linear frame target, so it accepts only
 * DISPLAY-encoded textures (sRGB storage, hardware-decoded on sample) and the
 * renderer's internal white/font textures. */
bool zcsr_gl_tex_path_a_compatible(const zcsr_gl_renderer* r, zcsr_gl_texture t);

/* ---- Sprite (vertex queue / quad push / draw recording / flush / batch) ------------------- */
void zcsr_gl_push_vertex(zcsr_gl_renderer* r, float x, float y, float u, float v,
                         float cr, float cg, float cb, float ca,
                         zcsr_color_mode mode, float amount);
void zcsr_gl_push_quad(zcsr_gl_renderer* r, zcsr_rectf dst, float rot,
                       float cr, float cg, float cb, float ca,
                       zcsr_color_mode mode, float amount);
void zcsr_gl_push_quad_uv(zcsr_gl_renderer* r, zcsr_rectf dst, float rot,
                          float u0, float v0, float u1, float v1,
                          float cr, float cg, float cb, float ca,
                          zcsr_color_mode mode, float amount);
void zcsr_gl_push_quad_uv_flip(zcsr_gl_renderer* r, zcsr_rectf dst, float rot,
                               float u0, float v0, float u1, float v1,
                               float cr, float cg, float cb, float ca,
                               zcsr_color_mode mode, float amount,
                               bool flip_x, bool flip_y);
void zcsr_gl_record_draw(zcsr_gl_renderer* r, unsigned int texture, size_t first, size_t count);

/* ---- Instanced (program/init/destroy/draw/radix sort/state sort) --------------------------- */
bool zcsr_gl_instanced_init(zcsr_gl_renderer* r);
void zcsr_gl_instanced_destroy(zcsr_gl_renderer* r);
/* Teardown helper used only after the persistent-ring glFinish/drain checks
 * pass: deletes every recorded slot fence and unmaps/clears the ring map. */
void zcsr_gl_ring_teardown_gl(zcsr_gl_renderer* r);
/* Shared ring reservation used by generic and COMPACT upload paths. */
bool zcsr_inst_ring_reserve(zcsr_gl_renderer* r, size_t count, size_t stride,
                            size_t* out_offset, bool* out_diag);
void zcsr_gl_inst_advance_frame(zcsr_gl_renderer* r);
/* Runtime probe: persistent-ring admission condition 1 (desktop 4.4+/ARB or
 * GLES 3.1+/EXT_buffer_storage advertised), API family first. */
bool zcsr_gl_has_buffer_storage(void);
bool zcsr_gl_context_is_gles(void);
void zcsr_gl_gpu_timer_reset(void);

/* Reapply the fixed depth baseline: Normal-Z, clip [-1,1], origin LOWER_LEFT,
 * depth range [0,1], clear depth 1.0, GL_LESS, depth write TRUE, depth test
 * enabled. Called from context init and each 3D/shadow pass entry. */
void zcsr_gl_depth_baseline_apply(zcsr_gl_renderer* r);

/* True when glClipControl was resolved and the context advertises GL 4.5 or
 * GL_ARB_clip_control. Legacy/GLES contexts report false and keep the fixed
 * convention without calling a missing entry. */
bool zcsr_gl_depth_clip_control_available(const zcsr_gl_renderer* r);
bool zcsr_gl_has_extension(const char* extension);

/* ---- GPU elapsed-time query (desktop GL 3.3; no-op/false on Android) ---------------------- */
void zcsr_gl_gpu_timer_destroy(zcsr_gl_renderer* r);

/* ---- Light2D extension (MRT G-buffer targets, state stack, radial/deferred programs) ------- */
/* Called from zcsr_gl_create/destroy only; every public entry point of the extension contract
 * (include/zcsr/gl_render_light2d_ext.h) is implemented in glrender_light2d_ext.c. */
bool zcsr_gl_l2d_init(zcsr_gl_renderer* r);
void zcsr_gl_l2d_destroy(zcsr_gl_renderer* r);

/* Platform proc resolution lives in glrender_gl.h next to the project GL
 * header, so the calling convention comes from GLAPIENTRY, never hand-written. */

/* Short diagnostic backend tag reported in the GPU info string (glx / egl-wayland /
 * wgl / cgl / egl-android / headless). Implemented by the active platform leaf. */
const char* zcsr_gl_platform_backend_name(void);

#endif /* ZCSR_GLRENDER_INTERNAL_H */
