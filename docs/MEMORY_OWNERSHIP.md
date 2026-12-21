# Memory Ownership Contract

This document is normative for every public API that allocates, returns, or
retains memory. If a function is not listed here, it must not allocate.

## Rules

1. A function that returns an owned pointer or opaque handle states the release
   function in its declaration and in this table. The caller must use that
   release function; it must not call `free` on an opaque handle.
2. A function that takes a caller buffer never retains the buffer after return
   unless its declaration explicitly says so. Capacity is in bytes; insufficient
   capacity returns the documented error and leaves the output untouched.
3. A function that allocates internally and releases before return has no
   caller-visible ownership transfer. The allocation is still a known violation
   of the zero-heap policy target if it is zcsr-owned code.
4. Zero-heap is a policy target: zcsr-owned `malloc`/`calloc`/`realloc`/`free`
   calls are violations, not exceptions; new zcsr-owned heap calls are forbidden.
5. Third-party libraries may allocate inside their own API implementations.
   Those allocations are excluded only when the library owns and releases them;
   a zcsr-owned state structure allocated with a third-party allocator remains a
   zcsr violation.
6. A callback registered into a static module slot keeps the fixed, public
   signature; the slot does not carry a runtime context pointer. Private state
   lives in a caller buffer or module-level static pool. Dynamic closure
   registration and per-instance release callbacks are outside the zero-heap
   contract; a resource manager must not invoke a registered release callback
   that frees caller-owned data.

## Public API ownership table

| API | Allocation | Owner | Release / lifetime | Failure contract |
|---|---|---|---|---|
| `zcsr_resource_load(const char*, zcsr_resource_type_t)` / `zcsr_resource_get_data(handle)` | none: 256 static slots, no heap; manager has no lock (concurrent use is a contract violation) | processor/caller own `out_data`; manager borrows the pointer | `zcsr_resource_unload(handle)` returns the slot only; the manager never frees `out_data`; reload replaces the old pointer without release and bumps the handle generation, so every handle held from the reused/reloaded slot is invalidated | invalid handle, unknown/unsupported type, NULL processor registration, path > 255 chars, data > `UINT32_MAX`, or ref_count above 1024 fails closed; cache dedupe is exact `strcmp` on path+type |
| `zcsr_scene_io_serialize(const zcsr_scene*, char** out_text, size_t* out_size)` | libc `malloc`/`realloc` inside the call | caller | caller releases through `zcsr_scene_io_free_text(*out_text)` | on failure `*out_text = NULL`, `*out_size = 0` |
| `zcsr_scene_io_deserialize(const char*, size_t, zcsr_scene*)` | internal `malloc` for a temporary scene | library | released before return | returns `zcsr_scene_io_result`; input scene is not retained |
| `zcsr_scene_io_save(const zcsr_scene*, const char* path)` | internal serialize buffer | library | released before return | returns `zcsr_scene_io_result`; no caller-owned buffer |
| `zcsr_scene_io_load(zcsr_scene*, const char* path)` | internal `realloc` for file text | library | released before return | returns `zcsr_scene_io_result`; caller owns only the scene |
| `zcsr_video_open(const char* path, zcsr_video_error*)` — facade `struct zcsr_video` | `calloc` for the opaque facade handle | caller | `zcsr_video_close(handle)` frees the facade | NULL on failure; `out_error` receives the reason |
| `zcsr_video_open` FFmpeg backend state (`ff_state`, `modules/video/video_ff.c`) | `calloc` for the FFmpeg state struct | library | freed by `zcsr_video_close`; in-library contexts (AVFormat/AVCodec/AVFrame/AVIO/sws) are DEV-002 third-party allocations | NULL on failure |
| `zcsr_video_open` Media Foundation backend state (`mf_state`, `modules/video/video_mf.c`) | `calloc` for the MF state struct | library | freed by `zcsr_video_close`; COM objects are created/released through the MF API and are not counted as this violation | NULL on failure |
| `zcsr_video_read_frame(zcsr_video*, void* buffer, size_t capacity, zcsr_video_frame*)` | none | caller | caller owns `buffer` | returns `zcsr_video_error`; capacity is checked |
| `zcsr_music_load(const void* encoded, size_t len, zcsr_music_format, void* buffer, size_t bytes)` | caller supplies the main instance buffer; FFmpeg backend allocates `zcsr_ffmpeg_backend` with `av_mallocz` and an AVIO scratch buffer with `av_malloc` | caller for the buffer; library for backend state | `zcsr_music_destroy(handle)` releases the backend state and AVIO buffer | NULL on invalid data or insufficient buffer; `zcsr_music_buffer_bytes_required()` gives the minimum |
| `zcsr_music_get_cover(const zcsr_music*, void* buffer, size_t capacity)` | none | caller | caller owns `buffer` | false when capacity is insufficient; `zcsr_music_cover_bytes_required()` gives the minimum |
| `zcsr_gl_create(zcsr_surface*, void* buffer, size_t bytes)` | none; placement into caller buffer | caller | `zcsr_gl_destroy(handle)`; buffer must outlive the handle | NULL when `bytes < zcsr_gl_renderer_bytes_required()` |
| `zcsr_gl_renderer_bytes_required(void)` | none | n/a | n/a | returns the exact required byte count |
