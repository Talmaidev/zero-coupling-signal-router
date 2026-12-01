# Guard: the logging subsystem has exactly one OS-facing translation unit.
#
# Every other .c/.h under modules/core/log must be OS-neutral.  If a future
# change pulls <windows.h>, <pthread.h>, <unistd.h> or a mobile logging header
# into the API, the tier model stops being portable and this test fails before
# the build can hide it behind a platform #if.

if(NOT DEFINED LOG_DIR)
    message(FATAL_ERROR "LOG_DIR is required")
endif()

file(GLOB _log_files
    "${LOG_DIR}/*.c"
    "${LOG_DIR}/*.h")

set(_pattern
    "#include[ \t]*[<\"](windows\\.h|pthread\\.h|threads\\.h|unistd\\.h|io\\.h|android/log\\.h|os/log\\.h)")

foreach(_file IN LISTS _log_files)
    get_filename_component(_name "${_file}" NAME)
    if(_name STREQUAL "log_platform.c")
        continue()
    endif()
    file(READ "${_file}" _content)
    if(_content MATCHES "${_pattern}")
        message(FATAL_ERROR
            "OS header leaked outside log_platform.c: ${_file}\n"
            "Move the platform call into modules/core/log/log_platform.c.")
    endif()
endforeach()

message(STATUS "log platform isolation: ok (${LOG_DIR})")
