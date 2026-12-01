# check_preprocessor_guard.cmake — baseline guard wrapper (CTest: preprocessor_guard)
#
# Thin CMake script-mode wrapper around tools/check_preprocessor_guard.ps1.
# The scanner itself is PowerShell: it enumerates modules/**/*.c and
# modules/**/*.h, excludes header inclusion guards, classifies the remaining
# conditional branches, and compares the result with the committed baseline
# snapshot. This wrapper resolves the runner and propagates its exit code; it
# writes nothing in verify mode and holds no machine-specific absolute path.
#
# Inputs (passed by add_test):
#   -DSOURCE_DIR=<repo source root>
#   -DBASELINE=<path to baseline snapshot>
#   -DWRITE_BASELINE=OFF|ON   (optional, default OFF; refresh mode)

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "check_preprocessor_guard: SOURCE_DIR is not set")
endif()
if(NOT BASELINE)
    message(FATAL_ERROR "check_preprocessor_guard: BASELINE is not set")
endif()
if(NOT DEFINED WRITE_BASELINE)
    set(WRITE_BASELINE OFF)
endif()

find_program(ZCSR_PWSH_EXECUTABLE pwsh)
if(NOT ZCSR_PWSH_EXECUTABLE)
    find_program(ZCSR_PWSH_EXECUTABLE powershell)
endif()
if(NOT ZCSR_PWSH_EXECUTABLE)
    message(FATAL_ERROR
        "check_preprocessor_guard: neither pwsh nor powershell was found on PATH")
endif()

set(_pg_runner "${SOURCE_DIR}/tools/check_preprocessor_guard.ps1")
if(NOT EXISTS "${_pg_runner}")
    message(FATAL_ERROR "check_preprocessor_guard: runner not found: ${_pg_runner}")
endif()

set(_pg_args -NoProfile -ExecutionPolicy Bypass -File "${_pg_runner}"
    -SourceDir "${SOURCE_DIR}" -Baseline "${BASELINE}")
if(WRITE_BASELINE)
    list(APPEND _pg_args -WriteBaseline)
endif()

execute_process(
    COMMAND "${ZCSR_PWSH_EXECUTABLE}" ${_pg_args}
    RESULT_VARIABLE _pg_rc
    OUTPUT_VARIABLE _pg_out
    ERROR_VARIABLE _pg_err)

message(STATUS "${_pg_out}")
if(_pg_err)
    message(STATUS "${_pg_err}")
endif()

if(NOT _pg_rc EQUAL 0)
    message(FATAL_ERROR
        "check_preprocessor_guard failed (runner exit ${_pg_rc}); see the "
        "preprocessor audit output above.")
endif()
