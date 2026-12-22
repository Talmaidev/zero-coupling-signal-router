#ifndef ZCSR_ASSETS_H
#define ZCSR_ASSETS_H

/* Asset import entry point for game developers, not only built-in presets:
 *   - Always accepts relative paths; the base directory is configured by the
 *     developer (default ZCSR_ASSET_DIR environment variable, otherwise the
 *     process current directory). The developer may avoid the engine default
 *     textures, fonts, and sounds entirely.
 *   - Textures go through modules/image decode + modules/glrender upload;
 *     sampling follows the current texture quality preset (0 nearest neighbor /
 *     1 bilinear / 2 bilinear+mipmap).
 *   - It holds no global default assets; failure returns false, and the caller
 *     retains its own fallback.
 *
 * Naming boundary (avoid confusing same-named concepts):
 *   - This module is only an import facade above image / glrender / audiomix;
 *     output and scratch both use caller-owned buffers. It is not a resource
 *     manager (zcsr_resource_*: static slots, handles, generation, reference
 *     counting), nor a file service (zcsr_file_service_*: VFS / Mount / path
 *     resolution and IO).
 *   - This module provides no global asset catalog, cache, or import pipeline;
 *     the lifecycle of decoded textures, fonts, and sounds is managed by the
 *     caller and the corresponding render/audio module.
 *
 * 资源导入入口（给 game developer 用，而不是只给内置预设）：
 *   - 一律接受"相对路径"，基准目录由开发者设定（默认 ZCSR_ASSET_DIR 环境变量，
 *     否则进程当前目录）。开发者可以完全不使用引擎默认纹理/字体/音效。
 *   - 纹理走 modules/image 解码 + modules/glrender 上传，采样方式跟随当前
 *     纹理质量预设（0 最近邻 / 1 双线性 / 2 双线性+mipmap）。
 *   - 不持有任何全局默认资产；失败返回 false，调用方保留自己的回退。
 *
 * 命名边界（避免与同名概念混淆）：
 *   - 本模块只是 image / glrender / audiomix 之上的导入门面，输出与 scratch 均走
 *     调用方缓冲；它不是资源管理器（zcsr_resource_*：静态槽位、句柄、generation、
 *     引用计数），也不是文件服务（zcsr_file_service_*：VFS / Mount / 路径解析与 IO）。
 *   - 本模块不提供全局 asset catalog、缓存或导入 Pipeline；已解码纹理/字体/音效的
 *     生命周期由调用方与对应渲染/音频模块管理。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "zcsr/gl_render.h"
#include "zcsr/audio_mix.h"
#ifdef __cplusplus
extern "C" {
#endif

#define ZCSR_ASSET_PATH_CAP 512

/* Set the base directory for relative paths; NULL/"" restores the default:
 * ZCSR_ASSET_DIR or cwd.
 * 设定相对路径的基准目录（NULL/"" 恢复默认：ZCSR_ASSET_DIR 或 cwd）。 */
bool zcsr_assets_set_base_dir(const char* dir);

/* Android only: bind the APK's AAssetManager so relative reads come from
 * assets/ inside the APK instead of fopen(). Pass activity->assetManager once
 * at startup; on other platforms this is a harmless false. This is a platform
 * binding, not a per-asset call: every zcsr_assets_* read then works unchanged.
 * 仅 Android：绑定 APK 的 AAssetManager，使相对读取来自 APK 内 assets/ 而非
 * fopen()。启动时传入 activity->assetManager 一次；其他平台为无害 false。这是
 * 平台 binding，不是逐资产调用：之后所有 zcsr_assets_* 读取行为不变。 */
bool zcsr_assets_set_android_asset_manager(void* asset_manager);

/* Read a relative asset into caller storage. On Android, an APK asset is
 * preferred; filesystem path is the fallback. No heap allocation.
 * 将相对资产读入调用方存储。Android 优先 APK asset；文件系统路径为回退。
 * 无堆分配。 */
bool zcsr_assets_read(const char* relative, void* out, size_t capacity, size_t* out_len);

/* Resolve a relative path to an actual path; absolute paths are returned
 * unchanged.
 * 把相对路径解析成实际路径；已是绝对路径时原样返回。 */
bool zcsr_assets_resolve(const char* relative, char* out, int cap);

/* Load PNG/JPEG/BMP/GIF/WebP as a GPU texture (T0 set, see zcsr_image_format).
 * On success w/h may be NULL. encoded/arena are caller-owned buffers; this
 * function allocates no heap memory. encoded_bytes smaller than the file size
 * returns false; arena_bytes must hold decode scratch and w*h*4 output, and the
 * caller estimates capacity from the image size.
 *
 * 加载 PNG/JPEG/BMP/GIF/WebP 为 GPU 纹理（T0 集合，见 zcsr_image_format）。
 * 成功后 w/h 可空。
 * encoded/arena 均为调用方自有缓冲；本函数不再分配堆内存。
 * encoded_bytes 不足文件大小时返回 false；arena_bytes 同时容纳解码 scratch
 * 与 w*h*4 输出，调用方按图片尺寸自行估算。 */
bool zcsr_assets_texture_with_buffers(zcsr_gl_renderer* r, const char* relative,
                                      unsigned char* encoded, size_t encoded_bytes,
                                      void* arena, size_t arena_bytes,
                                      zcsr_gl_texture* out_tex, int* out_w, int* out_h);

/* Override the UI font with the developer's own TTF (relative path;
 * pixel_height is the font size). buffer/bytes are caller-owned buffers (read
 * font bytes first, then use them as font instance/rasterization scratch);
 * capacity is estimated from the glrender font buffer byte requirement, and this
 * function allocates no heap memory.
 *
 * 用开发者自己的 TTF 覆盖 UI 字体（相对路径，pixel_height 为字号）。
 * buffer/bytes 是调用方自有缓冲（先读入字体字节，再作为字体实例/光栅化
 * scratch）；容量按 glrender 字体缓冲字节需求估算，本函数不分配堆内存。 */
bool zcsr_assets_font(zcsr_gl_renderer* r, const char* relative, int pixel_height,
                      void* buffer, size_t bytes);

/* Register the developer's own WAV (PCM16 / 44.1kHz); id is the name used at
 * playback.
 * 注册开发者自己的 WAV（PCM16 / 44.1kHz），id 是播放时使用的名字。 */
bool zcsr_assets_sound(zcsr_mixer* m, const char* id, const char* relative);

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_ASSETS_H */
