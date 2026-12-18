/* Link-level extern "C" smoke.
 *
 * A C++ translation unit includes the key public engine headers and calls real
 * C engine entry points. The linker must resolve those symbols from the C
 * static library under their unmangled C names. A public header that missed
 * its extern "C" guard would produce a C++ mangled prototype here and fail at
 * link time as an unresolved external.
 *
 * Pure CPU: the camera/linear-space modules carry no GL or audio runtime.
 */
#include <zcsr/camera_2d.h>
#include <zcsr/camera_2_5d.h>
#include <zcsr/light2d.h>
#include <zcsr/gl_render.h>
#include <zcsr/scene_submit.h>
#include <zcsr/linear_space.h>

int main()
{
    zcsr_camera_2d c2d;
    if (!zcsr_camera_2d_init(&c2d, 640, 480, 320.0f, 240.0f, 1.0f)) {
        return 1;
    }
    float sx = 0.0f;
    float sy = 0.0f;
    if (!zcsr_camera_2d_world_to_px(&c2d, 10.0f, 20.0f, &sx, &sy)) {
        return 1;
    }

    zcsr_camera_2_5d c25;
    if (!zcsr_camera_2_5d_init(&c25, 640, 480, 320.0f, 240.0f, 1.0f, 0.0f)) {
        return 1;
    }
    if (!zcsr_camera_2_5d_world_to_px(&c25, 10.0f, 20.0f, 0.0f, &sx, &sy)) {
        return 1;
    }

    return (sx > 0.0f && sy > 0.0f) ? 0 : 1;
}
