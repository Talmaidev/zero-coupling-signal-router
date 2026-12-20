# check_legacy_camera_absent.cmake — legacy camera/GL3D contract absence guard.
#
# The old camera modules, their public headers and their old entry points were
# removed from the tree; git history is the only rollback source. This gate
# re-proves the absence on every configure/CTest run:
#   1) the three old public headers must not exist under include/;
#   2) no production, test, tooling or android source references a removed
#      symbol, old header include, or removed module path;
#   3) no CMake list references a removed module target.
#
# Matching named tokens uses plain fixed-substring search (string FIND), not
# backtracking regex, so a long or pathological source line cannot crash the
# gate. The four strong-typed cameras (zcsr_camera_2d / zcsr_camera_2_5d /
# zcsr_camera_3d_ortho / zcsr_camera_3d_persp) contain none of the forbidden
# tokens. docs/ is intentionally not scanned (owned by the documentation
# workflow); this gate enforces code, CMake and tooling only.
# Pure CMake script mode; no compiler, no platform toolchain.

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "check_legacy_camera_absent: SOURCE_DIR is required")
endif()

set(_failures 0)

function(_fail message_text)
    message(SEND_ERROR "${message_text}")
    set(_failures 1 PARENT_SCOPE)
endfunction()

# 1) Removed public headers must not be present in the include tree.
foreach(_header IN ITEMS
        "include/zcsr/camera.h"
        "include/zcsr/camera3d.h"
        "include/zcsr/scene_camera.h")
    if(EXISTS "${SOURCE_DIR}/${_header}")
        _fail("legacy header still present: ${_header}")
    endif()
endforeach()

# 2) Collect the sources under the owned surfaces (exclude docs/).
file(GLOB_RECURSE _scan_files RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/include/*"
    "${SOURCE_DIR}/modules/*"
    "${SOURCE_DIR}/tests/*"
    "${SOURCE_DIR}/android/*"
    "${SOURCE_DIR}/tools/*"
    "${SOURCE_DIR}/CMakeLists.txt"
    "${SOURCE_DIR}/tests/CMakeLists.txt"
    "${SOURCE_DIR}/tests/engine/CMakeLists.txt"
    "${SOURCE_DIR}/android/CMakeLists.txt")

# Forbidden fixed substrings: removed camera/GL3D/light2d contract names, old
# header include strings, removed module paths, and the deleted projection
# codegen artifacts. Note: a semicolon cannot appear in this CMake list (it
# is the list separator); the bare old camera type is checked separately by
# the regex below.
set(_forbidden_tokens
    "zcsr_perspective_camera"
    "zcsr_camera3d"
    "zcsr_scene_camera"
    "zcsr_camera_world_to_px"
    "zcsr_camera_px_to_world"
    "zcsr_camera_height_shear"
    "zcsr_light2d_environment"
    "zcsr_light2d_set_camera("
    "zcsr_gl_3d_make_ortho"
    "zcsr_gl_3d_make_perspective"
    "height_shear.proj"
    "gen_projection_height_shear"
    "zcsr/camera.h"
    "zcsr/camera3d.h"
    "zcsr/scene_camera.h"
    "modules/camera/"
    "modules/camera3d/"
    "modules/scene_camera/")

foreach(_rel IN LISTS _scan_files)
    # The guard's own file holds the forbidden token list and prose; the doc-symbol
    # allowlist quotes retired names only to record that they are absent. Exclude
    # both from the source scan.
    if(_rel STREQUAL "tests/check_legacy_camera_absent.cmake" OR
       _rel STREQUAL "tools/doc_refs_allowlist.txt")
        continue()
    endif()
    if(NOT _rel MATCHES "\\.(c|h|m|cpp|hpp|txt|cmake|ps1|sh|py|xml|md)$")
        continue()
    endif()
    set(_path "${SOURCE_DIR}/${_rel}")
    if(NOT EXISTS "${_path}")
        continue()
    endif()
    file(READ "${_path}" _raw)

    # CMake list comments start with '#'; strip them so prose describing the
    # removal history cannot fail the gate. C preprocessor directives (#include)
    # in C/H sources are kept so old-header include strings are still matched.
    if(_rel MATCHES "\\.(txt|cmake)$")
        string(REGEX REPLACE "#[^\n]*" "" _stripped "${_raw}")
    else()
        set(_stripped "${_raw}")
    endif()

    foreach(_token IN LISTS _forbidden_tokens)
        string(FIND "${_stripped}" "${_token}" _idx)
        if(NOT _idx EQUAL -1)
            _fail("legacy camera reference in ${_rel}: token '${_token}'")
        endif()
    endforeach()

    # Bare old camera type: an identifier that starts with zcsr_camera but is
    # NOT one of the four strong-typed cameras (whose next char is '_'). The
    # pattern matches a trailing delimiter such as space, star, semicolon,
    # paren, comma, dot, or end-of-line; alphanumeric/underscore suffixes are
    # excluded so typed cameras cannot false-positive.
    string(REGEX MATCHALL "zcsr_camera[^_A-Za-z0-9]" _bare "${_stripped}")
    if(_bare)
        _fail("legacy bare camera reference in ${_rel}: '${_bare}'")
    endif()
endforeach()

if(_failures)
    message(FATAL_ERROR
        "legacy camera absence guard failed: removed camera module/header/symbol "
        "is still referenced. The four strong-typed cameras are the only camera "
        "production implementations.")
endif()
message(STATUS "legacy camera absence guard passed: no removed camera header/symbol/module reference")
