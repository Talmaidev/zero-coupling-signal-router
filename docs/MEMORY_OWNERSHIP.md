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
4. Zero-heap is a policy target, not a claim that every current function is
   heap-free. The entries below are known violations, not exceptions. New
   zcsr-owned `malloc`/`calloc`/`realloc`/`free` calls are forbidden.
5. Third-party libraries may allocate inside their own API implementations.
   Those allocations are excluded only when the library owns and releases them;
   a zcsr-owned state structure allocated with a third-party allocator remains a
   zcsr violation.

## Public API ownership table

| API | Allocation | Owner | Release / lifetime | Failure contract |
|---|---|---|---|---|
| `zcsr_scene_io_serialize(const zcsr_scene*, char** out_text, size_t* out_size)` | libc `malloc`/`realloc` inside the call | caller | caller calls `free(*out_text)` | on failure `*out_text = NULL`, `*out_size = 0` |
| `zcsr_scene_io_deserialize(const char*, size_t, zcsr_scene*)` | internal `malloc` for a temporary scene | library | released before return | returns `zcsr_scene_io_result`; input scene is not retained |
| `zcsr_scene_io_save(const zcsr_scene*, const char* path)` | internal serialize buffer | library | released before return | returns `zcsr_scene_io_result`; no caller-owned buffer |
| `zcsr_scene_io_load(zcsr_scene*, const char* path)` | internal `realloc` for file text | library | released before return | returns `zcsr_scene_io_result`; caller owns only the scene |
| `zcsr_video_open(const char* path, zcsr_video_error*)` | `calloc` for the opaque handle and backend state | caller | `zcsr_video_close(handle)` | NULL on failure; `out_error` receives the reason |
| `zcsr_video_read_frame(zcsr_video*, void* buffer, size_t capacity, zcsr_video_frame*)` | none | caller | caller owns `buffer` | returns `zcsr_video_error`; capacity is checked |
| `zcsr_music_load(const void* encoded, size_t len, zcsr_music_format, void* buffer, size_t bytes)` | caller supplies the main instance buffer; FFmpeg backend allocates `zcsr_ffmpeg_backend` with `av_mallocz` | caller for the buffer; library for backend state | `zcsr_music_destroy(handle)` | NULL on invalid data or insufficient buffer; `zcsr_music_buffer_bytes_required()` gives the minimum |
| `zcsr_music_get_cover(const zcsr_music*, void* buffer, size_t capacity)` | none | caller | caller owns `buffer` | false when capacity is insufficient; `zcsr_music_cover_bytes_required()` gives the minimum |
| `zcsr_gl_create(zcsr_surface*, void* buffer, size_t bytes)` | none; placement into caller buffer | caller | `zcsr_gl_destroy(handle)`; buffer must outlive the handle | NULL when `bytes < zcsr_gl_renderer_bytes_required()` |
| `zcsr_gl_renderer_bytes_required(void)` | none | n/a | n/a | returns the exact required byte count |

## Known violations (zcsr-owned heap)

The authoritative per-call list is `docs/DEVIATIONS.md`. The current public
surface is:

- `zcsr_scene_io_serialize` returns a libc-allocated `char*`; the caller frees it.
- `zcsr_scene_io_deserialize` and `zcsr_scene_io_load` allocate internal
  temporary scene/text storage and free it before return.
- `zcsr_video_open` returns a libc-allocated opaque handle; `zcsr_video_close` frees it.
- `zcsr_music_load` uses an FFmpeg-allocated backend state object;
  `zcsr_music_destroy` releases it.

These are violations of the zero-heap policy target. They are not exceptions and
must not be described as "zero-heap" in release material.
