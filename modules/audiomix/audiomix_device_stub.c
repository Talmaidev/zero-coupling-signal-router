#include "zcsr/platform_predicates.h"
/* audiomix_device_stub.c — Non-Win32 output-device selection stubs.
 *
 * Device endpoint selection and enumeration are currently implemented only
 * on Win32 (see audiomix_win32.c). Every other platform keeps the public
 * contract: set rejects the request, get reports the system default, and the
 * device list is empty. Kept non-empty on Win32 builds so MSVC /WX does not
 * reject an empty translation unit.
 */
#if !ZCSR_PLATFORM_IS_WINDOWS

#include "audiomix_internal.h"

bool zcsr_mix_set_output_device(zcsr_mixer* m, const char* endpoint_id) {
    (void)m;
    (void)endpoint_id;
    return false;
}

const char* zcsr_mix_get_output_device(const zcsr_mixer* m) {
    (void)m;
    return "";
}

int zcsr_mix_list_output_devices(zcsr_mix_device_info* out, int max) {
    (void)out;
    (void)max;
    return 0;
}

#endif /* !ZCSR_PLATFORM_IS_WINDOWS */

/* Keep the translation unit non-empty on Win32 builds; MSVC C4206 is an
 * error under /WX. */
typedef struct zcsr_audiomix_device_stub_tu_anchor { int reserved; } zcsr_audiomix_device_stub_tu_anchor;
