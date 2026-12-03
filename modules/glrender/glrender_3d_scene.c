#include "glrender_internal.h"
#include "zcsr/gl_render3d_scene.h"

#include <math.h>
#include <string.h>

static bool zcsr_gl_3d_mat4_isfinite(const float m[16]) {
    int i;
    for (i = 0; i < 16; ++i) {
        if (!isfinite(m[i])) return false;
    }
    return true;
}

static bool zcsr_gl_3d_vec3_isfinite(const float v[3]) {
    return v != NULL && isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}

void zcsr_gl_3d_scene_init(zcsr_gl_3d_scene* scene) {
    if (scene == NULL) return;
    memset(scene, 0, sizeof(*scene));
}

int zcsr_gl_3d_scene_add(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                         const float model[16], const float tint[3],
                         bool cast_shadow) {
    zcsr_gl_3d_scene_instance* inst;
    if (scene == NULL || mesh == 0u || model == NULL ||
        !zcsr_gl_3d_mat4_isfinite(model)) {
        return -1;
    }
    if (tint == NULL || !zcsr_gl_3d_vec3_isfinite(tint)) {
        return -1;
    }
    if (scene->count >= ZCSR_GL_3D_MAX_SCENE_INSTANCES) return -1;
    inst = &scene->instances[scene->count];
    inst->mesh = mesh;
    memcpy(inst->model, model, sizeof(inst->model));
    inst->tint[0] = tint[0];
    inst->tint[1] = tint[1];
    inst->tint[2] = tint[2];
    inst->cast_shadow = cast_shadow;
    inst->visible = true;
    return (int)scene->count++;
}

bool zcsr_gl_3d_clip_aabb_visible(const float view_projection[16],
                                  const float world_min[3],
                                  const float world_max[3]) {
    float center[3];
    float half[3];
    float clip_w;
    float clip_x;
    float clip_y;
    float clip_z;
    float planes[6];
    int axis;
    int corner;
    if (view_projection == NULL || world_min == NULL || world_max == NULL) {
        return false;
    }
    if (!zcsr_gl_3d_mat4_isfinite(view_projection) ||
        !zcsr_gl_3d_vec3_isfinite(world_min) ||
        !zcsr_gl_3d_vec3_isfinite(world_max)) {
        return false;
    }
    for (axis = 0; axis < 3; ++axis) {
        if (world_min[axis] > world_max[axis]) return false;
        center[axis] = 0.5f * (world_min[axis] + world_max[axis]);
        half[axis] = 0.5f * (world_max[axis] - world_min[axis]);
    }
    clip_w = view_projection[3] * center[0] +
             view_projection[7] * center[1] +
             view_projection[11] * center[2] +
             view_projection[15];
    clip_x = view_projection[0] * center[0] +
             view_projection[4] * center[1] +
             view_projection[8] * center[2] +
             view_projection[12];
    clip_y = view_projection[1] * center[0] +
             view_projection[5] * center[1] +
             view_projection[9] * center[2] +
             view_projection[13];
    clip_z = view_projection[2] * center[0] +
             view_projection[6] * center[1] +
             view_projection[10] * center[2] +
             view_projection[14];

    /* Clip-space planes: x+w, w-x, y+w, w-y, z+w, w-z. A box is outside when
     * every corner is negative for one plane. */
    planes[0] = clip_x + clip_w;
    planes[1] = clip_w - clip_x;
    planes[2] = clip_y + clip_w;
    planes[3] = clip_w - clip_y;
    planes[4] = clip_z + clip_w;
    planes[5] = clip_w - clip_z;
    for (corner = 0; corner < 8; ++corner) {
        float px = (corner & 1) ? half[0] : -half[0];
        float py = (corner & 2) ? half[1] : -half[1];
        float pz = (corner & 4) ? half[2] : -half[2];
        float v0 = view_projection[0] * px +
                   view_projection[4] * py +
                   view_projection[8] * pz;
        float v1 = view_projection[1] * px +
                   view_projection[5] * py +
                   view_projection[9] * pz;
        float v2 = view_projection[2] * px +
                   view_projection[6] * py +
                   view_projection[10] * pz;
        float v3 = view_projection[3] * px +
                   view_projection[7] * py +
                   view_projection[11] * pz;
        if (planes[0] + v0 + v3 < 0.0f || planes[1] - v0 + v3 < 0.0f ||
            planes[2] + v1 + v3 < 0.0f || planes[3] - v1 + v3 < 0.0f ||
            planes[4] + v2 + v3 < 0.0f || planes[5] - v2 + v3 < 0.0f) {
            return false;
        }
    }
    return true;
}

static bool zcsr_gl_3d_instance_world_aabb(const zcsr_gl_renderer* r,
                                           const zcsr_gl_3d_scene_instance* inst,
                                           float world_min[3],
                                           float world_max[3]) {
    const zcsr_gl_3d_mesh_slot* s;
    float center[3];
    float half[3];
    int axis;
    if (r == NULL || inst == NULL || inst->mesh == 0u ||
        inst->mesh > ZCSR_GL_3D_MAX_MESHES) return false;
    s = &r->g3d_meshes[inst->mesh - 1u];
    if (!s->in_use) return false;
    for (axis = 0; axis < 3; ++axis) {
        center[axis] = 0.5f * (s->bounds_min[axis] + s->bounds_max[axis]);
        half[axis] = 0.5f * (s->bounds_max[axis] - s->bounds_min[axis]);
    }
    for (axis = 0; axis < 3; ++axis) {
        float c = inst->model[0 * 4 + axis] * center[0] +
                  inst->model[1 * 4 + axis] * center[1] +
                  inst->model[2 * 4 + axis] * center[2] +
                  inst->model[3 * 4 + axis];
        float h = fabsf(inst->model[0 * 4 + axis]) * half[0] +
                  fabsf(inst->model[1 * 4 + axis]) * half[1] +
                  fabsf(inst->model[2 * 4 + axis]) * half[2];
        world_min[axis] = c - h;
        world_max[axis] = c + h;
    }
    return zcsr_gl_3d_vec3_isfinite(world_min) &&
           zcsr_gl_3d_vec3_isfinite(world_max);
}

size_t zcsr_gl_3d_draw_scene(zcsr_gl_renderer* renderer,
                             const zcsr_gl_3d_scene* scene,
                             const zcsr_gl_3d_frame* frame) {
    float view_projection[16];
    size_t drawn = 0u;
    uint32_t i;
    if (renderer == NULL || scene == NULL || frame == NULL) return 0u;
    if (!renderer->g3d_active || renderer->g3d_shadow_active) return 0u;
    zcsr_gl_3d_mat4_multiply(view_projection, frame->projection, frame->view);
    for (i = 0; i < scene->count; ++i) {
        const zcsr_gl_3d_scene_instance* inst = &scene->instances[i];
        float world_min[3];
        float world_max[3];
        if (!inst->visible) continue;
        if (!zcsr_gl_3d_instance_world_aabb(renderer, inst, world_min, world_max)) {
            continue;
        }
        if (!zcsr_gl_3d_clip_aabb_visible(view_projection, world_min, world_max)) {
            continue;
        }
        zcsr_gl_3d_draw_mesh_tinted(renderer, inst->mesh, inst->model, inst->tint);
        ++drawn;
    }
    return drawn;
}

size_t zcsr_gl_3d_draw_scene_shadow(zcsr_gl_renderer* renderer,
                                    const zcsr_gl_3d_scene* scene,
                                    const zcsr_gl_3d_frame* frame) {
    size_t drawn = 0u;
    uint32_t i;
    if (renderer == NULL || scene == NULL || frame == NULL) return 0u;
    if (!renderer->g3d_shadow_active || !frame->enable_shadows) return 0u;
    for (i = 0; i < scene->count; ++i) {
        const zcsr_gl_3d_scene_instance* inst = &scene->instances[i];
        float world_min[3];
        float world_max[3];
        if (!inst->visible || !inst->cast_shadow) continue;
        if (!zcsr_gl_3d_instance_world_aabb(renderer, inst, world_min, world_max)) {
            continue;
        }
        if (!zcsr_gl_3d_clip_aabb_visible(frame->light_view_projection,
                                          world_min, world_max)) {
            continue;
        }
        zcsr_gl_3d_draw_mesh(renderer, inst->mesh, inst->model);
        ++drawn;
    }
    return drawn;
}
