# Guard the explicit log source list against directory drift.
#
# The core module uses a non-recursive GLOB, so modules/core/log/*.c is
# deliberately selected by hand in the root CMakeLists.  Adding a translation
# unit there without updating the manifest would otherwise fail only at link
# time (or, worse, never be linked at all).  This is a configure-time list vs.
# on-disk list check, so the failure is immediate.
#
# -DDIR=<modules/core/log> -DEXPECTED=<name1|name2|...>

foreach(var DIR EXPECTED)
  if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
    message(FATAL_ERROR "check_log_source_manifest: ${var} is required")
  endif()
endforeach()

if(NOT IS_DIRECTORY "${DIR}")
  message(FATAL_ERROR "check_log_source_manifest: directory not found: ${DIR}")
endif()

file(GLOB actual "${DIR}/*.c")
set(actual_names "")
foreach(path IN LISTS actual)
  get_filename_component(name "${path}" NAME)
  list(APPEND actual_names "${name}")
endforeach()

string(REPLACE "|" ";" expected_names "${EXPECTED}")
list(SORT actual_names)
list(SORT expected_names)

if(NOT "${actual_names}" STREQUAL "${expected_names}")
  message(FATAL_ERROR
    "check_log_source_manifest: directory/manifest mismatch\n"
    "  directory: ${actual_names}\n"
    "  manifest:  ${expected_names}")
endif()

list(LENGTH actual_names count)
message(STATUS "log source manifest ok: ${count} .c files")
