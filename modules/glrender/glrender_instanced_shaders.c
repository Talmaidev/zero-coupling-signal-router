/* glrender_instanced_shaders.c — GLSL source for the instanced sprite
 * programs. The layout tier is resolved once by glrender_layout.h; this
 * translation unit turns that choice into the vertex contract. The color
 * tier resolves the matching fragment contract. No draw code lives here. */

#include "glrender_instanced_shaders.h"

#include "glrender_gl.h"
#include "glrender_layout.h"
#include "zcsr/color_shader_segments.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* Tier-gated fragment source (color tier). LINEAR_HDR assembles the HSV / OKLab /
 * recolor segments owned by the color pipeline module; DIRECT_SRGB compiles
 * none of those stages and writes the modulation result straight out. The tier
 * is a compile-time macro — there is no per-frame stage switch.
 *
 * Returns NULL when the assembled source exceeds the fixed capacity. The caller
 * must not pass NULL to the shader compiler. */
#define ZCSR_GL_INST_FS_CAP 16384
const char* zcsr_gl_inst_general_fragment_source(void) {
    /* Single renderer / single GL thread (DEV-004). Do not share a renderer
     * across threads; the static assembly buffer is intentionally process-local. */
    static char fs[ZCSR_GL_INST_FS_CAP];
    size_t n = 0;
    bool overflow = false;
#define ZFS_APPEND(...) do { \
        if (!overflow) { \
            int written = snprintf(fs + n, sizeof(fs) - n, __VA_ARGS__); \
            if (written < 0 || (size_t)written >= sizeof(fs) - n) { \
                overflow = true; \
            } else { \
                n += (size_t)written; \
            } \
        } \
    } while (0)
    ZFS_APPEND("%s", ZCSR_GL_GLSL_VERSION);
    ZFS_APPEND("%s", ZCSR_GL_GLSL_FRAGMENT_PRECISION);
    ZFS_APPEND(
"in vec2 v_uv;\n"
"in vec4 v_color;\n"
"in vec2 v_mod;\n"
"in vec4 v_recolor;\n"
"in vec4 v_ramp;\n"
"in vec4 v_glow;\n"
"in vec4 v_chroma;\n"
"in vec4 v_emiss;\n"
"in vec4 v_rim;\n"
"uniform sampler2D u_tex;\n"
"uniform sampler2D u_ramp;\n"
"out vec4 o_color;\n");
    ZFS_APPEND("%s", zcsr_glsl_display_to_linear);
#if ZCSR_COLOR_TIER == ZCSR_COLOR_OPT_LINEAR_HDR
    ZFS_APPEND("%s", zcsr_glsl_hsv_pair);
    ZFS_APPEND("%s", zcsr_glsl_oklab_pair);
    ZFS_APPEND("%s", zcsr_glsl_apply_recolor);
    ZFS_APPEND(
"void main(){\n"
"  vec4 texel = texture(u_tex, v_uv);\n"
"  vec4 tint = vec4(display_to_linear(v_color.rgb), v_color.a);\n"
"  float amount = clamp(v_mod.y, 0.0, 1.0);\n"
"  if (v_mod.x < 0.5) o_color = texel * tint;\n"
"  else if (v_mod.x < 1.5) o_color = mix(texel, tint, amount);\n"
"  else o_color = clamp(texel + tint * amount, 0.0, 1.0);\n"
"  o_color.rgb = apply_recolor(o_color.rgb, v_recolor, v_ramp, v_chroma);\n"
"  if (v_glow.w > 0.0) {\n"
"    vec3 glow = display_to_linear(clamp(v_glow.rgb, 0.0, 1.0));\n"
"    o_color.rgb += glow * (clamp(v_glow.w, 0.0, 1.0) * clamp(o_color.a, 0.0, 1.0));\n"
"  }\n"
"  if (v_emiss.w > 0.0) {\n"
"    /* HDR core: only the bright source pixels emit, and the unclamped\n"
"     * add is resolved once by the frame tonemap. */\n"
"    float src_luma = dot(clamp(texel.rgb, 0.0, 1.0), vec3(0.2126, 0.7152, 0.0722));\n"
"    float core = smoothstep(0.45, 0.95, src_luma);\n"
"    core = core * core;\n"
"    o_color.rgb += display_to_linear(clamp(v_emiss.rgb, 0.0, 1.0)) *\n"
"                   (v_emiss.w * core * clamp(o_color.a, 0.0, 1.0));\n"
"  }\n"
"  if (v_rim.w > 0.0) {\n"
"    /* Alpha silhouette band: this is a separate frost/energy shell, not\n"
"     * a whole-sprite tint. */\n"
"    vec2 px = 1.0 / max(vec2(textureSize(u_tex, 0)), vec2(1.0));\n"
"    float n = max(max(texture(u_tex, v_uv + vec2(px.x, 0.0)).a,\n"
"                      texture(u_tex, v_uv - vec2(px.x, 0.0)).a),\n"
"                  max(texture(u_tex, v_uv + vec2(0.0, px.y)).a,\n"
"                      texture(u_tex, v_uv - vec2(0.0, px.y)).a));\n"
"    float edge = clamp(o_color.a - n, 0.0, 1.0);\n"
"    o_color.rgb += display_to_linear(clamp(v_rim.rgb, 0.0, 1.0)) *\n"
"                   (v_rim.w * edge);\n"
"  }\n"
"}\n");
#else
    /* DIRECT_SRGB: no linear-frame encode pass, no OKLab / recolor / ramp /
     * chroma. The full-program varyings are still declared by the vertex stage;
     * this slim stage never reads them. */
    ZFS_APPEND(
"void main(){\n"
"  vec4 texel = texture(u_tex, v_uv);\n"
"  vec4 tint = vec4(clamp(v_color.rgb, 0.0, 1.0), v_color.a);\n"
"  float amount = clamp(v_mod.y, 0.0, 1.0);\n"
"  if (v_mod.x < 0.5) o_color = texel * tint;\n"
"  else if (v_mod.x < 1.5) o_color = mix(texel, tint, amount);\n"
"  else o_color = clamp(texel + tint * amount, 0.0, 1.0);\n"
"}\n");
#endif
#undef ZFS_APPEND
    return overflow ? NULL : fs;
}

const char* zcsr_gl_inst_general_vertex_source(void) {
#if ZCSR_LAYOUT_USES_PACKED_ATTR
    /* COMPACT 36 B: center/size/UV + one packed uint32 (rotation normalized
     * short, 8-bit alpha, reserved). Tint/recolor/ramp/glow/chroma/emiss/rim
     * slots are not compiled; the matching varyings are zeroed so the shared
     * fragment contract still links. */
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "layout(location=4) in uint i_pack;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "out vec2 v_mod;\n"
        "out vec4 v_recolor;\n"
        "out vec4 v_ramp;\n"
        "out vec4 v_glow;\n"
        "out vec4 v_chroma;\n"
        "out vec4 v_emiss;\n"
        "out vec4 v_rim;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  float rot = float(i_pack & 65535u) * 6.28318530718 / 65536.0;\n"
        "  float c = cos(rot);\n"
        "  float s = sin(rot);\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + vec2(local.x*c - local.y*s, local.x*s + local.y*c);\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  float alpha = float((i_pack >> 16) & 255u) / 255.0;\n"
        "  v_color = vec4(1.0, 1.0, 1.0, alpha);\n"
        "  v_mod = vec2(0.0, 0.0);\n"
        "  v_recolor = vec4(0.0); v_ramp = vec4(0.0); v_glow = vec4(0.0);\n"
        "  v_chroma = vec4(0.0); v_emiss = vec4(0.0); v_rim = vec4(0.0);\n"
        "}\n";
#else
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "layout(location=4) in vec4 i_color;\n"
        "layout(location=5) in float i_rotation;\n"
        "layout(location=6) in float i_amount;\n"
        "layout(location=7) in float i_mode;\n"
        "layout(location=8) in vec4 i_recolor;\n"
        "layout(location=9) in vec4 i_ramp;\n"
        "layout(location=10) in vec4 i_glow;\n"
        "layout(location=11) in vec4 i_chroma;\n"
        "layout(location=12) in vec4 i_emiss;\n"
        "layout(location=13) in vec4 i_rim;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "out vec2 v_mod;\n"
        "out vec4 v_recolor;\n"
        "out vec4 v_ramp;\n"
        "out vec4 v_glow;\n"
        "out vec4 v_chroma;\n"
        "out vec4 v_emiss;\n"
        "out vec4 v_rim;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  float c = cos(i_rotation);\n"
        "  float s = sin(i_rotation);\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + vec2(local.x*c - local.y*s, local.x*s + local.y*c);\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  v_color = i_color; v_mod = vec2(i_mode, i_amount);\n"
        "  v_recolor = i_recolor; v_ramp = i_ramp; v_glow = i_glow; v_chroma = i_chroma;\n"
        "  v_emiss = i_emiss; v_rim = i_rim;\n"
        "}\n";
#endif
    return vs;
}

const char* zcsr_gl_inst_mul_vertex_source(void) {
#if ZCSR_LAYOUT_IS_POS_UV
    /* POS_UV tier: only center / size / UV are uploaded. Tint bakes to white and
     * rotation bakes to zero; there are no loc 4/5 attributes in this tier. */
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + local;\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  v_color = vec4(1.0);\n"
        "}\n";
#elif ZCSR_LAYOUT_USES_PACKED_ATTR
    /* COMPACT tier: center / size / UV + packed rotation/alpha. The packed
     * rotation expands the corner; tint bakes to white, only alpha survives. */
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "layout(location=4) in uint i_pack;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  float rot = float(i_pack & 65535u) * 6.28318530718 / 65536.0;\n"
        "  float c = cos(rot);\n"
        "  float s = sin(rot);\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + vec2(local.x*c - local.y*s, local.x*s + local.y*c);\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  float alpha = float((i_pack >> 16) & 255u) / 255.0;\n"
        "  v_color = vec4(1.0, 1.0, 1.0, alpha);\n"
        "}\n";
#else
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "layout(location=4) in vec4 i_color;\n"
        "layout(location=5) in float i_rotation;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  float c = cos(i_rotation);\n"
        "  float s = sin(i_rotation);\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + vec2(local.x*c - local.y*s, local.x*s + local.y*c);\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  v_color = i_color;\n"
        "}\n";
#endif
    return vs;
}

const char* zcsr_gl_inst_mul_fragment_source(void) {
    static const char* fs =
        ZCSR_GL_GLSL_VERSION
        ZCSR_GL_GLSL_FRAGMENT_PRECISION
        "in vec2 v_uv;\n"
        "in vec4 v_color;\n"
        "uniform sampler2D u_tex;\n"
        "out vec4 o_color;\n"
        "vec3 display_to_linear(vec3 c){\n"
        "  c = clamp(c, 0.0, 1.0);\n"
        "  vec3 lo = c / 12.92;\n"
        "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
        "  return mix(lo, hi, step(vec3(0.04045), c));\n"
        "}\n"
        "void main(){\n"
        "  vec4 texel = texture(u_tex, v_uv);\n"
        "  vec4 tint = vec4(display_to_linear(v_color.rgb), v_color.a);\n"
        "  o_color = texel * tint;\n"
        "}\n";
    return fs;
}

const char* zcsr_gl_inst_plain_vertex_source(void) {
    static const char* vs =
        ZCSR_GL_GLSL_VERSION
        "layout(location=0) in vec2 a_corner;\n"
        "layout(location=1) in vec2 i_center;\n"
        "layout(location=2) in vec2 i_size;\n"
        "layout(location=3) in vec4 i_uv;\n"
        "layout(location=4) in float i_rotation;\n"
        "layout(location=5) in float i_alpha;\n"
        "uniform vec2 u_view;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_color;\n"
        "void main(){\n"
        "  vec2 halfsize = i_size * 0.5;\n"
        "  float c = cos(i_rotation);\n"
        "  float s = sin(i_rotation);\n"
        "  vec2 local = a_corner * halfsize;\n"
        "  vec2 pos = i_center + vec2(local.x*c - local.y*s, local.x*s + local.y*c);\n"
        "  gl_Position = vec4((pos.x / u_view.x) * 2.0 - 1.0, 1.0 - (pos.y / u_view.y) * 2.0, 0.0, 1.0);\n"
        "  vec2 t = a_corner * 0.5 + 0.5;\n"
        "  v_uv = mix(i_uv.xy, i_uv.zw, t);\n"
        "  v_color = vec4(1.0, 1.0, 1.0, i_alpha);\n"
        "}\n";
    return vs;
}

const char* zcsr_gl_inst_plain_fragment_source(void) {
#if ZCSR_COLOR_TIER == ZCSR_COLOR_OPT_LINEAR_HDR
    /* LINEAR_HDR: decode the (white) tint rgb through the same display->linear
     * transfer the general program uses; alpha passes through untouched. */
    static const char* fs =
        ZCSR_GL_GLSL_VERSION
        ZCSR_GL_GLSL_FRAGMENT_PRECISION
        "in vec2 v_uv;\n"
        "in vec4 v_color;\n"
        "uniform sampler2D u_tex;\n"
        "out vec4 o_color;\n"
        "vec3 display_to_linear(vec3 c){\n"
        "  c = clamp(c, 0.0, 1.0);\n"
        "  vec3 lo = c / 12.92;\n"
        "  vec3 hi = pow((c + 0.055) / 1.055, vec3(2.4));\n"
        "  return mix(lo, hi, step(vec3(0.04045), c));\n"
        "}\n"
        "void main(){\n"
        "  vec4 texel = texture(u_tex, v_uv);\n"
        "  vec4 tint = vec4(display_to_linear(v_color.rgb), v_color.a);\n"
        "  o_color = texel * tint;\n"
        "}\n";
#else
    /* DIRECT_SRGB: slim stage, no linear decode; matches the general DIRECT_SRGB
     * MULTIPLY branch (tint rgb clamped, alpha through). */
    static const char* fs =
        ZCSR_GL_GLSL_VERSION
        ZCSR_GL_GLSL_FRAGMENT_PRECISION
        "in vec2 v_uv;\n"
        "in vec4 v_color;\n"
        "uniform sampler2D u_tex;\n"
        "out vec4 o_color;\n"
        "void main(){\n"
        "  vec4 texel = texture(u_tex, v_uv);\n"
        "  vec4 tint = vec4(clamp(v_color.rgb, 0.0, 1.0), v_color.a);\n"
        "  o_color = texel * tint;\n"
        "}\n";
#endif
    return fs;
}
