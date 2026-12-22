/* zcsr_file_service.h — unified ZCSR file service.
 *
 * Responsibilities:
 * - Unified file operation API
 * - VFS / Mount virtual paths
 * - Platform backend abstraction
 *
 * Not responsible for:
 * - Asset Catalog
 * - Import Pipeline
 * - Resource Manager
 *
 * Naming boundary: this service only performs path resolution and file IO;
 * zcsr_assets_* is the import facade above it, and zcsr_resource_* is an
 * independent slot/handle/reference-count manager. The three do not hold each
 * other's handles, and this service does not cache or decode asset bytes.
 *
 * zcsr_file_service.h — ZCSR 统一文件服务
 *
 * 职责：
 * - 统一文件操作 API
 * - VFS / Mount 虚拟路径
 * - 平台后端抽象
 *
 * 不负责：
 * - Asset Catalog
 * - Import Pipeline
 * - Resource Manager
 *
 * 命名边界：本服务只做路径解析与文件 IO；`zcsr_assets_*` 是其上层的导入门面，
 * `zcsr_resource_*` 是独立的槽位/句柄/引用计数管理器。三者互不持有对方的句柄，
 * 本服务也不缓存或解码资产字节。
 */
#ifndef ZCSR_FILE_SERVICE_H
#define ZCSR_FILE_SERVICE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Error codes.
 * 错误码。 */
typedef enum zcsr_file_result {
    ZCSR_FILE_OK = 0,
    ZCSR_FILE_END,
    ZCSR_FILE_ERR_ARGUMENT,
    ZCSR_FILE_ERR_NOT_FOUND,
    ZCSR_FILE_ERR_ALREADY_EXISTS,
    ZCSR_FILE_ERR_ACCESS,
    ZCSR_FILE_ERR_IO,
    ZCSR_FILE_ERR_NO_SPACE,
    ZCSR_FILE_ERR_NOT_DIRECTORY,
    ZCSR_FILE_ERR_IS_DIRECTORY,
    ZCSR_FILE_ERR_UNSUPPORTED,
    ZCSR_FILE_ERR_INTERNAL
} zcsr_file_result_t;

/* File kind.
 * 文件类型。 */
typedef enum zcsr_file_kind {
    ZCSR_FILE_KIND_UNKNOWN = 0,
    ZCSR_FILE_KIND_REGULAR = 1,
    ZCSR_FILE_KIND_DIRECTORY = 2
} zcsr_file_kind_t;

/* File attributes.
 * 文件属性。 */
typedef struct zcsr_file_stat {
    zcsr_file_kind_t kind;
    uint64_t size_bytes;
    int64_t modified_time_unix_ns;
} zcsr_file_stat_t;

/* Directory entry.
 * 目录条目。 */
typedef struct zcsr_dir_entry {
    zcsr_file_kind_t kind;
    uint64_t size_bytes;
    int64_t modified_time_unix_ns;
    const char* name;
} zcsr_dir_entry_t;

/* Opaque handles.
 * 不透明句柄。 */
typedef struct zcsr_file zcsr_file_t;
typedef struct zcsr_dir zcsr_dir_t;

/* Seek origin.
 * Seek 起点。 */
typedef enum zcsr_file_seek_origin {
    ZCSR_FILE_SEEK_BEGIN = 0,
    ZCSR_FILE_SEEK_CURRENT = 1,
    ZCSR_FILE_SEEK_END = 2
} zcsr_file_seek_origin_t;

/* Mount descriptor.
 * Mount 描述符。 */
typedef struct zcsr_mount {
    const char* scheme;     /* e.g. "project", "engine", "user" / 如 "project", "engine", "user" */
    const char* native_path; /* e.g. "C:/projects/mygame" / 如 "C:/projects/mygame" */
    bool read_only;
} zcsr_mount_t;

/* File service handle.
 * 文件服务句柄。 */
typedef struct zcsr_file_service zcsr_file_service_t;

/* === Lifecycle / 生命周期 === */
zcsr_file_service_t* zcsr_file_service_create(void);
void zcsr_file_service_destroy(zcsr_file_service_t* fs);

/* === Mount management / Mount 管理 === */
zcsr_file_result_t zcsr_file_service_mount(zcsr_file_service_t* fs,
                                            const char* scheme,
                                            const char* native_path,
                                            bool read_only);
zcsr_file_result_t zcsr_file_service_unmount(zcsr_file_service_t* fs,
                                               const char* scheme);

/* === Path resolution / 路径解析 === */
/* Resolve a URI (e.g. "project://textures/player.png") to a native path.
 * 把 URI (如 "project://textures/player.png") 解析成原生路径。 */
zcsr_file_result_t zcsr_file_service_resolve(zcsr_file_service_t* fs,
                                               const char* uri,
                                               char* out_native,
                                               size_t out_capacity);

/* === File operations / 文件操作 === */
zcsr_file_result_t zcsr_file_stat(zcsr_file_service_t* fs,
                                   const char* uri,
                                   zcsr_file_stat_t* out_stat);

zcsr_file_result_t zcsr_file_exists(zcsr_file_service_t* fs,
                                     const char* uri,
                                     bool* out_exists);

/* === Directory operations / 目录操作 === */
zcsr_file_result_t zcsr_dir_open(zcsr_file_service_t* fs,
                                  const char* uri,
                                  zcsr_dir_t** out_dir);
zcsr_file_result_t zcsr_dir_next(zcsr_file_service_t* fs,
                                  zcsr_dir_t* dir,
                                  zcsr_dir_entry_t* out_entry);
zcsr_file_result_t zcsr_dir_close(zcsr_file_service_t* fs,
                                   zcsr_dir_t* dir);

zcsr_file_result_t zcsr_dir_create(zcsr_file_service_t* fs,
                                     const char* uri);
zcsr_file_result_t zcsr_dir_create_recursive(zcsr_file_service_t* fs,
                                              const char* uri);

/* === File read/write / 文件读写 === */
zcsr_file_result_t zcsr_file_open_read(zcsr_file_service_t* fs,
                                        const char* uri,
                                        zcsr_file_t** out_file);
zcsr_file_result_t zcsr_file_open_write(zcsr_file_service_t* fs,
                                           const char* uri,
                                           zcsr_file_t** out_file);
zcsr_file_result_t zcsr_file_read(zcsr_file_service_t* fs,
                                   zcsr_file_t* file,
                                   void* buffer,
                                   size_t capacity,
                                   size_t* out_bytes_read);
zcsr_file_result_t zcsr_file_write(zcsr_file_service_t* fs,
                                     zcsr_file_t* file,
                                     const void* data,
                                     size_t size,
                                     size_t* out_bytes_written);
zcsr_file_result_t zcsr_file_seek(zcsr_file_service_t* fs,
                                   zcsr_file_t* file,
                                   int64_t offset,
                                   zcsr_file_seek_origin_t origin,
                                   uint64_t* out_position);
zcsr_file_result_t zcsr_file_close(zcsr_file_service_t* fs,
                                    zcsr_file_t* file);

/* === File management / 文件管理 === */
zcsr_file_result_t zcsr_file_delete(zcsr_file_service_t* fs,
                                     const char* uri);
zcsr_file_result_t zcsr_dir_delete(zcsr_file_service_t* fs,
                                   const char* uri);
zcsr_file_result_t zcsr_file_rename(zcsr_file_service_t* fs,
                                      const char* from_uri,
                                      const char* to_uri);
zcsr_file_result_t zcsr_file_copy(zcsr_file_service_t* fs,
                                    const char* from_uri,
                                    const char* to_uri);

#ifdef __cplusplus
}
#endif

#endif /* ZCSR_FILE_SERVICE_H */
