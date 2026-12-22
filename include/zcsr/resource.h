/* zcsr_resource.h — ZCSR general resource management system.
 *
 * Concept distinction:
 *   Asset    = source file in the project (managed by the editor)
 *   Resource = loaded runtime resource (managed by the ZCSR Resource System)
 *
 * Unified preprocessing pipeline:
 *   Source Asset -> Resolve Path -> Validate -> Identify Type -> Preprocess ->
 *   Generate Metadata -> Register -> Cache -> Consume
 *
 * Ownership and concurrency contract (must read):
 *   - Slots (256) and handles (id + type + generation) are held by this
 *     manager; ownership of resource data (out_data) remains with the processor
 *     or caller. The manager only borrows the pointer, neither malloc nor free,
 *     and it must not be accessed after unload.
 *   - This manager performs no locking; concurrent use of the same manager from
 *     multiple threads violates the contract.
 *   - Processors are registered to type-specific static slots through fixed
 *     signature function pointers; runtime dynamic closure registration is not
 *     supported. If a processor needs private state, use caller-owned buffers or
 *     a module-level static pool; do not pass it through a callback context
 *     pointer.
 *
 * zcsr_resource.h — ZCSR 通用资源管理系统
 *
 * 概念区分：
 *   Asset    = 项目中的源文件（Editor 管理）
 *   Resource = 已加载的运行时资源（ZCSR Resource System 管理）
 *
 * 统一预处理 Pipeline：
 *   Source Asset -> Resolve Path -> Validate -> Identify Type -> Preprocess -> Generate Metadata -> Register -> Cache -> Consume
 *
 * 所有权与并发契约（必读）：
 *   - 槽位（256）与句柄（id + type + generation）由本管理器持有；
 *     资源数据（out_data）的所有权在处理器/调用方，管理器只借用指针，
 *     既不 malloc 也不 free，unload 后不得再访问。
 *   - 本管理器不做任何加锁；多线程并发使用同一管理器属契约违反。
 *   - 处理器以固定签名的函数指针登记到类型对应的静态槽位；不支持运行期
 *     动态注册闭包。处理器若需要私有状态，使用调用方缓冲或模块级静态池，
 *     不通过回调上下文指针传递。
 */

#ifndef ZCSR_RESOURCE_H
#define ZCSR_RESOURCE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Fixed capacity bounds (static slots, no runtime expansion).
 * 固定容量边界（静态槽位，不随运行期扩容）。 */
#define ZCSR_RESOURCE_MAX_SLOTS 256
#define ZCSR_RESOURCE_MAX_PATH_LEN 255
#define ZCSR_RESOURCE_MAX_REF_COUNT 1024

/* Resource type.
 * Resource 类型。 */
typedef enum zcsr_resource_type {
    ZCSR_RESOURCE_TYPE_UNKNOWN = 0,
    ZCSR_RESOURCE_TYPE_IMAGE,
    ZCSR_RESOURCE_TYPE_FONT,
    ZCSR_RESOURCE_TYPE_AUDIO,
    ZCSR_RESOURCE_TYPE_SCENE,
    ZCSR_RESOURCE_TYPE_MATERIAL,
    ZCSR_RESOURCE_TYPE_OTHER
} zcsr_resource_type_t;

/* Resource ID.
 * Resource ID。 */
typedef uint32_t zcsr_resource_id_t;

/* Resource handle.
 * Resource Handle。 */
typedef struct zcsr_resource_handle {
    zcsr_resource_id_t id;
    zcsr_resource_type_t type;
    uint32_t generation;  /* Detects invalidated handles: incremented when a slot is reused / 用于检测失效句柄：槽位复用时递增 */
} zcsr_resource_handle_t;

/* Resource metadata.
 * Resource Metadata。 */
typedef struct zcsr_resource_metadata {
    char path[256];
    zcsr_resource_type_t type;
    uint32_t size;
    uint32_t version;
} zcsr_resource_metadata_t;

/* Resource processing result.
 * 资源处理结果。 */
typedef enum zcsr_resource_result {
    ZCSR_RESOURCE_OK = 0,
    ZCSR_RESOURCE_ERROR_NOT_FOUND,
    ZCSR_RESOURCE_ERROR_INVALID,
    ZCSR_RESOURCE_ERROR_UNSUPPORTED_TYPE,
    ZCSR_RESOURCE_ERROR_LOAD_FAILED,
    ZCSR_RESOURCE_ERROR_OUT_OF_MEMORY
} zcsr_resource_result_t;

/* Resource processor callback.
 * Ownership remains with the processor: the returned out_data is held by the
 * processor or caller; the resource manager only borrows the pointer, does not
 * malloc or free, and must not access it after unload. The processor signature
 * is fixed and registered to a type static slot; the callback carries no private
 * context pointer, and private state uses a caller buffer or static pool.
 *
 * 资源处理器回调。
 * 所有权在处理器：返回的 out_data 由处理器/调用方持有，资源管理器只借用
 * 指针，不 malloc、不 free，也不得在 unload 后继续访问。处理器签名固定，
 * 登记到类型静态槽位；回调不携带私有上下文指针，私有状态走调用方缓冲或
 * 静态池。 */
typedef zcsr_resource_result_t (*zcsr_resource_processor_fn)(
    const char* path,
    void** out_data,
    size_t* out_size
);

/* Initialize the resource system.
 * 初始化资源系统。 */
zcsr_resource_result_t zcsr_resource_init(void);

/* Shut down the resource system.
 * It only reclaims slots and invalidates all old handles; it does not notify
 * processors or release any out_data. Data still held by a caller is that
 * caller's responsibility to release.
 *
 * 关闭资源系统。
 * 仅回收槽位并使全部旧句柄失效；不通知处理器、不释放任何 out_data。
 * 仍被调用方持有的数据由其自行负责释放。 */
void zcsr_resource_shutdown(void);

/* Register a resource type processor.
 * processor NULL returns INVALID (a static slot does not register an empty
 * processor). Repeated registration for the same type replaces the old slot;
 * runtime deregistration is not supported.
 *
 * 注册资源类型处理器。
 * processor 为 NULL 时返回 INVALID（静态槽位不登记空处理器）。同一类型
 * 重复登记会替换旧槽位；不支持运行期注销。 */
zcsr_resource_result_t zcsr_resource_register_processor(
    zcsr_resource_type_t type,
    zcsr_resource_processor_fn processor
);

/* Load a resource.
 * First load: create the resource, ref_count = 1.
 * Repeated load of the same path and type hits the cache by exact string
 * comparison (strcmp), ref_count++.
 * Reject a path longer than ZCSR_RESOURCE_MAX_PATH_LEN; a returned data size
 * over UINT32_MAX is discarded as a load failure.
 * Each successful Load corresponds to one Unload.
 *
 * 加载资源。
 * 首次加载：创建资源，ref_count = 1
 * 重复加载同路径同类型：按精确字符串比较（strcmp）命中缓存，ref_count++
 * 路径长度超过 ZCSR_RESOURCE_MAX_PATH_LEN 时拒绝；返回数据大小超过
 * UINT32_MAX 时按加载失败丢弃。
 * 每次成功 Load 对应一次 Unload。 */
zcsr_resource_handle_t zcsr_resource_load(
    const char* path,
    zcsr_resource_type_t type
);

/* Retain a resource reference count.
 * Used when multiple callers share one resource. The reference count limit is
 * ZCSR_RESOURCE_MAX_REF_COUNT (1024); exceeding it returns OUT_OF_MEMORY.
 *
 * 增加资源引用计数。
 * 用于多个调用者共享同一资源。引用计数上限为
 * ZCSR_RESOURCE_MAX_REF_COUNT（1024），超限返回 OUT_OF_MEMORY。 */
zcsr_resource_result_t zcsr_resource_retain(zcsr_resource_handle_t handle);

/* Decrement the resource reference count.
 * When ref_count reaches zero, only the slot is returned; out_data ownership is
 * not in the resource manager, and the manager does not release it. Each Load
 * / Retain corresponds to one Unload.
 *
 * 减少资源引用计数。
 * ref_count 归零时仅归还槽位；out_data 的所有权不在资源管理器，管理器
 * 不释放它。每次 Load / Retain 对应一次 Unload。 */
void zcsr_resource_unload(zcsr_resource_handle_t handle);

/* Get resource statistics.
 * 获取资源统计信息。 */
typedef struct zcsr_resource_stats {
    uint32_t active_count;
    uint32_t total_loads;
    uint32_t cache_hits;
    uint32_t load_failures;
    uint32_t total_bytes;
} zcsr_resource_stats_t;

void zcsr_resource_get_stats(zcsr_resource_stats_t* out_stats);

/* Query resource metadata.
 * 查询资源元数据。 */
zcsr_resource_result_t zcsr_resource_get_metadata(
    zcsr_resource_handle_t handle,
    zcsr_resource_metadata_t* out_metadata
);

/* Get resource data. Returns NULL when the handle has been invalidated (slot
 * reuse, unload, or shutdown).
 * 获取资源数据。句柄已失效（槽位复用、unload、shutdown）时返回 NULL。 */
void* zcsr_resource_get_data(zcsr_resource_handle_t handle);

/* Reload a resource (Reimport).
 * On success, the old out_data pointer is overwritten by new data: the manager
 * does not release the old data, and the caller must not retain the old pointer
 * before reload; release responsibility for the old data belongs to its
 * processor or caller.
 * A successful reload increments the handle generation; old handles previously
 * obtained from the same slot immediately become invalid.
 * If the new data size exceeds UINT32_MAX, reject it and leave the original
 * resource unchanged.
 *
 * 重载资源（Reimport）。
 * 成功后旧 out_data 指针被新数据覆盖：管理器不释放旧数据，调用方在
 * reload 前不得保留旧指针；旧数据的释放责任归处理器/其所属调用方。
 * 重载成功会递增句柄 generation，此前从同一槽位取得的旧句柄随即失效。
 * 新数据大小超过 UINT32_MAX 时拒绝，原资源保持不变。 */
zcsr_resource_result_t zcsr_resource_reload(zcsr_resource_handle_t handle);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_RESOURCE_H */
