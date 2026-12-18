# check_public_header_guards.cmake — extern "C" guard audit for public headers.
#
# Gate: every public header that declares an external-linkage function
# prototype must carry an `#ifdef __cplusplus extern "C" { ... #endif` pair so
# a C++ translation unit links the unmangled C symbol. Headers that declare
# only typedefs/enums/macros, or that are pure umbrella includes, are exempt
# (they expose no symbol that could be mangled). Android-only bridge headers
# are excluded from this host build.
#
# Pure CMake script mode; no compiler.

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "check_public_header_guards: SOURCE_DIR is required")
endif()

file(GLOB_RECURSE _zcsr_headers
    "${SOURCE_DIR}/include/zcsr/*.h")

set(_android_headers "input_android.h" "input_ext_android.h")
set(_failures 0)
set(_checked 0)

foreach(_header IN LISTS _zcsr_headers)
    get_filename_component(_base "${_header}" NAME)
    list(FIND _android_headers "${_base}" _is_android)
    if(NOT _is_android EQUAL -1)
        continue()
    endif()

    file(READ "${_header}" _text)
    string(REPLACE "\n" ";" _lines "${_text}")

    set(_declares_function FALSE)
    foreach(_line IN LISTS _lines)
        string(STRIP "${_line}" _trim)
        if(_trim MATCHES "^(#|//|/\\*|\\*|typedef|define)")
            continue()
        endif()
        # external prototype: <type> zcsr_<name>( ...  (not a typedef pointer)
        if(_trim MATCHES
           "^(extern[ \t]+)?[A-Za-z_][A-Za-z0-9_ \t\*]*[ \t]+zcsr_[A-Za-z0-9_]*[ \t]*\\(")
            set(_declares_function TRUE)
            break()
        endif()
    endforeach()

    if(_declares_function)
        math(EXPR _checked "${_checked} + 1")
        if(NOT _text MATCHES "extern[ \t]+\"C\"")
            message(SEND_ERROR
                "check_public_header_guards: ${_base} declares an external "
                "function but lacks an extern \"C\" guard")
            set(_failures 1)
        endif()
    endif()
endforeach()

if(_failures)
    message(FATAL_ERROR
        "check_public_header_guards: extern \"C\" guard audit failed")
endif()
message(STATUS
    "check_public_header_guards: ${_checked} function-declaring public headers "
    "carry extern \"C\" guards")
