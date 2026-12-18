# Read-only boundary guard for the four strong camera types, the unified
# linear-space coordinator and the Light2D minimal-input contract.
#
# This script checks source-level and CMake-level coupling only; runtime
# behavior is covered by the CTest executables. It must stay portable
# (CMake script mode, no compiler or platform toolchain).

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()

set(_failures 0)

function(_fail message_text)
    message(SEND_ERROR "${message_text}")
    set(_failures 1 PARENT_SCOPE)
endfunction()

# 1) Neutral camera and linear-space headers/sources must not include any
#    backend carrier or Light2D header.
set(_neutral_files
    "include/zcsr/camera_2d.h"
    "include/zcsr/camera_2_5d.h"
    "include/zcsr/camera_3d_ortho.h"
    "include/zcsr/camera_3d_persp.h"
    "include/zcsr/linear_space/coordinator.h"
    "modules/camera_2d/camera_2d.c"
    "modules/camera_2_5d/camera_2_5d.c"
    "modules/camera_3d_ortho/camera_3d_ortho.c"
    "modules/camera_3d_persp/camera_3d_persp.c"
    "modules/linear_space/linear_space.c")

foreach(_rel IN LISTS _neutral_files)
    set(_path "${SOURCE_DIR}/${_rel}")
    if(NOT EXISTS "${_path}")
        _fail("boundary guard: missing neutral file ${_rel}")
        continue()
    endif()
    file(STRINGS "${_path}" _includes REGEX "^[ \t]*#[ \t]*include")
    foreach(_line IN LISTS _includes)
        string(TOLOWER "${_line}" _low)
        if(_low MATCHES "gl_render|glad|zcsr/gl_|zcsr/light2d|vulkan|d3d12|metal|windows\\.h|wgl|egl|glx|cocoa")
            _fail("boundary guard: backend/carrier include in neutral file ${_rel}: ${_line}")
        endif()
    endforeach()
endforeach()

# 2) CMake link surface: each neutral module target stays free of GL/Light2D
#    carrier targets. Only the pure linear_env targets and libm are allowed.
file(STRINGS "${SOURCE_DIR}/CMakeLists.txt" _cmake_lines)
function(_check_module_block _module_name)
    set(_found FALSE)
    set(_inside FALSE)
    set(_index 0)
    foreach(_line IN LISTS _cmake_lines)
        if(_line MATCHES "^[ \t]*zcsr_module\\(${_module_name}\\)")
            set(_found TRUE)
            set(_inside TRUE)
        elseif(_inside AND _line MATCHES "^[ \t]*zcsr_module\\(")
            set(_inside FALSE)
        endif()
        if(_inside)
            string(TOLOWER "${_line}" _low)
            if(_low MATCHES "zcsr_glrender|zcsr_light2d|glad|opengl32|wgl|egl|glx|vulkan|d3d12|metal")
                _fail("boundary guard: ${_module_name} CMake block links carrier dependency: ${_line}")
            endif()
        endif()
        math(EXPR _index "${_index} + 1")
    endforeach()
    if(NOT _found)
        _fail("boundary guard: missing zcsr_module(${_module_name})")
    endif()
endfunction()

foreach(_module IN ITEMS camera_2d camera_2_5d camera_3d_ortho camera_3d_persp linear_space)
    _check_module_block("${_module}")
endforeach()

# 3) Light2D receives only its minimal env input. The coordinator-selected
#    environment id (zcsr_linear_env_id) may be mapped onto the Light2D kind,
#    but that pairing lives only in the bridge header
#    include/zcsr/linear_space/light2d_bridge.h. light2d.h itself must not pull
#    any linear_space header; Light2D must not keep a whole zcsr_linear_env
#    object, include an env factory module header, or call an env config
#    constructor / formula.
file(GLOB _light2d_files
    "${SOURCE_DIR}/modules/light2d/*.c"
    "${SOURCE_DIR}/include/zcsr/light2d.h")
foreach(_path IN LISTS _light2d_files)
    file(READ "${_path}" _content)
    if(_content MATCHES "linear_env/linear_env|linear_env_[0-9]")
        _fail("boundary guard: Light2D includes an environment factory module header: ${_path}")
    endif()
    if(_path MATCHES "light2d\\.h$" AND _content MATCHES "zcsr/linear_space")
        _fail("boundary guard: light2d.h must not include a linear_space header; use light2d_bridge.h: ${_path}")
    endif()
    # Allow the env identity enum and its constants; reject every other env
    # object / config constructor / factory symbol.
    string(REGEX REPLACE "zcsr_linear_env_(id|2d|2_5d|3d_ortho|3d_perspective)" "" _rest "${_content}")
    if(_rest MATCHES "zcsr_linear_env|zcsr_env_config|zcsr_env_light|zcsr_env_")
        _fail("boundary guard: Light2D references an environment factory symbol: ${_path}")
    endif()
endforeach()

if(_failures)
    message(FATAL_ERROR "linear-space boundary guard failed")
endif()
message(STATUS "linear-space boundary guard passed")