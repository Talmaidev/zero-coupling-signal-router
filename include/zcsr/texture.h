#ifndef ZCSR_TEXTURE_H
#define ZCSR_TEXTURE_H
#ifdef __cplusplus
extern "C" {
#endif
/* Texture color-space contract.
 *
 * The GPU path uses the opaque zcsr_gl_texture handle; this header only
 * declares the explicit texture encoding enum used to choose the internal
 * format at upload time. */

/* Texture encodings are explicit because one RGBA8 byte pattern can mean
 * display-encoded color or linear data. The GPU upload entry point uses this
 * to choose the internal format; it is not a hint that shaders may ignore.
 *
 * DISPLAY  -> GL_SRGB8_ALPHA8; bytes are display-encoded and the sampler
 *             decodes them to linear (path A's default working space).
 * SRGB     -> GL_SRGB8_ALPHA8; identical storage/sampling to DISPLAY, kept
 *             as a semantic label for path B authoring.
 * LINEAR   -> GL_RGBA8; bytes are linear data, sampled as-is.
 *
 * Path A (screen-space sprites/UI) accepts DISPLAY only. The sampler decodes
 * the texel and the CPU submission decodes tint/flat color; the shader writes
 * only linear values into the unified RGBA16F frame, and present applies the
 * final color-pipeline LUT. Feeding it SRGB or LINEAR would double-decode or
 * skip a decode. Path B's G-buffer is RGBA16F linear and accepts any of the
 * three; its sampler/geometry boundary handles the decode. */
typedef enum {
    ZCSR_COLOR_SPACE_DISPLAY = 0,
    ZCSR_COLOR_SPACE_SRGB,
    ZCSR_COLOR_SPACE_LINEAR
} zcsr_texture_color_space;

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_TEXTURE_H */
