# Tier boundary, checked from the symbol table.
#
# The layout tier is a compile-time choice: the COMPACT tier compiles
# zcsr_gl_draw_instances_compact and not zcsr_gl_draw_instances; the FULL and
# POS_UV tiers compile the reverse. The header promises that calling an entry
# the active tier did not compile fails at link time, with no run-time stub.
# That promise is only true if the library really does not define the symbol.
#
# This script reads the module library's symbol table and asserts both
# directions: the absent entry is not defined (an UNDEF reference is fine, a
# SECT definition is not), and the present entry is defined, so a green result
# cannot come from scanning an empty or wrong file.
#
# -DLIB=<library> -DTOOL=<dumpbin> -DABSENT=<symbol> -DPRESENT=<symbol>

foreach(var LIB TOOL ABSENT PRESENT)
  if(NOT DEFINED ${var} OR "${${var}}" STREQUAL "")
    message(FATAL_ERROR "check_tier_symbol_absence: ${var} is required")
  endif()
endforeach()

if(NOT EXISTS "${LIB}")
  message(FATAL_ERROR "check_tier_symbol_absence: library not found: ${LIB}")
endif()

execute_process(
  COMMAND "${TOOL}" /symbols "${LIB}"
  OUTPUT_VARIABLE syms
  ERROR_VARIABLE err
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "check_tier_symbol_absence: dumpbin failed (${rc}): ${err}")
endif()

string(REPLACE "\r\n" "\n" syms "${syms}")
string(REPLACE "\n" ";" lines "${syms}")

function(zcsr_symbol_defined out sym)
  set(found FALSE)
  foreach(line IN LISTS lines)
    if(line MATCHES "\\| ${sym}$")
      if(line MATCHES "SECT")
        set(found TRUE)
      endif()
    endif()
  endforeach()
  set(${out} ${found} PARENT_SCOPE)
endfunction()

zcsr_symbol_defined(absent_defined "${ABSENT}")
if(absent_defined)
  message(FATAL_ERROR
    "check_tier_symbol_absence: ${ABSENT} is defined by ${LIB}; "
    "the active tier claims not to compile it, so a caller could link a path "
    "this build never produced")
endif()

zcsr_symbol_defined(present_defined "${PRESENT}")
if(NOT present_defined)
  message(FATAL_ERROR
    "check_tier_symbol_absence: control symbol ${PRESENT} is missing from ${LIB}; "
    "the scan is vacuous")
endif()

message(STATUS
  "tier boundary ok: ${ABSENT} absent, ${PRESENT} present in ${LIB}")
