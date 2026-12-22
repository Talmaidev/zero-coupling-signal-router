#ifndef ZCSR_SPRITE_H
#define ZCSR_SPRITE_H
/* Sprite drawing contract.
 *
 * This file defines only the 2D screen-space / 2D camera sprite path
 * (zcsr_sprite_asset / zcsr_sprite_instance / zcsr_sprite_draw*). It is not the
 * 2.5D scene sprite path; a scene sprite needs pivot, ground sort, layer, and
 * four-corner projection and is defined separately.
 *
 * Runtime rendering is GPU-only. The software batch APIs
 * (zcsr_sprite_batch_init/begin/submit/flush) were removed; production sprites
 * use zcsr_sprite_instance / zcsr_gl_sprite through this header.
 *
 * sprite 绘制契约。
 *
 * 本文件只定义 2D screen-space / 2D camera sprite 路径（zcsr_sprite_asset /
 * zcsr_sprite_instance / zcsr_sprite_draw*）。它不是 2.5D scene sprite 路径；
 * scene sprite 需要 pivot、ground sort、layer 和四角投影，另行定义。
 *
 * 运行时渲染仅使用 GPU。软件批量 API（zcsr_sprite_batch_init/begin/submit/flush）
 * 已移除；生产 sprite 通过本头文件使用 zcsr_sprite_instance / zcsr_gl_sprite。 */
#include <stddef.h>
#include <stdint.h>
#include "zcsr/camera_2d.h"
#include "zcsr/camera_2_5d.h"
#include "zcsr/transform.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct zcsr_gl_renderer zcsr_gl_renderer;
typedef uint32_t zcsr_gl_texture;

/* Shared sprite resource (many entities can reference one asset). */
typedef struct {
    zcsr_gl_texture tex;
    float u0, v0, u1, v1;   /* atlas UV sub-rect; 0,0,1,1 = whole texture */
    float w, h;             /* world-space size at scale 1 */
} zcsr_sprite_asset;

/* Sprite instance on an entity. asset == NULL (or tex == 0) draws nothing. */
typedef struct {
    const zcsr_sprite_asset* asset;
    float r, g, b, a;        /* tint; 1,1,1,1 = original */
} zcsr_sprite_instance;

/* Enqueue one sprite into the renderer's current batch: world size and center
 * project through the camera, rotation comes from the transform. Enqueue-only
 * — the caller owns begin/flush. Whole textures and atlas sub-rects both carry
 * rotation; negative scale becomes UV mirroring (flip), never negative GL
 * geometry. */
void zcsr_sprite_draw(zcsr_gl_renderer* r,
                      const zcsr_camera_2d* cam,
                      const zcsr_transform* tr,
                      const zcsr_sprite_instance* sp);

/* Same display-path draw, but with an explicit world height for the 2.5D
 * camera's height-shear term. zcsr_sprite_draw uses the 2D camera (ground
 * height 0); the lit path binds the 2.5D camera. */
void zcsr_sprite_draw_at_height(zcsr_gl_renderer* r,
                                const zcsr_camera_2_5d* cam,
                                const zcsr_transform* tr,
                                const zcsr_sprite_instance* sp,
                                float ground_z);

/* Lit sprite (zcsr_light2d path B): submit a transform + sprite_instance as a
 * world-space textured quad into the G-buffer. Caller must already be inside
 * an open light2d geometry phase (after zcsr_gl_l2d_geo_begin_2d / begin_2_5d, before geo_end).
 * ground_z is the world height of the sprite plane (0 = ground).
 * See RENDER2D_CONTRACT §14.4 for the corner/uv/normal convention. */
void zcsr_sprite_draw_lit(zcsr_gl_renderer* r,
                          const zcsr_transform* tr,
                          const zcsr_sprite_instance* sp,
                          float ground_z);

#ifdef __cplusplus
}
#endif
#endif /* ZCSR_SPRITE_H */
