/* modules/linear_space/linear_binding.c — backend-neutral 3D runtime binding.
 *
 * Pure C, zero-heap, no carrier / platform dependency. The camera matrices
 * are derived from the strong-typed 3D cameras through their own view_make
 * entry points; the environment is resolved through the Coordinator and the
 * tagged 3D config is validated against env->config_valid.
 */

#include "zcsr/linear_space/runtime_binding.h"
#include "zcsr/linear_space/coordinator.h"

#include <math.h>
#include <string.h>

static const double ZCSR_BINDING_PI = 3.14159265358979323846;

/* ---- small math helpers ---------------------------------------------------- */

static void mat4_identity(zcsr_mat4* out)
{
    memset(out, 0, sizeof(*out));
    out->m[0] = 1.0f;
    out->m[5] = 1.0f;
    out->m[10] = 1.0f;
    out->m[15] = 1.0f;
}

static void mat4_multiply(zcsr_mat4* out,
                          const zcsr_mat4* a,
                          const zcsr_mat4* b)
{
    int c;
    int row;
    for (c = 0; c < 4; ++c) {
        for (row = 0; row < 4; ++row) {
            out->m[c * 4 + row] =
                a->m[0 * 4 + row] * b->m[c * 4 + 0] +
                a->m[1 * 4 + row] * b->m[c * 4 + 1] +
                a->m[2 * 4 + row] * b->m[c * 4 + 2] +
                a->m[3 * 4 + row] * b->m[c * 4 + 3];
        }
    }
}

/* Build the world->view matrix from a right/up/forward orthonormal basis and
 * the eye point. R x U = -F; view rows are R, U, -F. */
static void basis_to_view(float rx, float ry, float rz,
                          float ux, float uy, float uz,
                          float fx, float fy, float fz,
                          float ex, float ey, float ez,
                          zcsr_mat4* view)
{
    mat4_identity(view);
    view->m[0] = rx;  view->m[4] = ry;  view->m[8] = rz;
    view->m[12] = -(rx * ex + ry * ey + rz * ez);
    view->m[1] = ux;  view->m[5] = uy;  view->m[9] = uz;
    view->m[13] = -(ux * ex + uy * ey + uz * ez);
    view->m[2] = -fx; view->m[6] = -fy;  view->m[10] = -fz;
    view->m[14] = fx * ex + fy * ey + fz * ez;
}

static void ortho_projection(float half_h, float aspect,
                             float near_z, float far_z,
                             zcsr_mat4* proj)
{
    float half_w = half_h * aspect;
    mat4_identity(proj);
    proj->m[0] = 1.0f / half_w;
    proj->m[5] = 1.0f / half_h;
    proj->m[10] = -2.0f / (far_z - near_z);
    proj->m[12] = 0.0f;
    proj->m[13] = 0.0f;
    proj->m[14] = -(far_z + near_z) / (far_z - near_z);
    proj->m[15] = 1.0f;
}

static void persp_projection(float fov_y_rad, float aspect,
                             float near_z, float far_z,
                             zcsr_mat4* proj)
{
    float f = 1.0f / tanf(fov_y_rad * 0.5f);
    mat4_identity(proj);
    proj->m[0] = f / aspect;
    proj->m[5] = f;
    proj->m[10] = (far_z + near_z) / (near_z - far_z);
    proj->m[11] = -1.0f;
    proj->m[14] = 2.0f * far_z * near_z / (near_z - far_z);
    proj->m[15] = 0.0f;
}

/* ---- light validation ------------------------------------------------------ */
/* Per-light validation and whole-binding validation live header-inline in
 * runtime_binding.h so GL/carrier code validates the neutral binding without
 * linking the Coordinator, camera modules, or environment factories. */

void zcsr_linear_binding_light_default_parallel(
    zcsr_linear_binding_light* out,
    zcsr_vec3 direction,
    zcsr_linear_rgb color,
    float intensity)
{
    float len;
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->kind = ZCSR_ENV_LIGHT_PARALLEL;
    out->direction = direction;
    out->color = color;
    out->intensity = isfinite(intensity) && intensity >= 0.0f
                         ? intensity : 0.0f;
    len = sqrtf(direction.x * direction.x +
                direction.y * direction.y +
                direction.z * direction.z);
    if (len > 1e-6f) {
        out->direction.x /= len;
        out->direction.y /= len;
        out->direction.z /= len;
    } else {
        out->direction.x = 0.0f;
        out->direction.y = 0.0f;
        out->direction.z = -1.0f;
    }
}

/* ---- shared camera frame construction -------------------------------------- */

static void zero_palette(zcsr_linear_binding_palette* palette)
{
    memset(palette, 0, sizeof(*palette));
    palette->exposure = 1.0f;
    palette->clear_alpha = 1.0f;
}

/* Resolve the closed environment through the Coordinator and validate the
 * tagged 3D config against env->config_valid. On success the selection is
 * written to *selection; on failure neither *selection nor the caller's
 * binding is touched. */
static bool resolve_env(
    zcsr_linear_env_id env_id,
    const zcsr_mat4* view,
    const zcsr_mat4* projection,
    int viewport_w,
    int viewport_h,
    zcsr_linear_space_selection* selection)
{
    zcsr_env_config config;
    if (selection == NULL) return false;
    if (!zcsr_linear_space_select(env_id, ZCSR_LINEAR_BACKEND_GL,
                                  selection)) {
        return false;
    }
    zcsr_env_config_3d(&config, env_id, viewport_w, viewport_h,
                       view, projection);
    return selection->env->config_valid(&config);
}

bool zcsr_linear_space_bind_3d_ortho(
    const zcsr_camera_3d_ortho* camera,
    float near_z,
    float far_z,
    zcsr_linear_space_3d_binding* out)
{
    zcsr_camera_3d_ortho_view view;
    zcsr_mat4 view_m;
    zcsr_mat4 proj_m;
    zcsr_linear_space_selection selection;
    float aspect;
    if (camera == NULL || out == NULL) return false;
    if (!isfinite(near_z) || !isfinite(far_z) ||
        near_z <= 0.0f || far_z <= near_z) {
        return false;
    }
    if (!zcsr_camera_3d_ortho_view_make(camera, &view)) return false;

    basis_to_view(view.right_x, view.right_y, view.right_z,
                  view.up_x, view.up_y, view.up_z,
                  view.forward_x, view.forward_y, view.forward_z,
                  view.eye_x, view.eye_y, view.eye_z, &view_m);

    aspect = (float)camera->view_w / (float)camera->view_h;
    ortho_projection(camera->ortho_size, aspect, near_z, far_z, &proj_m);

    if (!resolve_env(ZCSR_LINEAR_ENV_3D_ORTHO, &view_m, &proj_m,
                      camera->view_w, camera->view_h, &selection)) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->env_id = selection.env_id;
    out->env = selection.env;
    out->viewport_w = camera->view_w;
    out->viewport_h = camera->view_h;
    out->view = view_m;
    out->projection = proj_m;
    out->camera_position.x = view.eye_x;
    out->camera_position.y = view.eye_y;
    out->camera_position.z = view.eye_z;
    zero_palette(&out->palette);
    out->shadow.map_size = 0;
    out->light_count = 0;
    return true;
}

bool zcsr_linear_space_bind_3d_persp(
    const zcsr_camera_3d_persp* camera,
    zcsr_linear_space_3d_binding* out)
{
    zcsr_camera_3d_persp_view view;
    zcsr_mat4 view_m;
    zcsr_mat4 proj_m;
    zcsr_linear_space_selection selection;
    float fov_rad;
    float aspect;
    if (camera == NULL || out == NULL) return false;
    if (!zcsr_camera_3d_persp_view_make(camera, &view)) return false;

    basis_to_view(view.right_x, view.right_y, view.right_z,
                  view.up_x, view.up_y, view.up_z,
                  view.forward_x, view.forward_y, view.forward_z,
                  view.eye_x, view.eye_y, view.eye_z, &view_m);

    fov_rad = (float)ZCSR_BINDING_PI * camera->fov_y_deg / 180.0f;
    aspect = (float)camera->view_w / (float)camera->view_h;
    persp_projection(fov_rad, aspect, camera->near_z, camera->far_z, &proj_m);

    if (!resolve_env(ZCSR_LINEAR_ENV_3D_PERSPECTIVE, &view_m,
                     &proj_m, camera->view_w, camera->view_h, &selection)) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->env_id = selection.env_id;
    out->env = selection.env;
    out->viewport_w = camera->view_w;
    out->viewport_h = camera->view_h;
    out->view = view_m;
    out->projection = proj_m;
    out->camera_position.x = view.eye_x;
    out->camera_position.y = view.eye_y;
    out->camera_position.z = view.eye_z;
    zero_palette(&out->palette);
    out->shadow.map_size = 0;
    out->light_count = 0;
    return true;
}

bool zcsr_linear_space_bind_light_ortho(
    const zcsr_camera_3d_ortho* light_camera,
    float near_z,
    float far_z,
    zcsr_linear_space_3d_binding* inout)
{
    zcsr_camera_3d_ortho_view view;
    zcsr_mat4 light_view;
    zcsr_mat4 light_proj;
    zcsr_mat4 light_vp;
    zcsr_linear_space_selection selection;
    float aspect;
    if (light_camera == NULL || inout == NULL) return false;
    if (!isfinite(near_z) || !isfinite(far_z) ||
        near_z <= 0.0f || far_z <= near_z) {
        return false;
    }
    if (!zcsr_camera_3d_ortho_view_make(light_camera, &view)) return false;

    basis_to_view(view.right_x, view.right_y, view.right_z,
                  view.up_x, view.up_y, view.up_z,
                  view.forward_x, view.forward_y, view.forward_z,
                  view.eye_x, view.eye_y, view.eye_z, &light_view);
    aspect = (float)light_camera->view_w / (float)light_camera->view_h;
    ortho_projection(light_camera->ortho_size, aspect, near_z, far_z,
                     &light_proj);

    /* The light shadow view/projection goes through the same Coordinator +
     * closed-environment config validation as the main ortho binding. On
     * failure nothing in inout->shadow is touched. */
    if (!resolve_env(ZCSR_LINEAR_ENV_3D_ORTHO, &light_view, &light_proj,
                     light_camera->view_w, light_camera->view_h,
                     &selection)) {
        return false;
    }

    mat4_multiply(&light_vp, &light_proj, &light_view);
    inout->shadow.light_view_projection = light_vp;
    inout->shadow.light_direction.x = view.forward_x;
    inout->shadow.light_direction.y = view.forward_y;
    inout->shadow.light_direction.z = view.forward_z;
    return true;
}
