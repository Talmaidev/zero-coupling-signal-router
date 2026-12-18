# check_generated_projection.cmake — projection source/product sync guard.
#
# Regenerates the per-camera CPU forward + GLSL fragments into WORK_DIR and
# compares them byte-for-byte (MD5) against the artifacts checked into the
# tree. WORK_DIR is mandatory, absolute, named check_generated_projection, and
# must lie outside SOURCE_DIR; this script never falls back to the current
# working directory. A hand-edited artifact that drifts from its projection source fails
# here; the only supported edit path is to change the projection source and
# regenerate through the generator.
#
# Also re-proves the 2D / 2.5D separation: the 2D fragment carries no shear
# term and no u_k uniform, the 2.5D fragment carries the shear term only.
#
# Pure CMake script mode; no compiler, no platform toolchain. Requires a
# Python interpreter on PATH (python/py/python3).

if(NOT DEFINED SOURCE_DIR)
    message(FATAL_ERROR "check_generated_projection: SOURCE_DIR is required")
endif()
if(NOT DEFINED WORK_DIR OR "${WORK_DIR}" STREQUAL "")
    message(FATAL_ERROR "check_generated_projection: WORK_DIR is required")
endif()

file(TO_CMAKE_PATH "${SOURCE_DIR}" _source_dir)
file(TO_CMAKE_PATH "${WORK_DIR}" _work_dir)
if(NOT IS_ABSOLUTE "${_work_dir}")
    message(FATAL_ERROR
        "check_generated_projection: WORK_DIR must be an absolute build-tree path")
endif()
get_filename_component(_work_dir_abs "${_work_dir}" ABSOLUTE)
get_filename_component(_source_dir_abs "${_source_dir}" ABSOLUTE)
get_filename_component(_work_dir_name "${_work_dir_abs}" NAME)
if(NOT _work_dir_name STREQUAL "check_generated_projection")
    message(FATAL_ERROR
        "check_generated_projection: WORK_DIR must end in check_generated_projection")
endif()

if(CMAKE_HOST_WIN32)
  string(TOLOWER "${_work_dir_abs}" _work_cmp)
  string(TOLOWER "${_source_dir_abs}" _source_cmp)
else()
  set(_work_cmp "${_work_dir_abs}")
  set(_source_cmp "${_source_dir_abs}")
endif()
string(FIND "${_work_cmp}" "${_source_cmp}/" _inside_source)
if(_work_cmp STREQUAL _source_cmp OR _inside_source EQUAL 0)
    message(FATAL_ERROR
        "check_generated_projection: WORK_DIR must not be inside SOURCE_DIR")
endif()
if(DEFINED CMAKE_CURRENT_BINARY_DIR)
  get_filename_component(_cwd_abs "${CMAKE_CURRENT_BINARY_DIR}" ABSOLUTE)
  if(CMAKE_HOST_WIN32)
    string(TOLOWER "${_cwd_abs}" _cwd_cmp)
  else()
    set(_cwd_cmp "${_cwd_abs}")
  endif()
  if(_work_cmp STREQUAL _cwd_cmp)
    message(FATAL_ERROR
        "check_generated_projection: WORK_DIR must not be the working directory")
  endif()
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  set(_py "${Python3_EXECUTABLE}")
else()
  find_program(_py NAMES python3 python py)
endif()
if(NOT _py)
  message(FATAL_ERROR "check_generated_projection: Python interpreter not found")
endif()

set(_gen "${_source_dir_abs}/tools/gen_camera_projection.py")
set(_src_dir "${_source_dir_abs}/projection")
set(_tree_dir "${_source_dir_abs}/include/zcsr/generated")

set(_artifacts
  camera_2d_forward.h
  camera_2d_projection.h
  camera_2_5d_forward.h
  camera_2_5d_projection.h)

set(_tmp "${_work_dir_abs}")
file(REMOVE_RECURSE "${_tmp}")
file(MAKE_DIRECTORY "${_tmp}")

execute_process(
  COMMAND "${_py}" "${_gen}" "${_src_dir}" "${_tmp}"
  RESULT_VARIABLE _rc
  OUTPUT_VARIABLE _out
  ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR
    "check_generated_projection: generator failed:\n${_out}\n${_err}")
endif()

set(_failures 0)
foreach(_art IN LISTS _artifacts)
  if(NOT EXISTS "${_tree_dir}/${_art}")
    message(SEND_ERROR "check_generated_projection: in-tree artifact missing: ${_art}")
    set(_failures 1)
    continue()
  endif()
  file(MD5 "${_tmp}/${_art}" _hash_regen)
  file(MD5 "${_tree_dir}/${_art}" _hash_tree)
  if(NOT _hash_regen STREQUAL _hash_tree)
    message(SEND_ERROR
      "check_generated_projection: ${_art} drifts from its projection source; "
      "regenerate with tools/gen_camera_projection.py")
    set(_failures 1)
  endif()
endforeach()

# Separation proofs: the 2D products must not reference the shear uniform;
# the 2.5D products must carry it. No merged u_k branch is allowed. The
# generator controls every header comment, so these token matches target code.
file(READ "${_tree_dir}/camera_2d_forward.h" _2d_cpu)
file(READ "${_tree_dir}/camera_2d_projection.h" _2d_glsl)
file(READ "${_tree_dir}/camera_2_5d_forward.h" _25d_cpu)
file(READ "${_tree_dir}/camera_2_5d_projection.h" _25d_glsl)

if(_2d_cpu MATCHES "height_shear" OR _2d_glsl MATCHES "u_k")
  message(SEND_ERROR "check_generated_projection: 2D product must not carry a shear term/u_k")
  set(_failures 1)
endif()
if(NOT _25d_cpu MATCHES "height_shear" OR NOT _25d_glsl MATCHES "u_k")
  message(SEND_ERROR "check_generated_projection: 2.5D product must carry the shear uniform")
  set(_failures 1)
endif()

# Production-side consumption proofs: the CPU camera/env modules and the GL geo
# carrier must actually consume the generated fragments. A hand-written second
# forward that bypasses the generated header must fail here.

set(_cpu_consumers
  "modules/camera_2d/camera_2d.c|camera_2d_forward.h|zcsr_generated_camera_2d_forward"
  "modules/camera_2_5d/camera_2_5d.c|camera_2_5d_forward.h|zcsr_generated_camera_2_5d_forward"
  "modules/linear_env_2d/linear_env_2d.c|camera_2d_forward.h|zcsr_generated_camera_2d_forward"
  "modules/linear_env_2_5d/linear_env_2_5d.c|camera_2_5d_forward.h|zcsr_generated_camera_2_5d_forward")

foreach(_entry IN LISTS _cpu_consumers)
  string(REPLACE "|" ";" _parts "${_entry}")
  list(GET _parts 0 _rel)
  list(GET _parts 1 _hdr)
  list(GET _parts 2 _sym)
  set(_path "${_source_dir_abs}/${_rel}")
  if(NOT EXISTS "${_path}")
    message(SEND_ERROR "check_generated_projection: consumer source missing: ${_rel}")
    set(_failures 1)
    continue()
  endif()
  file(READ "${_path}" _text)
  if(NOT _text MATCHES "zcsr/generated/${_hdr}")
    message(SEND_ERROR "check_generated_projection: ${_rel} does not include ${_hdr}")
    set(_failures 1)
  endif()
  if(NOT _text MATCHES "${_sym}")
    message(SEND_ERROR "check_generated_projection: ${_rel} does not call ${_sym}")
    set(_failures 1)
  endif()
endforeach()

# GL geo carrier: both projection headers are included; each camera identity
# owns three VS variants (flat / textured / normal-mapped), so the 2D GLSL
# macro appears exactly three times and the 2.5D GLSL macro exactly three times.
set(_geo "${_source_dir_abs}/modules/glrender/glrender_l2d_geo.c")
if(NOT EXISTS "${_geo}")
  message(SEND_ERROR "check_generated_projection: geo carrier source missing: glrender_l2d_geo.c")
  set(_failures 1)
else()
  file(READ "${_geo}" _geo_text)
  if(NOT _geo_text MATCHES "zcsr/generated/camera_2d_projection.h" OR
     NOT _geo_text MATCHES "zcsr/generated/camera_2_5d_projection.h")
    message(SEND_ERROR "check_generated_projection: geo carrier must include both generated projection headers")
    set(_failures 1)
  endif()
  # Count actual VS source references (whole-line comments are excluded below
  # so a prose mention of the macro name cannot inflate the program count).
  string(REPLACE "\n" ";" _geo_lines "${_geo_text}")
  set(_geo_code "")
  foreach(_line IN LISTS _geo_lines)
    if(NOT _line MATCHES "^[ \t]*(//|/\\*)")
      set(_geo_code "${_geo_code}\n${_line}")
    endif()
  endforeach()
  string(REGEX MATCHALL "ZCSR_GLSL_CAMERA_2D_PROJECTION" _n2d "${_geo_code}")
  string(REGEX MATCHALL "ZCSR_GLSL_CAMERA_2_5D_PROJECTION" _n25d "${_geo_code}")
  list(LENGTH _n2d _count_2d)
  list(LENGTH _n25d _count_25d)
  if(NOT _count_2d EQUAL 3)
    message(SEND_ERROR "check_generated_projection: 2D GLSL projection used by ${_count_2d} VS programs; expected 3")
    set(_failures 1)
  endif()
  if(NOT _count_25d EQUAL 3)
    message(SEND_ERROR "check_generated_projection: 2.5D GLSL projection used by ${_count_25d} VS programs; expected 3")
    set(_failures 1)
  endif()
endif()

# Legacy projection codegen artifacts / old sources are already enforced absent
# across production by tests/check_legacy_camera_absent.cmake; this guard does not
# duplicate that token list here.

if(_failures)
  message(FATAL_ERROR
    "check_generated_projection: projection source/product sync guard failed")
endif()
message(STATUS
  "check_generated_projection: all projection artifacts match their sources; "
  "2D/2.5D fragments separated")
