/* modules/sprite/sprite.c — camera-aware GL sprite component.
 * Draws zcsr_sprite_instance entities through the existing glrender public
 * API only (no glrender internals touched). Zero heap, no module state.
 *
 * 相机感知的 GL 精灵组件。仅通过现有 glrender 公共 API 绘制 zcsr_sprite_instance
 * 实体（不触碰 glrender 内部）。零堆、无模块状态。 */
#include "zcsr/sprite.h"
#include "zcsr/gl_render.h"
#include "zcsr/gl_render_l2d_geo.h"
#include <math.h>

void zcsr_sprite_draw_at_height(zcsr_gl_renderer* r,
                                const zcsr_camera_2_5d* cam,
                                const zcsr_transform* tr,
                                const zcsr_sprite_instance* sp,
                                float ground_z)
{
    const zcsr_sprite_asset* asset;
    float px;
    float py;
    float pw;
    float ph;
    bool flip_x;
    bool flip_y;
    zcsr_gl_sprite s;

    if (r == NULL || cam == NULL || tr == NULL || sp == NULL) return;
    asset = sp->asset;
    if (asset == NULL || asset->tex == 0u) return;

    zcsr_camera_2_5d_world_to_px(cam, tr->x, tr->y, ground_z, &px, &py);
    flip_x = tr->scale_x < 0.0f;
    flip_y = tr->scale_y < 0.0f;
    pw = zcsr_camera_2_5d_world_to_px_size(cam, asset->w * fabsf(tr->scale_x));
    ph = zcsr_camera_2_5d_world_to_px_size(cam, asset->h * fabsf(tr->scale_y));

    if (asset->u0 == 0.0f && asset->v0 == 0.0f && asset->u1 == 1.0f && asset->v1 == 1.0f) {
        /* whole texture: the sprite path carries rotation about the center */
        s.tex = asset->tex;
        s.dst.x = px - pw * 0.5f;
        s.dst.y = py - ph * 0.5f;
        s.dst.w = pw;
        s.dst.h = ph;
        s.rotation = tr->rotation;
        s.r = sp->r;
        s.g = sp->g;
        s.b = sp->b;
        s.a = sp->a;
        s.mode = (zcsr_color_mode)0; /* MULTIPLY — default tint behavior */
        s.amount = 0.0f;
        s.flip_x = flip_x;
        s.flip_y = flip_y;
        zcsr_gl_submit(r, &s);
    } else {
        /* atlas sub-rect: same rotation/flip channel as the whole-texture path */
        zcsr_gl_queue_atlas_sprite_rot(r, asset->tex,
                                       px - pw * 0.5f, py - ph * 0.5f, pw, ph,
                                       tr->rotation,
                                       asset->u0, asset->v0, asset->u1, asset->v1,
                                       sp->r, sp->g, sp->b, sp->a,
                                       flip_x, flip_y);
    }
}

void zcsr_sprite_draw(zcsr_gl_renderer* r,
                      const zcsr_camera_2d* cam,
                      const zcsr_transform* tr,
                      const zcsr_sprite_instance* sp)
{
    const zcsr_sprite_asset* asset;
    float px;
    float py;
    float pw;
    float ph;
    bool flip_x;
    bool flip_y;
    zcsr_gl_sprite s;

    if (r == NULL || cam == NULL || tr == NULL || sp == NULL) return;
    asset = sp->asset;
    if (asset == NULL || asset->tex == 0u) return;

    zcsr_camera_2d_world_to_px(cam, tr->x, tr->y, &px, &py);
    flip_x = tr->scale_x < 0.0f;
    flip_y = tr->scale_y < 0.0f;
    pw = zcsr_camera_2d_world_to_px_size(cam, asset->w * fabsf(tr->scale_x));
    ph = zcsr_camera_2d_world_to_px_size(cam, asset->h * fabsf(tr->scale_y));

    if (asset->u0 == 0.0f && asset->v0 == 0.0f && asset->u1 == 1.0f && asset->v1 == 1.0f) {
        s.tex = asset->tex;
        s.dst.x = px - pw * 0.5f;
        s.dst.y = py - ph * 0.5f;
        s.dst.w = pw;
        s.dst.h = ph;
        s.rotation = tr->rotation;
        s.r = sp->r;
        s.g = sp->g;
        s.b = sp->b;
        s.a = sp->a;
        s.mode = (zcsr_color_mode)0;
        s.amount = 0.0f;
        s.flip_x = flip_x;
        s.flip_y = flip_y;
        zcsr_gl_submit(r, &s);
    } else {
        zcsr_gl_queue_atlas_sprite_rot(r, asset->tex,
                                       px - pw * 0.5f, py - ph * 0.5f, pw, ph,
                                       tr->rotation,
                                       asset->u0, asset->v0, asset->u1, asset->v1,
                                       sp->r, sp->g, sp->b, sp->a,
                                       flip_x, flip_y);
    }
}

/* Lit sprite: convert a transform + sprite_instance into a world-space textured
 * quad and submit it to the Light2D G-buffer. Caller MUST already be inside an
 * open geometry phase (after zcsr_gl_l2d_geo_begin_2d / begin_2_5d, before geo_end).
 *
 * Contract (RENDER2D_CONTRACT §14.4):
 *   pivot = center (tr->x/tr->y is the sprite center, no pivot enum)
 *   size  = asset.w/h * |scale_x/y| (world units, NOT texels; negative scale mirrors UV)
 *   corners: local rect (-hw,-hh),(hw,-hh),(hw,hh),(-hw,hh) rotated about center,
 *            then translated to (tr->x, tr->y, ground_z)
 *   uv    : per-corner sub-rect, mirrored when scale_x/scale_y is negative
 *   normal: (0,0,1) for horizontal ground sprites (v1 limit)
 *   tint  : instance r,g,b,a (display-domain multiply)
 *   emissive: (0,0,0,0) v1 (per-sprite emissive is a future extension slot)
 */
void zcsr_sprite_draw_lit(zcsr_gl_renderer* r,
                          const zcsr_transform* tr,
                          const zcsr_sprite_instance* sp,
                          float ground_z)
{
    const zcsr_sprite_asset* asset;
    float hw, hh;
    float c, s;
    float lx0, ly0, lx1, ly1, lx2, ly2, lx3, ly3;
    float corners[12];
    float uv[8];
    float tint[4];
    bool flip_x, flip_y;
    const float normal[3] = { 0.0f, 0.0f, 1.0f };
    const float emissive[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

    if (r == NULL || tr == NULL || sp == NULL) return;
    asset = sp->asset;
    if (asset == NULL || asset->tex == 0u) return;

    flip_x = tr->scale_x < 0.0f;
    flip_y = tr->scale_y < 0.0f;
    hw = asset->w * fabsf(tr->scale_x) * 0.5f;
    hh = asset->h * fabsf(tr->scale_y) * 0.5f;

    c = cosf(tr->rotation);
    s = sinf(tr->rotation);

    /* local corners (centered at origin), then rotate, then translate */
    lx0 = -hw; ly0 = -hh;
    lx1 =  hw; ly1 = -hh;
    lx2 =  hw; ly2 =  hh;
    lx3 = -hw; ly3 =  hh;

    corners[0]  = lx0 * c - ly0 * s + tr->x;
    corners[1]  = lx0 * s + ly0 * c + tr->y;
    corners[2]  = ground_z;

    corners[3]  = lx1 * c - ly1 * s + tr->x;
    corners[4]  = lx1 * s + ly1 * c + tr->y;
    corners[5]  = ground_z;

    corners[6]  = lx2 * c - ly2 * s + tr->x;
    corners[7]  = lx2 * s + ly2 * c + tr->y;
    corners[8]  = ground_z;

    corners[9]  = lx3 * c - ly3 * s + tr->x;
    corners[10] = lx3 * s + ly3 * c + tr->y;
    corners[11] = ground_z;

    uv[0] = flip_x ? asset->u1 : asset->u0;
    uv[1] = flip_y ? asset->v1 : asset->v0;
    uv[2] = flip_x ? asset->u0 : asset->u1;
    uv[3] = flip_y ? asset->v1 : asset->v0;
    uv[4] = flip_x ? asset->u0 : asset->u1;
    uv[5] = flip_y ? asset->v0 : asset->v1;
    uv[6] = flip_x ? asset->u1 : asset->u0;
    uv[7] = flip_y ? asset->v0 : asset->v1;

    tint[0] = sp->r; tint[1] = sp->g; tint[2] = sp->b; tint[3] = sp->a;

    zcsr_gl_l2d_geo_tex_face(r, asset->tex, corners, uv, tint, normal, emissive);
}
