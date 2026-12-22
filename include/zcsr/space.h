/* include/zcsr/space.h — Projection-space bundles and attachment preconditions
 *
 * Responsibilities:
 * - Static description of the four projection spaces (2d_ortho / 2_5d_shear /
 *   3d_ortho / perspective)
 * - Check host capabilities against space preconditions: refuse when attachment
 *   fails, and report the reason (fail closed)
 *
 * Not responsible for:
 * - Projection arithmetic (owned by zcsr_camera_2d / zcsr_camera_2_5d /
 *   zcsr_camera_3d_ortho / zcsr_camera_3d_persp; see the single-source rule in
 *   docs/PROJECTION_SOURCE_CONTRACT.md)
 * - The GPU carrier itself (ZCSR_SPACE_ENABLE_<id> gating is expected only and is
 *   not currently implemented)
 * - Actually switching render paths (the caller switches after receiving ok;
 *   this module does not change GL state)
 *
 * Semantic conventions:
 * - A bundle is a compile-time read-only table with a stable pointer; the caller
 *   must not free it.
 * - reason is a static string with zero heap and does not vary with the host.
 * - The check order is fixed: null pointer → status → depth → depth sort → clip
 *   planes → carrier. The order is contractual so the rejection reason is
 *   reproducible rather than dependent on call order.
 * - The three cpu_map slots are currently all NULL: the types land first, and
 *   wiring (adapting the camera entries to these signatures) is the next step.
 *   Tests pin NULL so the table cannot quietly claim that it is wired.
 *
 * 负责：
 * - 四个投影空间（2d_ortho / 2_5d_shear / 3d_ortho / perspective）的静态描述
 * - 宿主能力与空间前置条件的对拍：挂不上就拒绝，并给出原因（fail closed）
 *
 * 不负责：
 * - 投影算术（归 zcsr_camera_2d / zcsr_camera_2_5d / zcsr_camera_3d_ortho /
 *   zcsr_camera_3d_persp，单源规则见 docs/PROJECTION_SOURCE_CONTRACT.md）
 * - GPU 载体本身（ZCSR_SPACE_ENABLE_<id> 门控仅为预期，当前未实现）
 * - 真正切换渲染路径（调用方拿到 ok 之后自己切；本模块不改 GL 状态）
 *
 * 语义约定：
 * - bundle 是编译期只读表，指针稳定，调用方不得释放；
 * - reason 是静态字符串，零堆，不随宿主变化；
 * - 检查顺序固定：空指针 → status → 深度 → 深度排序 → 裁剪面 → 载体。
 *   顺序进契约，是为了让拒绝原因可复现，而不是取决于调用顺序。
 * - cpu_map 三个槽位现在全为 NULL：类型先落地，接线（把 camera 的三个入口
 *   适配成这些签名）是下一步。测试把 NULL 钉住，防止表悄悄宣称已接线。
 */
#ifndef ZCSR_SPACE_H
#define ZCSR_SPACE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum zcsr_space_id {
    ZCSR_SPACE_2D_ORTHO = 0,   /* similarity: uniform scale + translation */
    ZCSR_SPACE_2_5D_SHEAR = 1, /* affine: similarity on the ground, linear lift off it */
    ZCSR_SPACE_3D_ORTHO = 2,   /* rank-2 parallel projection, eye at infinity */
    ZCSR_SPACE_PERSPECTIVE = 3 /* central projection, finite eye */
} zcsr_space_id;

/* status describes what a render path can do with this space; whether cpu_map is
 * wired is a separate axis:
 *   SHIPPED   = already used by a shipped render path (2D / 2.5D);
 *   MATH_ONLY = CPU math only, with no depth-correct raster registered by this
 *               space, so it can only use CPU projection / billboards; the
 *               independent gl_render3d baseline is not registered here;
 *   DECLARED  = name only, implementation does not exist, and it must not attach.
 *
 * status 说的是"渲染路径能拿它做什么"，与 cpu_map 是否接线是两个轴：
 *   SHIPPED   = 已被某条出货渲染路径使用（2D / 2.5D）；
 *   MATH_ONLY = 只有 CPU 数学，没有由本 space 注册的 depth-correct 光栅，
 *               只能走 CPU 投影/公告板；独立的 gl_render3d baseline 不在此注册；
 *   DECLARED  = 只有名字，实现不存在，不得 attach。 */
typedef enum zcsr_space_status {
    ZCSR_SPACE_SHIPPED = 0,
    ZCSR_SPACE_MATH_ONLY = 1,
    ZCSR_SPACE_DECLARED = 2
} zcsr_space_status;

/* What the inverse transform can resolve. Bits may be combined:
 * ground + vertical plane = GROUND | PLANE.
 * 逆变换能解析什么。位可以并置：地面 + 竖直面 = GROUND | PLANE。 */
typedef enum zcsr_space_z_semantics {
    ZCSR_SPACE_Z_GROUND = 1u << 0, /* px_to_world resolves the y=0 ground / px_to_world 解 y=0 地面 */
    ZCSR_SPACE_Z_PLANE = 1u << 1,  /* px_to_world needs a caller-provided plane_z / px_to_world 需要调用方给 plane_z */
    ZCSR_SPACE_Z_DEPTH = 1u << 2   /* only forward depth is known; world z cannot be inverted / 只知道前向深度，世界 z 不可反解 */
} zcsr_space_z_semantics;

typedef bool (*zcsr_space_world_to_px_fn)(
    const void* space, float wx, float wy, float wz, float* out_px, float* out_py);
typedef bool (*zcsr_space_px_to_world_fn)(
    const void* space, float px, float py, float plane_z,
    float* out_wx, float* out_wy, float* out_wz);
typedef bool (*zcsr_space_world_to_px_size_fn)(
    const void* space, float wx, float wy, float wz, float* out_sx, float* out_sy);

typedef struct zcsr_space_cpu_map {
    zcsr_space_world_to_px_fn world_to_px;
    zcsr_space_px_to_world_fn px_to_world;
    zcsr_space_world_to_px_size_fn world_to_px_size;
} zcsr_space_cpu_map;

typedef struct zcsr_space_pipeline_needs {
    unsigned depth : 1;      /* depth attachment is required for correct drawing / 需要深度附件才画得对 */
    unsigned depth_sort : 1; /* depth sorting is required; painter order is unavailable / 需要深度排序；画家顺序不可用 */
    unsigned clip : 1;       /* clip planes are required / 需要裁剪面 */
} zcsr_space_pipeline_needs;

typedef struct zcsr_space_bundle {
    zcsr_space_id id;
    zcsr_space_status status;
    zcsr_space_cpu_map cpu_map;        /* three slots; NULL = unwired, independent of status / 三个槽位；NULL = 未接线（与 status 无关） */
    zcsr_space_z_semantics z_semantics;/* bitmask, see above / 位掩码，见上 */
    const char* gpu_source_id;         /* carrier module id; NULL = no camera-aware carrier / 载体模块 id；NULL = 无 camera-aware 载体 */
    const char* invariant_set_id;      /* test-side key, not a function pointer / 测试侧键，不是函数指针 */
    zcsr_space_pipeline_needs needs;   /* depth / sort / clip / 深度 / 排序 / 裁剪 */
} zcsr_space_bundle;

typedef struct zcsr_space_host {
    unsigned depth_attachment; /* 1 = depth attachment present / 1 = 有深度附件 */
    unsigned depth_sort;       /* 1 = depth sort / depth test available / 1 = 可用深度排序 / 深度测试 */
    unsigned clip_planes;      /* 1 = clip planes present / 1 = 有裁剪面 */
    unsigned carriers;         /* bit i = carrier for space i is compiled and available / bit i = 空间 i 的载体已编入且可用 */
} zcsr_space_host;

typedef struct zcsr_space_attach {
    bool ok;
    const char* reason; /* non-NULL when ok == false; static string / ok == false 时必非 NULL；静态字符串 */
} zcsr_space_attach;

/* Table lookup: an out-of-range id returns NULL. The returned pointer is owned
 * by the module; the caller must not free it.
 * 表查询：id 越界返回 NULL。返回指针归模块所有，调用方不得释放。 */
const zcsr_space_bundle* zcsr_space_get(zcsr_space_id id);

/* Stable name for logs and test output; out of range returns "unknown".
 * 稳定名字，用于日志与测试输出；越界返回 "unknown"。 */
const char* zcsr_space_id_name(zcsr_space_id id);

/* Check whether a bundle can attach to this host.
 * The precise meaning of ok: status != DECLARED, and the host satisfies every
 * need declared by the bundle. It does not mean the render path will definitely
 * accept it — adoption is the caller's responsibility; this module only answers
 * the preconditions.
 * ok == true 时 reason == NULL;
 * ok == false 时 reason points to a static string explaining the first
 * unsatisfied condition.
 *
 * 对拍：bundle 能否挂到该宿主上。
 * ok 的准确含义：status != DECLARED，且宿主满足 bundle 声明的每一条 needs。
 * 它不表示"渲染路径一定接受"——采纳是调用方的事，本模块只回答前置条件。
 * ok == true  时 reason == NULL；
 * ok == false 时 reason 指向静态字符串，说明第一个不满足的条件。 */
zcsr_space_attach zcsr_space_can_attach(const zcsr_space_bundle* bundle,
                                        const zcsr_space_host* host);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_SPACE_H */
