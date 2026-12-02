# check_platform_single_source.cmake — one owner for host platform/compiler gates.
#
# The only file allowed to test host macros is
# include/zcsr/platform_predicates.h. Everywhere else must use the
# ZCSR_PLATFORM_IS_* / ZCSR_COMPILER_IS_* predicates.
#
# This is a semantic boundary, not an extension blacklist: it scans the
# conditional directives themselves and ignores prose in comments.

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "check_platform_single_source: SOURCE_DIR is not set")
endif()

set(_allowed "include/zcsr/platform_predicates.h")
set(_raw_pattern "(_WIN32|__APPLE__|__linux__|__ANDROID__|_MSC_VER|__GNUC__|__clang__|__MINGW32__|__MINGW64__|__unix__|__FreeBSD__|__HAIKU__)")

file(GLOB_RECURSE _files
    "${SOURCE_DIR}/include/*.h"
    "${SOURCE_DIR}/modules/*.c"
    "${SOURCE_DIR}/modules/*.h")

set(_violations "")
foreach(_file IN LISTS _files)
    file(RELATIVE_PATH _rel "${SOURCE_DIR}" "${_file}")
    string(REPLACE "\\" "/" _rel "${_rel}")
    if(_rel STREQUAL _allowed)
        continue()
    endif()
    if(_rel MATCHES "third_party/" OR _rel MATCHES "vendored/")
        continue()
    endif()

    file(READ "${_file}" _content)
    string(REPLACE "\r" "" _content "${_content}")
    string(REPLACE "\n" ";" _lines "${_content}")
    set(_lineno 0)
    foreach(_line IN LISTS _lines)
        math(EXPR _lineno "${_lineno} + 1")
        if(_line MATCHES "^[ \t]*#[ \t]*(if|ifdef|ifndef|elif)")
            if(_line MATCHES "${_raw_pattern}")
                list(APPEND _violations "${_rel}:${_lineno}: ${_line}")
            endif()
        endif()
    endforeach()
endforeach()

if(_violations)
    string(REPLACE ";" "\n  " _detail "${_violations}")
    message(FATAL_ERROR
        "platform single-source guard failed: raw host macros outside ${_allowed}.\n"
        "  ${_detail}\n"
        "Use ZCSR_PLATFORM_IS_* / ZCSR_COMPILER_IS_* instead.")
endif()

message(STATUS "platform single-source guard: OK")
