# check_tier_option_contract.cmake — tier option contract gate (CTest: tier_option_contract)
#
# Locks the compile-time tier option contract at the parsing layer:
#   - the legal value tables for the layout, sort and persistent-ring axes;
#   - the resolver that maps a layout tier to its link-boundary symbol pair,
#     and its rejection of unknown values;
#   - a static audit of the root CMakeLists cache declarations, so an axis
#     cannot silently advertise an out-of-enum choice.
#
# Scope note: end-to-end "an illegal configure value aborts with FATAL_ERROR"
# is enforced by the root CMakeLists validation change owned separately. This
# gate does not nest a configure: against the current root an out-of-enum
# value still falls back to the default tier, so a nested negative configure
# would fail for the wrong reason. Until that root validation lands, this check
# covers the resolver direction table, rejection of unknown inputs on the test
# side, and enumeration-declaration drift.
#
# Input (passed by add_test):
#   -DSOURCE_DIR=<repo source root>

# CMake 3.22 still defaults CMP0057 to OLD; enable the modern IN_LIST
# evaluation used below. The Windows CMake is newer, but the gate must pass
# on the oldest supported CI CMake too.
cmake_policy(SET CMP0057 NEW)

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "check_tier_option_contract: SOURCE_DIR is not set")
endif()
file(TO_CMAKE_PATH "${SOURCE_DIR}" ZCSR_TC_SRC)

# --- legal value tables (mirror include/zcsr/render_tier.h) -------------------

set(ZCSR_TC_LAYOUT_VALUES full pos_uv compact)
set(ZCSR_TC_SORT_VALUES   key none full)
set(ZCSR_TC_RING_VALUES   0 1)

set(ZCSR_TC_VIOLATIONS "")

# --- layout resolver: same direction rule as the glrender_tier_absence test --

function(zcsr_tc_layout_resolve layout ok_out absent_out present_out)
    if(layout STREQUAL "compact")
        set(${ok_out} TRUE PARENT_SCOPE)
        set(${absent_out} "zcsr_gl_draw_instances" PARENT_SCOPE)
        set(${present_out} "zcsr_gl_draw_instances_compact" PARENT_SCOPE)
    elseif(layout STREQUAL "full" OR layout STREQUAL "pos_uv")
        set(${ok_out} TRUE PARENT_SCOPE)
        set(${absent_out} "zcsr_gl_draw_instances_compact" PARENT_SCOPE)
        set(${present_out} "zcsr_gl_draw_instances" PARENT_SCOPE)
    else()
        set(${ok_out} FALSE PARENT_SCOPE)
        set(${absent_out} "" PARENT_SCOPE)
        set(${present_out} "" PARENT_SCOPE)
    endif()
endfunction()

# Positive cases: every legal layout must resolve to the correct pair.
set(_positive_cases
    "full|zcsr_gl_draw_instances_compact|zcsr_gl_draw_instances"
    "pos_uv|zcsr_gl_draw_instances_compact|zcsr_gl_draw_instances"
    "compact|zcsr_gl_draw_instances|zcsr_gl_draw_instances_compact")

foreach(_case IN LISTS _positive_cases)
    string(REPLACE "|" ";" _parts "${_case}")
    list(GET _parts 0 _layout)
    list(GET _parts 1 _exp_absent)
    list(GET _parts 2 _exp_present)
    zcsr_tc_layout_resolve("${_layout}" _ok _absent _present)
    if(NOT _ok OR NOT _absent STREQUAL _exp_absent OR NOT _present STREQUAL _exp_present)
        list(APPEND ZCSR_TC_VIOLATIONS
            "layout ${_layout}: resolver pair mismatch "
            "(expected absent=${_exp_absent}, present=${_exp_present}; "
            "got absent=${_absent}, present=${_present})")
    endif()
endforeach()

# Negative cases: unknown or malformed values must be rejected, not defaulted.
set(_negative_values "" "bogus" "FULL" "compact " "full,compact" "1" "none")
foreach(_layout IN LISTS _negative_values)
    zcsr_tc_layout_resolve("${_layout}" _ok _absent _present)
    if(_ok)
        list(APPEND ZCSR_TC_VIOLATIONS
            "layout '${_layout}': unknown value was accepted by the resolver")
    endif()
endforeach()

# --- static audit of the root CMakeLists declarations -------------------------

set(_root "${ZCSR_TC_SRC}/CMakeLists.txt")
if(NOT EXISTS "${_root}")
    message(FATAL_ERROR "check_tier_option_contract: root CMakeLists.txt not found: ${_root}")
endif()
file(READ "${_root}" _root_text)
string(REPLACE "\r\n" "\n" _root_text "${_root_text}")
string(REPLACE "\n" ";" _root_lines "${_root_text}")

foreach(_axis IN ITEMS ZCSR_INSTANCE_LAYOUT ZCSR_SORT_TIER)
    set(_has_cache FALSE)
    set(_has_strings FALSE)
    set(_listed "")
    foreach(_line IN LISTS _root_lines)
        if(_line MATCHES "set[ \t]*\\(" AND _line MATCHES "${_axis}" AND
           _line MATCHES "CACHE[ \t]+STRING")
            set(_has_cache TRUE)
        endif()
        if(_line MATCHES "set_property[ \t]*\\([ \t]*CACHE[ \t]+${_axis}[ \t]+PROPERTY[ \t]+STRINGS[ \t]+([^)]*)\\)")
            set(_has_strings TRUE)
            set(_listed "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(NOT _has_cache)
        list(APPEND ZCSR_TC_VIOLATIONS
            "${_axis}: not declared as a CACHE STRING in root CMakeLists.txt")
    endif()
    if(NOT _has_strings)
        list(APPEND ZCSR_TC_VIOLATIONS
            "${_axis}: no STRINGS enumeration property in root CMakeLists.txt")
    else()
        separate_arguments(_listed)
        if(_axis STREQUAL "ZCSR_INSTANCE_LAYOUT")
            set(_legal ${ZCSR_TC_LAYOUT_VALUES})
        else()
            set(_legal ${ZCSR_TC_SORT_VALUES})
        endif()
        foreach(_tok IN LISTS _listed)
            if(NOT _tok IN_LIST _legal)
                list(APPEND ZCSR_TC_VIOLATIONS
                    "${_axis}: root enumeration lists out-of-contract value '${_tok}'")
            endif()
        endforeach()
    endif()
endforeach()

# The persistent-ring axis is a root boolean option defaulting OFF, wired to a
# global compile definition. The source #ifndef in glrender_internal.h is only
# the fallback for TUs assembled outside this build; it must not be the only
# configuration path.
set(_ring_option FALSE)
set(_ring_definition FALSE)
foreach(_line IN LISTS _root_lines)
    if(_line MATCHES "option[ \t]*\\([ \t]*ZCSR_INST_PERSISTENT_RING")
        set(_ring_option TRUE)
    endif()
    if(_line MATCHES "add_compile_definitions[ \t]*\\([ \t]*ZCSR_INST_PERSISTENT_RING=")
        set(_ring_definition TRUE)
    endif()
endforeach()
if(NOT _ring_option)
    list(APPEND ZCSR_TC_VIOLATIONS
        "ZCSR_INST_PERSISTENT_RING: missing root boolean option (source #ifndef alone is not a configuration path)")
endif()
if(NOT _ring_definition)
    list(APPEND ZCSR_TC_VIOLATIONS
        "ZCSR_INST_PERSISTENT_RING: root option is not wired to add_compile_definitions")
endif()

set(_guard "${ZCSR_TC_SRC}/modules/glrender/glrender_internal.h")
if(NOT EXISTS "${_guard}")
    list(APPEND ZCSR_TC_VIOLATIONS "persistent-ring guard header not found: ${_guard}")
else()
    file(READ "${_guard}" _guard_text)
    if(NOT _guard_text MATCHES "#ifndef[ \t]+ZCSR_INST_PERSISTENT_RING")
        list(APPEND ZCSR_TC_VIOLATIONS
            "ZCSR_INST_PERSISTENT_RING: source #ifndef guard missing in glrender_internal.h")
    endif()
endif()

# --- report -------------------------------------------------------------------

list(LENGTH ZCSR_TC_VIOLATIONS _violation_count)
if(_violation_count GREATER 0)
    message(STATUS "tier_option_contract: ${_violation_count} violation(s)")
    foreach(_v IN LISTS ZCSR_TC_VIOLATIONS)
        message(STATUS "  ${_v}")
    endforeach()
    message(FATAL_ERROR
        "tier_option_contract failed: the tier option contract drifted; "
        "see the violations above.")
endif()

message(STATUS
    "tier_option_contract ok: layout={${ZCSR_TC_LAYOUT_VALUES}} "
    "sort={${ZCSR_TC_SORT_VALUES}} ring={${ZCSR_TC_RING_VALUES}}")
