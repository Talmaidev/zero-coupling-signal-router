# check_no_stdio.cmake — fail if modules/glrender writes directly to stdio.
#
# The library must use ZCSR_LOG_* for diagnostics. Direct printf/fprintf/puts
# calls bypass the logging contract, may allocate or lock inside stdio, and are
# invisible on Android. Shader text formatting (snprintf) is not an output call
# and is intentionally not matched.
#
# Inputs:
#   -DSOURCE_DIR=<repository root>

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "check_no_stdio: SOURCE_DIR is not set")
endif()

file(GLOB _zcsr_stdio_files "${SOURCE_DIR}/modules/glrender/*.c")
set(_zcsr_stdio_violations "")

foreach(_zcsr_file IN LISTS _zcsr_stdio_files)
    file(STRINGS "${_zcsr_file}" _zcsr_hits
         REGEX "(^|[^A-Za-z0-9_])(printf|fprintf|vprintf|vfprintf|puts|putchar)[ \t]*\\(")
    foreach(_zcsr_hit IN LISTS _zcsr_hits)
        list(APPEND _zcsr_stdio_violations "${_zcsr_file}: ${_zcsr_hit}")
    endforeach()
endforeach()

if(_zcsr_stdio_violations)
    string(REPLACE ";" "\n  " _zcsr_stdio_report "${_zcsr_stdio_violations}")
    message(FATAL_ERROR
        "check_no_stdio: modules/glrender contains direct stdio output:\n  "
        "${_zcsr_stdio_report}\n"
        "Use ZCSR_LOG_INFO/WARN/ERROR/ONCE instead.")
endif()

message(STATUS "check_no_stdio: modules/glrender clean")
