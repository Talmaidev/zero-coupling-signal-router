#include "glrender_internal.h"
#include "glrender_gl.h"
#include "zcsr/gl_render3d_scene.h"
#include "zcsr/diagnostics.h"

#include <math.h>
#include <stdlib.h>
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

static zcsr_gl_3d_scene_instance* zcsr_gl_3d_scene_append(
    zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh, const float model[16],
    const float tint[3], bool cast_shadow, float opacity, bool alpha_blend) {
    zcsr_gl_3d_scene_instance* inst;
    if (scene == NULL || mesh == 0u || model == NULL ||
        !zcsr_gl_3d_mat4_isfinite(model)) {
        return NULL;
    }
    /* Submit boundary: only sR matrices are accepted. A rejected instance is
     * not stored and reports an error to the caller; it is never accepted and
     * skipped later as a silent success. */
    if (!zcsr_gl_3d_validate_model_matrix(model)) {
        ZCSR_LOG_ERROR("glrender",
                        "3D scene submit: rejected non-sR model matrix (uniform scale / rotation / det check)");
        return NULL;
    }
    if (tint == NULL || !zcsr_gl_3d_vec3_isfinite(tint) ||
        !isfinite(opacity)) {
        return NULL;
    }
    if (scene->count >= ZCSR_GL_3D_MAX_SCENE_INSTANCES) return NULL;
    inst = &scene->instances[scene->count];
    memset(inst, 0, sizeof(*inst));
    inst->mesh = mesh;
    memcpy(inst->model, model, sizeof(inst->model));
    inst->tint[0] = tint[0];
    inst->tint[1] = tint[1];
    inst->tint[2] = tint[2];
    inst->cast_shadow = cast_shadow;
    inst->visible = true;
    inst->alpha_blend = alpha_blend;
    inst->opacity = opacity > 0.0f ? opacity : 1.0f;
    if (inst->opacity > 1.0f) inst->opacity = 1.0f;
    return inst;
}

int zcsr_gl_3d_scene_add_ex(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                            const float model[16], const float tint[3],
                            bool cast_shadow, float opacity, bool alpha_blend) {
    if (zcsr_gl_3d_scene_append(scene, mesh, model, tint, cast_shadow,
                                opacity, alpha_blend) == NULL) {
        return -1;
    }
    return (int)scene->count++;
}

int zcsr_gl_3d_scene_add_lod(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                             const float model[16], const float tint[3],
                             bool cast_shadow, const zcsr_gl_3d_mesh* lod_meshes,
                             const float* lod_distances, uint32_t lod_count) {
    zcsr_gl_3d_scene_instance* inst;
    uint32_t i;
    if (scene == NULL || mesh == 0u || model == NULL ||
        !zcsr_gl_3d_mat4_isfinite(model)) {
        return -1;
    }
    if (tint == NULL || !zcsr_gl_3d_vec3_isfinite(tint)) return -1;
    if (lod_count > ZCSR_GL_3D_MAX_LOD) return -1;
    if (lod_count > 0u && (lod_meshes == NULL || lod_distances == NULL)) {
        return -1;
    }
    for (i = 0; i < lod_count; ++i) {
        if (lod_meshes[i] == 0u || !isfinite(lod_distances[i]) ||
            lod_distances[i] <= 0.0f) {
            return -1;
        }
        if (i > 0u && lod_distances[i] < lod_distances[i - 1u]) return -1;
    }
    inst = zcsr_gl_3d_scene_append(scene, mesh, model, tint, cast_shadow,
                                   1.0f, false);
    if (inst == NULL) return -1;
    inst->lod_count = lod_count;
    for (i = 0; i < lod_count; ++i) {
        inst->lod_mesh[i] = lod_meshes[i];
        inst->lod_distance[i] = lod_distances[i];
    }
    return (int)scene->count++;
}

int zcsr_gl_3d_scene_add(zcsr_gl_3d_scene* scene, zcsr_gl_3d_mesh mesh,
                         const float model[16], const float tint[3],
                         bool cast_shadow) {
    return zcsr_gl_3d_scene_add_ex(scene, mesh, model, tint, cast_shadow,
                                   1.0f, false);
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
    float p0, p1, p2, p3, p4, p5;
    float e0, e1, e2, e3, e4, e5;
    int axis;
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
     * the maximum plane value over all eight corners is negative; a box that
     * crosses a plane is still visible. */
    p0 = clip_x + clip_w;
    p1 = clip_w - clip_x;
    p2 = clip_y + clip_w;
    p3 = clip_w - clip_y;
    p4 = clip_z + clip_w;
    p5 = clip_w - clip_z;
    e0 = fabsf(view_projection[0] + view_projection[3]) * half[0] +
         fabsf(view_projection[4] + view_projection[7]) * half[1] +
         fabsf(view_projection[8] + view_projection[11]) * half[2];
    e1 = fabsf(view_projection[3] - view_projection[0]) * half[0] +
         fabsf(view_projection[7] - view_projection[4]) * half[1] +
         fabsf(view_projection[11] - view_projection[8]) * half[2];
    e2 = fabsf(view_projection[1] + view_projection[3]) * half[0] +
         fabsf(view_projection[5] + view_projection[7]) * half[1] +
         fabsf(view_projection[9] + view_projection[11]) * half[2];
    e3 = fabsf(view_projection[3] - view_projection[1]) * half[0] +
         fabsf(view_projection[7] - view_projection[5]) * half[1] +
         fabsf(view_projection[11] - view_projection[9]) * half[2];
    e4 = fabsf(view_projection[2] + view_projection[3]) * half[0] +
         fabsf(view_projection[6] + view_projection[7]) * half[1] +
         fabsf(view_projection[10] + view_projection[11]) * half[2];
    e5 = fabsf(view_projection[3] - view_projection[2]) * half[0] +
         fabsf(view_projection[7] - view_projection[6]) * half[1] +
         fabsf(view_projection[11] - view_projection[10]) * half[2];
    if (p0 + e0 < 0.0f || p1 + e1 < 0.0f ||
        p2 + e2 < 0.0f || p3 + e3 < 0.0f ||
        p4 + e4 < 0.0f || p5 + e5 < 0.0f) {
        return false;
    }
    return true;
}

static zcsr_gl_3d_mesh zcsr_gl_3d_scene_effective_mesh(
    const zcsr_gl_3d_scene_instance* inst, const float eye[3]) {
    uint32_t i;
    float dx;
    float dy;
    float dz;
    float distance2;
    if (inst->lod_count == 0u) return inst->mesh;
    dx = inst->model[12] - eye[0];
    dy = inst->model[13] - eye[1];
    dz = inst->model[14] - eye[2];
    distance2 = dx * dx + dy * dy + dz * dz;
    for (i = 0; i < inst->lod_count; ++i) {
        if (distance2 <= inst->lod_distance[i] * inst->lod_distance[i] &&
            inst->lod_mesh[i] != 0u) {
            return inst->lod_mesh[i];
        }
    }
    return inst->mesh;
}

static bool zcsr_gl_3d_instance_world_aabb(const zcsr_gl_renderer* r,
                                           const zcsr_gl_3d_scene_instance* inst,
                                           zcsr_gl_3d_mesh mesh,
                                           float world_min[3],
                                           float world_max[3]) {
    const zcsr_gl_3d_mesh_slot* s;
    float center[3];
    float half[3];
    int axis;
    if (r == NULL || inst == NULL || mesh == 0u ||
        mesh > ZCSR_GL_3D_MAX_MESHES) return false;
    s = &r->g3d_meshes[mesh - 1u];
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

typedef struct zcsr_gl_3d_draw_item {
    const zcsr_gl_3d_scene_instance* inst;
    zcsr_gl_3d_mesh mesh;
    float depth;
    float opacity;
    uint32_t order; /* submission index; tie-breaker so qsort order is deterministic */
} zcsr_gl_3d_draw_item;

static int zcsr_gl_3d_depth_ascending(const void* a, const void* b) {
    const zcsr_gl_3d_draw_item* ia = (const zcsr_gl_3d_draw_item*)a;
    const zcsr_gl_3d_draw_item* ib = (const zcsr_gl_3d_draw_item*)b;
    if (ia->depth < ib->depth) return -1;
    if (ia->depth > ib->depth) return 1;
    if (ia->order < ib->order) return -1;
    if (ia->order > ib->order) return 1;
    return 0;
}

size_t zcsr_gl_3d_draw_scene(zcsr_gl_renderer* renderer,
                             zcsr_gl_3d_scene* scene,
                             const zcsr_linear_space_3d_binding* binding) {
    float view_projection[16];
    float eye[3];
    zcsr_gl_3d_draw_item transparent[ZCSR_GL_3D_MAX_SCENE_INSTANCES];
    size_t drawn = 0u;
    size_t transparent_count = 0u;
    uint32_t i;
    if (renderer == NULL || scene == NULL || binding == NULL) return 0u;
    if (!renderer->g3d_active || renderer->g3d_shadow_active) return 0u;
    zcsr_gl_3d_mat4_multiply(view_projection, binding->projection.m,
                             binding->view.m);
    eye[0] = binding->camera_position.x;
    eye[1] = binding->camera_position.y;
    eye[2] = binding->camera_position.z;
    for (i = 0; i < scene->count; ++i) {
        const zcsr_gl_3d_scene_instance* inst = &scene->instances[i];
        zcsr_gl_3d_mesh mesh;
        const zcsr_gl_3d_mesh_slot* slot;
        float world_min[3];
        float world_max[3];
        float opacity;
        if (!inst->visible) continue;
        /* Draw boundary for the scene path: skip an invalid matrix instead of
         * drawing it; other valid instances in the same batch continue. */
        if (!zcsr_gl_3d_validate_model_matrix(inst->model)) {
            ZCSR_LOG_WARN("glrender",
                          "3D scene draw: skipping instance with non-sR model matrix");
            continue;
        }
        mesh = zcsr_gl_3d_scene_effective_mesh(inst, eye);
        slot = (mesh != 0u && mesh <= ZCSR_GL_3D_MAX_MESHES)
                   ? &renderer->g3d_meshes[mesh - 1u] : NULL;
        if (slot == NULL || !slot->in_use) continue;
        if (!zcsr_gl_3d_instance_world_aabb(renderer, inst, mesh,
                                            world_min, world_max)) {
            continue;
        }
        if (!zcsr_gl_3d_clip_aabb_visible(view_projection, world_min, world_max)) {
            continue;
        }
        opacity = inst->opacity * slot->opacity;
        if (opacity > 1.0f) opacity = 1.0f;
        if (inst->alpha_blend || opacity < 0.999f) {
            if (transparent_count < ZCSR_GL_3D_MAX_SCENE_INSTANCES) {
                zcsr_gl_3d_draw_item* item = &transparent[transparent_count++];
                item->inst = inst;
                item->mesh = mesh;
                item->opacity = inst->opacity;
                item->order = i;
                item->depth = binding->view.m[2] * inst->model[12] +
                              binding->view.m[6] * inst->model[13] +
                              binding->view.m[10] * inst->model[14] +
                              binding->view.m[14];
            } else {
                /* Explicit overflow signal: the dropped count is queryable
                 * after the draw call instead of a silent bucket full-drop. */
                ++scene->transparent_dropped;
            }
            continue;
        }
        if (zcsr_gl_3d_draw_mesh_material(renderer, mesh, inst->model,
                                          inst->tint, 1.0f)) {
            ++drawn;
        }
    }
    if (transparent_count > 0u) {
        qsort(transparent, transparent_count, sizeof(transparent[0]),
              zcsr_gl_3d_depth_ascending);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (i = 0; i < (uint32_t)transparent_count; ++i) {
            if (zcsr_gl_3d_draw_mesh_material(renderer, transparent[i].mesh,
                                               transparent[i].inst->model,
                                               transparent[i].inst->tint,
                                               transparent[i].opacity)) {
                ++drawn;
            }
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        zcsr_gl_state_cache_invalidate(renderer);
    }
    return drawn;
}

size_t zcsr_gl_3d_scene_transparent_dropped(const zcsr_gl_3d_scene* scene) {
    if (scene == NULL) return 0u;
    return scene->transparent_dropped;
}

size_t zcsr_gl_3d_draw_scene_shadow(zcsr_gl_renderer* renderer,
                                    const zcsr_gl_3d_scene* scene,
                                    const zcsr_linear_space_3d_binding* binding) {
    float eye[3];
    size_t drawn = 0u;
    uint32_t i;
    if (renderer == NULL || scene == NULL || binding == NULL) return 0u;
    if (!renderer->g3d_shadow_active || !binding->shadow.enabled) return 0u;
    eye[0] = binding->camera_position.x;
    eye[1] = binding->camera_position.y;
    eye[2] = binding->camera_position.z;
    for (i = 0; i < scene->count; ++i) {
        const zcsr_gl_3d_scene_instance* inst = &scene->instances[i];
        zcsr_gl_3d_mesh mesh;
        float world_min[3];
        float world_max[3];
        if (!inst->visible || !inst->cast_shadow) continue;
        if (!zcsr_gl_3d_validate_model_matrix(inst->model)) {
            ZCSR_LOG_WARN("glrender",
                          "3D shadow draw: skipping instance with non-sR model matrix");
            continue;
        }
        mesh = zcsr_gl_3d_scene_effective_mesh(inst, eye);
        if (!zcsr_gl_3d_instance_world_aabb(renderer, inst, mesh,
                                            world_min, world_max)) {
            continue;
        }
        if (!zcsr_gl_3d_clip_aabb_visible(
                binding->shadow.light_view_projection.m,
                world_min, world_max)) {
            continue;
        }
        if (zcsr_gl_3d_draw_mesh(renderer, mesh, inst->model)) {
            ++drawn;
        }
    }
    return drawn;
}
