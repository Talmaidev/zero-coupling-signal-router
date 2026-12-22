/* file_service.c — ZCSR unified file service implementation.
 *
 * VFS / Mount management and path resolution.
 *
 * Security boundary (lexical layer, not a complete sandbox):
 * - This service only performs lexical path normalization, mount-root containment
 *   checks, and read-only permission decisions; it does not parse filesystem
 *   objects themselves.
 * - Symlink / junction / hard links are invisible at the lexical layer: links
 *   targeting outside the mount root may still escape this boundary and remain a
 *   residual risk. This layer does not claim a complete filesystem sandbox; strong
 *   isolation must be handled at the platform backend or host process boundary.
 *
 * file_service.c — ZCSR 统一文件服务实现
 *
 * VFS / Mount 管理，路径解析
 *
 * 安全边界（词法层，非完整沙箱）：
 * - 本服务只做路径词法规范化、mount 根 containment 校验与 read-only 权限判断，
 *   不解析文件系统对象本身。
 * - symlink / junction / 硬链接在词法层不可见：指向 mount 根之外目标的链接仍可能
 *   逃逸出本次定界，属于残余风险。本层不宣称实现了完整文件系统沙箱；需要强隔离
 *   的场景必须在平台后端或宿主进程边界上另行处理。
 */
#include "zcsr/file_service.h"
#include "zcsr/diagnostics.h"
#include "zcsr/platform_predicates.h"
#include "file_service_internal.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

/* Path containment compares mount roots and children. Windows filenames are
 * case-insensitive; POSIX paths are compared exactly. The exact POSIX rule is
 * fail-closed on case-insensitive macOS volumes: a case variant is denied,
 * never treated as the same directory. It also prevents /tmp/base from
 * accepting /tmp/BASE/secret on Linux. Keep the ASCII fold only for Windows.
 *
 * 路径 containment 比较 mount 根与子路径。Windows 文件名大小写不敏感；POSIX 路径
 * 精确比较。POSIX 精确规则在大小写不敏感的 macOS 卷上 fail-closed：大小写变体被
 * 拒绝，绝不视为同一目录。它也防止 Linux 上 /tmp/base 接受 /tmp/BASE/secret。
 * ASCII 折叠仅保留给 Windows。 */
#if ZCSR_PLATFORM_IS_WINDOWS
static int zcsr_path_ascii_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (int)(c - 'A' + 'a') : (int)c;
}

static int zcsr_path_cmp(const char* a, const char* b) {
    size_t i = 0u;
    for (;;) {
        int ca = zcsr_path_ascii_lower((unsigned char)a[i]);
        int cb = zcsr_path_ascii_lower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (a[i] == '\0') break;
        ++i;
    }
    return 0;
}

static int zcsr_path_ncmp(const char* a, const char* b, size_t n) {
    size_t i = 0u;
    while (i < n) {
        int ca = zcsr_path_ascii_lower((unsigned char)a[i]);
        int cb = zcsr_path_ascii_lower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (a[i] == '\0') break;
        ++i;
    }
    return 0;
}
#else
static int zcsr_path_cmp(const char* a, const char* b) {
    return strcmp(a, b);
}

static int zcsr_path_ncmp(const char* a, const char* b, size_t n) {
    return strncmp(a, b, n);
}
#endif

#define ZCSR_MAX_MOUNTS 16
#define ZCSR_MAX_URI_LEN 512
#define ZCSR_MAX_PATH_LEN 256
#define ZCSR_FILE_SERVICE_POOL_CAPACITY 4

typedef struct zcsr_mount_entry {
    char scheme[64];
    char native_path[ZCSR_MAX_PATH_LEN];
    bool read_only;
    bool used;
} zcsr_mount_entry_t;

struct zcsr_file_service {
    zcsr_mount_entry_t mounts[ZCSR_MAX_MOUNTS];
};

/* Fixed service pool: under the zero-heap policy, create/destroy must not use
 * calloc/free. Service handles are used only within the main-thread lifetime;
 * capacity counts concurrently open file services from the host.
 *
 * 固定服务池：Zero-Heap Policy 下不允许 create/destroy 走 calloc/free。
 * 服务句柄只在主线程生命周期内使用；容量按宿主同时打开的 file service 计。 */
static struct zcsr_file_service g_file_services[ZCSR_FILE_SERVICE_POOL_CAPACITY];
static bool g_file_service_used[ZCSR_FILE_SERVICE_POOL_CAPACITY];

/* Internal: path normalization plus .. traversal prevention.
 *
 * Returns true: normalization completed and the result was fully written to path
 * (not truncated).
 * Returns false: invalid argument, input exceeds the internal buffer, or the
 * result does not fit in caller capacity cap (truncated); path content is then
 * indeterminate, and the caller must treat it as an error and must not continue
 * using the path.
 *
 * Root semantics must be preserved:
 *   C:\Users\x  -> C:/Users/x      (Windows drive letter, must not become /C:/...)
 *   uirtest     -> uirtest         (relative path, must not become /uirtest)
 *   /tmp/x      -> /tmp/x
 *   //srv/share -> //srv/share
 * The old implementation wrote strtok pointers directly back into the same
 * buffer and unconditionally added a leading '/', breaking both drive letters and
 * relative paths; this version uses a separate output buffer and normalizes
 * segment by segment.
 *
 * 内部：路径规范化 + 防止 .. 穿越。
 *
 * 返回 true：规范化完成，结果完整写入 path（未截断）。
 * 返回 false：入参非法、输入超出内部缓冲，或结果在调用方容量 cap 内放不下
 * （截断）；此时 path 内容不确定，调用方必须按错误处理，不得继续使用该路径。
 *
 * 必须保留路径的根语义：
 *   C:\Users\x  -> C:/Users/x      （Windows 盘符，不能变成 /C:/...）
 *   uirtest     -> uirtest         （相对路径，不能变成 /uirtest）
 *   /tmp/x      -> /tmp/x
 *   //srv/share -> //srv/share
 * 旧实现用 strtok 指针直接回写同一缓冲区，且无条件补前导 '/'，既破坏盘符也
 * 破坏相对路径；这里改为独立输出缓冲区逐段归一化。 */
static bool normalize_path(char* path, size_t cap) {
    char src[1024];
    char out[1024];
    size_t i = 0u, o = 0u, prefix = 0u;
    bool truncated = false;
    /* The output write bound first clamps caller capacity to what the internal
     * buffer can hold; when finally writing back to the caller buffer, the real
     * cap is used, avoiding unconditional out-of-bounds writes based on fixed
     * 1024.
     *
     * out 的写入上界先把调用方容量钳制到内部缓冲能容纳的范围；
     * 最终写回调用方缓冲时再使用真实 cap，避免按固定 1024 无条件写回越界。 */
    size_t out_cap = cap;
    if (out_cap > sizeof(out)) out_cap = sizeof(out);

    if (!path || cap == 0u) return false;
    if (path[0] == '\0') return true;
    if (strlen(path) >= sizeof(src)) return false; /* input already exceeds internal buffer: treat as truncation failure / 输入即超内部缓冲：按截断失败处理 */
    snprintf(src, sizeof(src), "%s", path);
    for (char* p = src; *p; p++) {
        if (*p == '\\') *p = '/';
    }

    /* Keep the root prefix: drive letter, UNC double slash, POSIX single slash.
     * 保留根前缀：盘符、UNC 双斜杠、POSIX 单斜杠。 */
    if (((src[0] >= 'A' && src[0] <= 'Z') || (src[0] >= 'a' && src[0] <= 'z')) &&
        src[1] == ':' && (src[2] == '/' || src[2] == '\0')) {
        out[o++] = src[0];
        out[o++] = ':';
        i = 2u;
        prefix = 2u;
    } else if (src[0] == '/' && src[1] == '/') {
        out[o++] = '/';
        out[o++] = '/';
        i = 2u;
        prefix = 2u;
    } else if (src[0] == '/') {
        out[o++] = '/';
        i = 1u;
        prefix = 1u;
    }

    while (src[i] != '\0') {
        size_t start, len;
        while (src[i] == '/') i++;
        if (src[i] == '\0') break;
        start = i;
        while (src[i] != '\0' && src[i] != '/') i++;
        len = i - start;

        if (len == 1u && src[start] == '.') continue;
        if (len == 2u && src[start] == '.' && src[start + 1] == '.') {
            size_t seg = o;
            bool last_dotdot;
            while (seg > prefix && out[seg - 1u] != '/') seg--;
            last_dotdot = (o - seg == 2u && out[seg] == '.' && out[seg + 1u] == '.');

            if (o > prefix && !last_dotdot) {
                o = seg;
                if (o > prefix && out[o - 1u] == '/') o--;
            } else if (prefix == 0u) {
                /* Relative paths must keep leading "..": build/../pvz is
                 * different from build/pvz. Absolute paths still clamp at /. */
                if (o > 0u && out[o - 1u] != '/') out[o++] = '/';
                if (o + 2u >= out_cap) { truncated = true; break; }
                out[o++] = '.';
                out[o++] = '.';
            }
            continue;
        }

        if (o > 0u && out[o - 1] != '/') out[o++] = '/';
        if (o + len >= out_cap) { truncated = true; break; }
        memcpy(out + o, src + start, len);
        o += len;
    }

    if (truncated) return false;
    if (o == 0u) {
        path[0] = '\0';
        return true;
    }
    out[o] = '\0';
    {
        int w = snprintf(path, cap, "%s", out);
        if (w < 0 || (size_t)w >= cap) return false;
    }
    return true;
}

/* Lexical containment: child (normalized) must equal mount root root, or begin
 * with "root/". Comparison precision follows the host filesystem: Windows is
 * case-insensitive, POSIX is case-sensitive. Drive roots such as "C:" and POSIX
 * root "/" use the same "equal or root prefix + separator" rule, not degenerating
 * to always-pass or always-fail. Prefix comparison must land on a segment
 * boundary: "/roo" must not match "/root"; when root itself already carries a
 * trailing separator, the boundary comes from root. POSIX root "/" has a special
 * case: any absolute path (starting with '/') is under it. Note: this is only a
 * lexical boundary; symlink/junction escape is outside this function's scope.
 *
 * 词法 containment：child（已规范化）必须等于 mount 根 root，或以 "root/" 开头。
 * 比较精度跟随宿主文件系统：Windows 大小写不敏感，POSIX 大小写敏感。盘根
 * （如 "C:"）与 POSIX 根 "/" 走同一套“相等或根前缀 + 分隔符”规则，不会退化成
 * 永远通过或永远失败。前缀比较必须落在段边界上："/roo" 不能命中 "/root"；root
 * 自身已带尾部分隔符时，边界由 root 提供。POSIX 根 "/" 特判：任意绝对路径（以
 * '/' 开头）都在其下。注意：这只是词法边界，symlink/junction 逃逸不在本函数覆盖范围内。 */
static bool path_within_root(const char* root, const char* child) {
    size_t rl, cl;
    if (!root || !child) return false;
    rl = strlen(root);
    cl = strlen(child);
    if (rl == 0u) return false;

    /* POSIX root "/" contains every absolute child.
     * POSIX 根 "/" 包含所有绝对子路径。 */
    if (rl == 1u && root[0] == '/') {
        return child[0] == '/';
    }

    if (cl == rl) return zcsr_path_cmp(root, child) == 0;
    if (cl < rl) return false;

    if (zcsr_path_ncmp(root, child, rl) != 0) return false;
    /* Segment boundary: either root already ends with a separator, or the
     * next child character is one. This rejects "/roo" matching "/root".
     * 段边界：root 已以分隔符结尾，或 child 下一个字符是分隔符。这拒绝 "/roo"
     * 匹配 "/root"。 */
    if (root[rl - 1u] == '/') return true;
    return child[rl] == '/';
}

/* Internal: resolve a URI to a native path. When a mount matches, perform lexical
 * containment check; when out_mount is non-null, return the matched mount entry so
 * write operations can judge read-only permission. A bare native path without
 * mount match has no mount root to check.
 *
 * 内部：把 URI 解析成原生路径。
 * 命中 mount 时做词法 containment 校验；out_mount 非空时回传命中的 mount 条目，
 * 供写操作判断 read_only 权限。未命中 mount 的裸原生路径没有 mount 根可校验。 */
static zcsr_file_result_t resolve_uri_ex(zcsr_file_service_t* fs,
                                         const char* uri,
                                         char* out_native,
                                         size_t out_capacity,
                                         const zcsr_mount_entry_t** out_mount) {
    if (!fs || !uri || !out_native || out_capacity < 2) {
        ZCSR_LOG_ERROR("file_service", "Invalid arguments to resolve_uri");
        return ZCSR_FILE_ERR_ARGUMENT;
    }
    if (out_mount) *out_mount = NULL;

    /* Find the :// separator. 查找 :// 分隔符 */
    const char* sep = strstr(uri, "://");
    if (!sep) {
        /* Not a URI: treat directly as a native path (no mount root, no containment
         * check).
         * 不是 URI，直接当原生路径（无 mount 根，不做 containment 校验）。 */
        int w = snprintf(out_native, out_capacity, "%s", uri);
        if (w < 0 || (size_t)w >= out_capacity) return ZCSR_FILE_ERR_ARGUMENT;
        if (!normalize_path(out_native, out_capacity)) return ZCSR_FILE_ERR_ARGUMENT;
        ZCSR_LOG_DEBUG("file_service", "Resolved native path: %s", out_native);
        return ZCSR_FILE_OK;
    }

    /* Extract scheme. 提取 scheme */
    char scheme[64];
    size_t scheme_len = sep - uri;
    if (scheme_len >= sizeof(scheme)) {
        ZCSR_LOG_ERROR("file_service", "URI scheme too long: %zu", scheme_len);
        return ZCSR_FILE_ERR_ARGUMENT;
    }
    memcpy(scheme, uri, scheme_len);
    scheme[scheme_len] = '\0';

    /* Find mount. 查找 mount */
    for (int i = 0; i < ZCSR_MAX_MOUNTS; i++) {
        if (!fs->mounts[i].used) continue;
        if (strcmp(fs->mounts[i].scheme, scheme) == 0) {
            /* Concatenate: mount_path + '/' + path_after_scheme. For a root mount
             * (native_path already carries a trailing separator such as "/"), do
             * not add another slash, avoiding double slash / UNC misclassification.
             *
             * 拼接：mount_path + '/' + path_after_scheme。根挂载（native_path
             * 已带尾分隔符，如 "/"）不再重复拼斜杠，避免产生双斜杠 / 误判 UNC。 */
            const char* path_part = sep + 3; /* skip :// / 跳过 :// */
            size_t nl = strlen(fs->mounts[i].native_path);
            int w = (nl > 0u && fs->mounts[i].native_path[nl - 1u] == '/')
                    ? snprintf(out_native, out_capacity, "%s%s",
                               fs->mounts[i].native_path, path_part)
                    : snprintf(out_native, out_capacity, "%s/%s",
                               fs->mounts[i].native_path, path_part);
            if (w < 0 || (size_t)w >= out_capacity) return ZCSR_FILE_ERR_ARGUMENT;
            if (!normalize_path(out_native, out_capacity)) return ZCSR_FILE_ERR_ARGUMENT;
            /* Lexical containment: the result must stay inside the mount root;
             * out-of-range is rejected directly.
             * 词法 containment：结果必须落在 mount 根之内；越界直接拒绝。 */
            if (!path_within_root(fs->mounts[i].native_path, out_native)) {
                ZCSR_LOG_ERROR("file_service", "path escapes mount root: %s", uri);
                return ZCSR_FILE_ERR_ACCESS;
            }
            if (out_mount) *out_mount = &fs->mounts[i];
            ZCSR_LOG_DEBUG("file_service", "Resolved %s -> %s", uri, out_native);
            return ZCSR_FILE_OK;
        }
    }

    ZCSR_LOG_WARN("file_service", "No mount found for scheme: %s", scheme);
    return ZCSR_FILE_ERR_NOT_FOUND;
}

static zcsr_file_result_t resolve_uri(zcsr_file_service_t* fs,
                                      const char* uri,
                                      char* out_native,
                                      size_t out_capacity) {
    return resolve_uri_ex(fs, uri, out_native, out_capacity, NULL);
}

/* Write permission check: a read_only mount match is always rejected. A bare
 * native path (no mount match) has no mount-level permission bit and relies on the
 * platform backend's own permission check.
 *
 * 写操作权限判断：命中 read_only mount 一律拒绝。裸原生路径（未命中 mount）
 * 没有 mount 级权限位，沿用平台后端自身的权限检查。 */
static zcsr_file_result_t mount_write_check(const zcsr_mount_entry_t* mount) {
    if (mount && mount->read_only) return ZCSR_FILE_ERR_ACCESS;
    return ZCSR_FILE_OK;
}

zcsr_file_service_t* zcsr_file_service_create(void) {
    for (size_t i = 0u; i < ZCSR_FILE_SERVICE_POOL_CAPACITY; ++i) {
        if (!g_file_service_used[i]) {
            g_file_service_used[i] = true;
            memset(&g_file_services[i], 0, sizeof(g_file_services[i]));
            return &g_file_services[i];
        }
    }
    ZCSR_LOG_ERROR("file_service", "No free file service slots (max %d)",
                   ZCSR_FILE_SERVICE_POOL_CAPACITY);
    return NULL;
}

void zcsr_file_service_destroy(zcsr_file_service_t* fs) {
    if (!fs) return;
    for (size_t i = 0u; i < ZCSR_FILE_SERVICE_POOL_CAPACITY; ++i) {
        if (fs == &g_file_services[i]) {
            if (!g_file_service_used[i]) return;
            memset(&g_file_services[i], 0, sizeof(g_file_services[i]));
            g_file_service_used[i] = false;
            ZCSR_LOG_INFO("file_service", "File service destroyed");
            return;
        }
    }
    ZCSR_LOG_WARN("file_service", "Destroy ignored: handle is not from the service pool");
}

zcsr_file_result_t zcsr_file_service_mount(zcsr_file_service_t* fs,
                                            const char* scheme,
                                            const char* native_path,
                                            bool read_only) {
    char normalized[ZCSR_MAX_PATH_LEN];
    int w;
    if (!fs || !scheme || !native_path) {
        ZCSR_LOG_ERROR("file_service", "Invalid arguments to mount");
        return ZCSR_FILE_ERR_ARGUMENT;
    }

    /* Check whether a mount for the same scheme already exists.
     * 检查是否已经有相同 scheme 的 mount */
    for (int i = 0; i < ZCSR_MAX_MOUNTS; i++) {
        if (fs->mounts[i].used && strcmp(fs->mounts[i].scheme, scheme) == 0) {
            ZCSR_LOG_WARN("file_service", "Mount already exists for scheme: %s", scheme);
            return ZCSR_FILE_ERR_ALREADY_EXISTS;
        }
    }

    /* Normalize the mount root first; if capacity is insufficient (truncation),
     * fail directly instead of continuing to mount with a truncated path.
     *
     * 先规范化 mount 根；容量不够（截断）直接失败，不带着截断路径继续挂载。 */
    w = snprintf(normalized, sizeof(normalized), "%s", native_path);
    if (w < 0 || (size_t)w >= sizeof(normalized)) {
        ZCSR_LOG_ERROR("file_service", "mount native_path too long for capacity %d",
                       (int)sizeof(normalized));
        return ZCSR_FILE_ERR_ARGUMENT;
    }
    if (!normalize_path(normalized, sizeof(normalized))) {
        ZCSR_LOG_ERROR("file_service", "mount native_path normalization truncated: %s", native_path);
        return ZCSR_FILE_ERR_ARGUMENT;
    }
    if (strlen(scheme) >= sizeof(fs->mounts[0].scheme)) {
        ZCSR_LOG_ERROR("file_service", "mount scheme too long: %s", scheme);
        return ZCSR_FILE_ERR_ARGUMENT;
    }

    /* Find a free slot. 查找空闲槽位 */
    for (int i = 0; i < ZCSR_MAX_MOUNTS; i++) {
        if (!fs->mounts[i].used) {
            snprintf(fs->mounts[i].scheme, sizeof(fs->mounts[i].scheme), "%s", scheme);
            snprintf(fs->mounts[i].native_path, sizeof(fs->mounts[i].native_path), "%s", normalized);
            fs->mounts[i].read_only = read_only;
            fs->mounts[i].used = true;
            ZCSR_LOG_INFO("file_service", "Mounted %s -> %s", scheme, normalized);
            return ZCSR_FILE_OK;
        }
    }

    ZCSR_LOG_ERROR("file_service", "No free mount slots (max %d)", ZCSR_MAX_MOUNTS);
    return ZCSR_FILE_ERR_INTERNAL;
}

zcsr_file_result_t zcsr_file_service_unmount(zcsr_file_service_t* fs,
                                               const char* scheme) {
    if (!fs || !scheme) {
        ZCSR_LOG_ERROR("file_service", "Invalid arguments to unmount");
        return ZCSR_FILE_ERR_ARGUMENT;
    }

    for (int i = 0; i < ZCSR_MAX_MOUNTS; i++) {
        if (fs->mounts[i].used && strcmp(fs->mounts[i].scheme, scheme) == 0) {
            fs->mounts[i].used = false;
            ZCSR_LOG_INFO("file_service", "Unmounted %s", scheme);
            return ZCSR_FILE_OK;
        }
    }

    ZCSR_LOG_WARN("file_service", "Mount not found for scheme: %s", scheme);
    return ZCSR_FILE_ERR_NOT_FOUND;
}

zcsr_file_result_t zcsr_file_service_resolve(zcsr_file_service_t* fs,
                                               const char* uri,
                                               char* out_native,
                                               size_t out_capacity) {
    return resolve_uri(fs, uri, out_native, out_capacity);
}

/* === File operation implementation (bridges to platform backend) === /
 * === 文件操作实现（桥接平台后端） === */

zcsr_file_result_t zcsr_file_stat(zcsr_file_service_t* fs,
                                   const char* uri,
                                   zcsr_file_stat_t* out_stat) {
    char native[ZCSR_MAX_URI_LEN];
    zcsr_file_result_t rc = resolve_uri(fs, uri, native, sizeof(native));
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.stat(native, out_stat);
}

zcsr_file_result_t zcsr_file_exists(zcsr_file_service_t* fs,
                                     const char* uri,
                                     bool* out_exists) {
    zcsr_file_stat_t stat;
    zcsr_file_result_t rc;
    if (!out_exists) return ZCSR_FILE_ERR_ARGUMENT;
    rc = zcsr_file_stat(fs, uri, &stat);
    if (rc == ZCSR_FILE_OK) {
        *out_exists = true;
        return ZCSR_FILE_OK;
    }
    /* A missing entry is the only "does not exist" answer; other stat failures
     * (IO / access / internal) must propagate instead of being folded into a
     * false + OK result.
     * 缺失条目是唯一“不存在”的答案；其他 stat 失败（IO / 权限 / 内部错误）必须
     * 向上传播，不能折叠为 false + OK 结果。 */
    if (rc == ZCSR_FILE_ERR_NOT_FOUND) {
        *out_exists = false;
        return ZCSR_FILE_OK;
    }
    *out_exists = false;
    return rc;
}

zcsr_file_result_t zcsr_dir_open(zcsr_file_service_t* fs,
                                  const char* uri,
                                  zcsr_dir_t** out_dir) {
    char native[ZCSR_MAX_URI_LEN];
    zcsr_file_result_t rc = resolve_uri(fs, uri, native, sizeof(native));
    if (rc != ZCSR_FILE_OK) return rc;
    void* dir = NULL;
    rc = zcsr_platform_file_ops.dir_open(native, &dir);
    *out_dir = (zcsr_dir_t*)dir;
    return rc;
}

zcsr_file_result_t zcsr_dir_next(zcsr_file_service_t* fs,
                                  zcsr_dir_t* dir,
                                  zcsr_dir_entry_t* out_entry) {
    (void)fs; /* Directory iteration is backend-global; fs is kept for API symmetry.
               * 目录迭代是后端全局状态；fs 保留用于 API 对称性。 */
    /* The entry-name buffer lives inside the backend directory handle (one per
     * open dir), so interleaved iteration on two handles cannot overwrite each
     * other. out_entry->name points into that handle-owned storage and stays
     * valid until the next zcsr_dir_next on the same handle or zcsr_dir_close.
     *
     * entry-name 缓冲位于后端目录句柄内（每个打开目录一个），因此两个句柄交错
     * 迭代不会互相覆盖。out_entry->name 指向该句柄拥有的存储，在同一句柄下一次
     * zcsr_dir_next 或 zcsr_dir_close 前保持有效。 */
    return zcsr_platform_file_ops.dir_next((void*)dir, out_entry);
}

zcsr_file_result_t zcsr_dir_close(zcsr_file_service_t* fs,
                                   zcsr_dir_t* dir) {
    (void)fs; /* Backend handle is global; fs is kept for API symmetry.
               * 后端句柄是全局状态；fs 保留用于 API 对称性。 */
    return zcsr_platform_file_ops.dir_close((void*)dir);
}

zcsr_file_result_t zcsr_dir_create(zcsr_file_service_t* fs,
                                     const char* uri) {
    char native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, uri, native, sizeof(native), &mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(mount);
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.mkdir(native);
}

zcsr_file_result_t zcsr_dir_create_recursive(zcsr_file_service_t* fs,
                                              const char* uri) {
    /* Implement recursive directory creation. 实现递归创建目录 */
    char native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, uri, native, sizeof(native), &mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(mount);
    if (rc != ZCSR_FILE_OK) return rc;

    if (native[0] == '\0') return ZCSR_FILE_ERR_ARGUMENT;

    /* Keep the root prefix intact and append segments one by one. The old
     * implementation skipped leading separators, which dropped the Windows
     * drive letter ("C:") and the POSIX "/" root; here the prefix is detected
     * first: drive "C:/", UNC "//server/...", POSIX "/" or a relative base.
     *
     * 保持根前缀完整，逐段追加。旧实现跳过前导分隔符，会丢失 Windows 盘符
     * ("C:") 和 POSIX "/" 根；这里先检测前缀：盘符 "C:/"、UNC "//server/..."、
     * POSIX "/" 或相对基路径。 */
    char accum[ZCSR_MAX_URI_LEN];
    size_t i = 0u;

    if (native[1] == ':' &&
        (native[2] == '/' || native[2] == '\0') &&
        ((native[0] >= 'A' && native[0] <= 'Z') ||
         (native[0] >= 'a' && native[0] <= 'z'))) {
        /* Windows drive prefix: "C:/" / Windows 盘符前缀："C:/" */
        accum[0] = native[0];
        accum[1] = ':';
        accum[2] = '/';
        accum[3] = '\0';
        i = 3u;
    } else if (native[0] == '/' && native[1] == '/') {
        /* UNC: keep the leading "//"; server/share are treated like the root.
         * UNC：保留前导 "//"；server/share 按根处理。 */
        accum[0] = '/';
        accum[1] = '/';
        accum[2] = '\0';
        i = 2u;
    } else if (native[0] == '/') {
        /* POSIX root "/" / POSIX 根 "/" */
        accum[0] = '/';
        accum[1] = '\0';
        i = 1u;
    } else {
        /* Relative base: no root prefix. 相对基路径：无根前缀。 */
        accum[0] = '\0';
        i = 0u;
    }

    /* Create layer by layer: append each segment to the current accumulated path
     * and mkdir; already-existing is not an error.
     *
     * 逐层创建：每段拼到当前累计路径后 mkdir；已存在不算错误。 */
    while (native[i] != '\0') {
        size_t start, len, alen;
        while (native[i] == '/') i++;
        if (native[i] == '\0') break;
        start = i;
        while (native[i] != '\0' && native[i] != '/') i++;
        len = i - start;

        alen = strlen(accum);
        if (alen > 0u && accum[alen - 1u] != '/') {
            if (alen + 1u >= sizeof(accum)) return ZCSR_FILE_ERR_ARGUMENT;
            accum[alen++] = '/';
        }
        if (alen + len >= sizeof(accum)) return ZCSR_FILE_ERR_ARGUMENT;
        memcpy(accum + alen, native + start, len);
        accum[alen + len] = '\0';

        zcsr_file_result_t mkdir_rc = zcsr_platform_file_ops.mkdir(accum);
        /* If it already exists, that is not an error. 如果已经存在，不算错误 */
        if (mkdir_rc != ZCSR_FILE_OK && mkdir_rc != ZCSR_FILE_ERR_ALREADY_EXISTS) {
            return mkdir_rc;
        }
    }

    return ZCSR_FILE_OK;
}

zcsr_file_result_t zcsr_file_open_read(zcsr_file_service_t* fs,
                                        const char* uri,
                                        zcsr_file_t** out_file) {
    char native[ZCSR_MAX_URI_LEN];
    zcsr_file_result_t rc = resolve_uri(fs, uri, native, sizeof(native));
    if (rc != ZCSR_FILE_OK) return rc;
    void* file = NULL;
    rc = zcsr_platform_file_ops.open_read(native, &file);
    *out_file = (zcsr_file_t*)file;
    return rc;
}

zcsr_file_result_t zcsr_file_open_write(zcsr_file_service_t* fs,
                                           const char* uri,
                                           zcsr_file_t** out_file) {
    char native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, uri, native, sizeof(native), &mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(mount);
    if (rc != ZCSR_FILE_OK) return rc;
    void* file = NULL;
    rc = zcsr_platform_file_ops.open_write(native, &file);
    *out_file = (zcsr_file_t*)file;
    return rc;
}

zcsr_file_result_t zcsr_file_read(zcsr_file_service_t* fs,
                                   zcsr_file_t* file,
                                   void* buffer,
                                   size_t capacity,
                                   size_t* out_bytes_read) {
    (void)fs; /* Backend handle is global; fs is kept for API symmetry.
               * 后端句柄是全局状态；fs 保留用于 API 对称性。 */
    return zcsr_platform_file_ops.read((void*)file, buffer, capacity, out_bytes_read);
}

zcsr_file_result_t zcsr_file_write(zcsr_file_service_t* fs,
                                     zcsr_file_t* file,
                                     const void* data,
                                     size_t size,
                                     size_t* out_bytes_written) {
    (void)fs; /* Backend handle is global; fs is kept for API symmetry.
               * 后端句柄是全局状态；fs 保留用于 API 对称性。 */
    return zcsr_platform_file_ops.write((void*)file, data, size, out_bytes_written);
}

zcsr_file_result_t zcsr_file_seek(zcsr_file_service_t* fs,
                                   zcsr_file_t* file,
                                   int64_t offset,
                                   zcsr_file_seek_origin_t origin,
                                   uint64_t* out_position) {
    (void)fs; /* Backend handle is global; fs is kept for API symmetry.
               * 后端句柄是全局状态；fs 保留用于 API 对称性。 */
    return zcsr_platform_file_ops.seek((void*)file, offset, (int)origin, out_position);
}

zcsr_file_result_t zcsr_file_close(zcsr_file_service_t* fs,
                                    zcsr_file_t* file) {
    (void)fs; /* Backend handle is global; fs is kept for API symmetry.
               * 后端句柄是全局状态；fs 保留用于 API 对称性。 */
    return zcsr_platform_file_ops.close((void*)file);
}

zcsr_file_result_t zcsr_file_delete(zcsr_file_service_t* fs,
                                     const char* uri) {
    char native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, uri, native, sizeof(native), &mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(mount);
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.delete_file(native);
}

zcsr_file_result_t zcsr_dir_delete(zcsr_file_service_t* fs,
                                   const char* uri) {
    char native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, uri, native, sizeof(native), &mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(mount);
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.delete_dir(native);
}

zcsr_file_result_t zcsr_file_rename(zcsr_file_service_t* fs,
                                      const char* from_uri,
                                      const char* to_uri) {
    char from_native[ZCSR_MAX_URI_LEN];
    char to_native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* from_mount = NULL;
    const zcsr_mount_entry_t* to_mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, from_uri, from_native, sizeof(from_native), &from_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = resolve_uri_ex(fs, to_uri, to_native, sizeof(to_native), &to_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    /* Both rename ends must be writable: delete source, create destination.
     * rename 两端都必须可写：源端删除、目标端创建。 */
    rc = mount_write_check(from_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = mount_write_check(to_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.rename(from_native, to_native);
}

zcsr_file_result_t zcsr_file_copy(zcsr_file_service_t* fs,
                                    const char* from_uri,
                                    const char* to_uri) {
    char from_native[ZCSR_MAX_URI_LEN];
    char to_native[ZCSR_MAX_URI_LEN];
    const zcsr_mount_entry_t* to_mount = NULL;
    zcsr_file_result_t rc = resolve_uri_ex(fs, from_uri, from_native, sizeof(from_native), NULL);
    if (rc != ZCSR_FILE_OK) return rc;
    rc = resolve_uri_ex(fs, to_uri, to_native, sizeof(to_native), &to_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    /* Copy source may be read-only; destination must be writable.
     * copy 源端只读即可，目标端必须可写。 */
    rc = mount_write_check(to_mount);
    if (rc != ZCSR_FILE_OK) return rc;
    return zcsr_platform_file_ops.copy(from_native, to_native);
}
