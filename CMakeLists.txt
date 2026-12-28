cmake_minimum_required(VERSION 3.21)

# --- Hard guard: the build tree must live OUTSIDE the source tree ------------
# ZCSR repositories (and their Linux checkouts)
# must stay free of build output: no in-source builds, no in-repo build/ or
# build-*/ directories, no scratch CMakeCache.txt. This is enforced here at
# configure time so a stale command line cannot silently re-pollute the tree.
#
# Guard interval: CMAKE_BINARY_DIR == CMAKE_SOURCE_DIR, or CMAKE_BINARY_DIR is
# located underneath CMAKE_SOURCE_DIR. Comparison is case-insensitive on
# Windows (paths there are case-insensitive) and separator-aware, so a sibling
# directory whose name merely starts with the source path is still allowed.
# 中文对照：硬门禁——构建树必须位于源码树之外。ZCSR 仓库及其 Linux 检出不得包含构建输出：
# 禁止 in-source 构建、仓库内 build/ 或 build-*/ 目录、临时 CMakeCache.txt。configure 时在此
# 强制检查，防止陈旧命令行悄悄污染源码树。判断区间为 CMAKE_BINARY_DIR 等于 CMAKE_SOURCE_DIR
# 或位于其下；Windows 路径大小写不敏感并感知分隔符，因此仅名称以源码路径开头的同级目录
# 仍被允许。
if(CMAKE_BINARY_DIR)
  # Normalise to forward slashes first (file(TO_CMAKE_PATH) exists since 3.16,
  # unlike cmake_path, which would raise the minimum CMake version).
  file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}" _zcsr_guard_src)
  file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" _zcsr_guard_bin)
  if(WIN32)
    string(TOLOWER "${_zcsr_guard_src}" _zcsr_guard_src_cmp)
    string(TOLOWER "${_zcsr_guard_bin}" _zcsr_guard_bin_cmp)
  else()
    set(_zcsr_guard_src_cmp "${_zcsr_guard_src}")
    set(_zcsr_guard_bin_cmp "${_zcsr_guard_bin}")
  endif()
  string(LENGTH "${_zcsr_guard_src_cmp}" _zcsr_guard_src_len)
  string(SUBSTRING "${_zcsr_guard_bin_cmp}" 0 ${_zcsr_guard_src_len}
         _zcsr_guard_bin_head)
  set(_zcsr_guard_in_repo FALSE)
  if(_zcsr_guard_bin_cmp STREQUAL _zcsr_guard_src_cmp)
    set(_zcsr_guard_in_repo TRUE)
  elseif(_zcsr_guard_bin_head STREQUAL _zcsr_guard_src_cmp)
    string(SUBSTRING "${_zcsr_guard_bin_cmp}" ${_zcsr_guard_src_len} 1
           _zcsr_guard_sep)
    if(_zcsr_guard_sep STREQUAL "/" OR _zcsr_guard_sep STREQUAL "\\")
      set(_zcsr_guard_in_repo TRUE)
    endif()
  endif()
  if(_zcsr_guard_in_repo)
    get_filename_component(_zcsr_repo_name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    get_filename_component(_zcsr_default_build_root
      "${CMAKE_CURRENT_SOURCE_DIR}/../../build" ABSOLUTE)
    message(FATAL_ERROR
      "In-repo build directory refused by ZCSR build-layout guard.\n"
      "  CMAKE_SOURCE_DIR = ${CMAKE_SOURCE_DIR}\n"
      "  CMAKE_BINARY_DIR = ${CMAKE_BINARY_DIR}\n"
      "\n"
      "Build trees must live outside the source tree; the checkout must stay clean.\n"
      "Use any absolute out-of-tree build directory. The portable default is:\n"
      "  ${_zcsr_default_build_root}/zcsr/${_zcsr_repo_name}/<preset>\n"
      "\n"
      "Example:\n"
      "  cmake -S . -B \"${_zcsr_default_build_root}/zcsr/${_zcsr_repo_name}/win-msvc\"\n"
      "  cmake -S . -B \"${_zcsr_default_build_root}/zcsr/${_zcsr_repo_name}/linux-gcc\"\n"
      "\n"
      "Pass -B explicitly (or set ZCSR_BUILD_ROOT in your own wrapper) to use\n"
      "another out-of-tree root.\n")
  endif()
  unset(_zcsr_repo_name)
  unset(_zcsr_default_build_root)
  unset(_zcsr_guard_src)
  unset(_zcsr_guard_bin)
  unset(_zcsr_guard_src_cmp)
  unset(_zcsr_guard_bin_cmp)
  unset(_zcsr_guard_src_len)
  unset(_zcsr_guard_bin_head)
  unset(_zcsr_guard_sep)
  unset(_zcsr_guard_in_repo)
endif()

set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING
    "Minimum supported macOS version")

project(zcsr VERSION 1.0.0 LANGUAGES C)

# CTest is the canonical switch for the audit/acceptance tests. The repository
# keeps its historical ZCSR_BUILD_TESTS cache variable as a compatibility
# alias (default follows BUILD_TESTING); both must be enabled to register the
# test tree.
# 中文对照：CTest 是审计/验收测试的规范开关；仓库保留历史 ZCSR_BUILD_TESTS 缓存变量作为
# 兼容别名（默认跟随 BUILD_TESTING），两者都启用才注册测试树。
include(CTest)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_C_STANDARD 17)          # C17/C18 — no C++
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)        # Keep ##__VA_ARGS__ (DEV-001) explicit
# Warning flags differ by toolchain: GCC/Clang use -Wall -Wextra -Wpedantic; MSVC uses /W4.
if(MSVC)
  # /utf-8: 仓库内源文件全部是严格 UTF-8 无 BOM。MSVC 默认按当前 ANSI 代码页解释源文件，
  # 非中文 Windows 与英文 Windows 上这些字面量会变成乱码；/utf-8 让源码按 UTF-8 解释，源码与运行时
  # 字面量在三平台一致。
  add_compile_options(/W4 /WX /utf-8 /experimental:c11atomics) # audiomix uses C17 <stdatomic.h>
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS) # fopen/strncpy/... are fine here, not C4996
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
  # DEV-001: the zero-vararg log macros use the ##__VA_ARGS__ GNU extension.
  # GCC and MSVC accept it silently; Clang reports the zero-vararg token pasting
  # as a GNU extension under -Wpedantic. This extension is an accepted documented
  # deviation (docs/DEVIATIONS.md DEV-001), so silence only that Clang diagnostic
  # rather than restructure the C17 macro (C17 has no __VA_OPT__).
  if(CMAKE_C_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wno-gnu-zero-variadic-macro-arguments)
    # Vendored single-file decoders (DEV-003) carry Clang-only diagnostics that
    # are not ours to fix: a tautological pointer-range guard in stb_vorbis.c,
    # and unknown warning groups referenced by the GCC-only diagnostic pragmas.
    # Suppress these at the toolchain level instead of adding per-file
    # preprocessor branches, so the preprocessor-debt baseline does not grow.
    add_compile_options(-Wno-tautological-compare)
    add_compile_options(-Wno-unknown-warning-option)
  endif()
  # Linux strict gate: on Linux GCC/Clang, warnings are promoted to errors.
  # The knob exists for local bisects only; CI keeps it ON. Other non-MSVC
  # targets (macOS, Android NDK) keep the warn-only policy so this Linux gate
  # does not gate their toolchains.
  option(ZCSR_ENABLE_WERROR "Treat GCC/Clang warnings as errors on Linux" ON)
  option(ZCSR_ENABLE_WCONVERSION "Enable -Wconversion on selected core modules (GCC/Clang)" ON)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ZCSR_ENABLE_WERROR)
    add_compile_options(-Werror)
  endif()
endif()

# --- Three independent render axes (compile-time) -----------------------------
# No profile bundle: each axis is its own cache STRING and maps to the number
# the tier headers expect. No axis implies another; everything resolves through
# compile-time `#if` — there is no runtime tier table.
#
#   ZCSR_INSTANCE_LAYOUT : full | pos_uv | compact -> FULL(0) / POS_UV(1) / COMPACT(2)
#   ZCSR_COLOR_TIER      : linear | direct       -> LINEAR_HDR(0) / DIRECT_SRGB(1)
#   ZCSR_SORT_TIER       : none | key | full     -> NONE(0) / KEY(1) / FULL(2)
#
# Every mapping below is exhaustive: an unrecognized cache value aborts
# configure with FATAL_ERROR instead of silently falling back to the default
# tier (the header `#ifndef` defaults only cover TUs compiled outside this
# build; they must not mask a bad CMake value).
# 中文对照：三条独立 render axis 在编译期决定；没有 profile bundle，每条 axis 都是自己的
# cache STRING，并映射到 tier 头期望的编号。一条 axis 不隐含另一条；全部通过编译期 `#if`
# 解析，不存在运行时 tier 表。下列映射穷举所有合法值：无法识别的 cache 值以 FATAL_ERROR
# 中止 configure，而不是静默回退默认 tier（头文件 `#ifndef` 默认值只覆盖在此构建之外编译
# 的 TU，不能掩盖错误的 CMake 值）。
set(ZCSR_INSTANCE_LAYOUT "full" CACHE STRING "Instance record layout: full | pos_uv | compact")
set_property(CACHE ZCSR_INSTANCE_LAYOUT PROPERTY STRINGS full pos_uv compact)
set(ZCSR_COLOR_TIER "linear" CACHE STRING "Color pipeline tier: linear | direct")
set_property(CACHE ZCSR_COLOR_TIER PROPERTY STRINGS linear direct)
set(ZCSR_SORT_TIER "key" CACHE STRING "Sort stage tier: none | key | full")
set_property(CACHE ZCSR_SORT_TIER PROPERTY STRINGS none key full)

if(ZCSR_INSTANCE_LAYOUT STREQUAL "full")
  set(_zcsr_layout_num 0)   # ZCSR_LAYOUT_FULL
elseif(ZCSR_INSTANCE_LAYOUT STREQUAL "pos_uv")
  set(_zcsr_layout_num 1)   # ZCSR_LAYOUT_POS_UV
elseif(ZCSR_INSTANCE_LAYOUT STREQUAL "compact")
  set(_zcsr_layout_num 2)   # ZCSR_LAYOUT_COMPACT
else()
  message(FATAL_ERROR "ZCSR_INSTANCE_LAYOUT='${ZCSR_INSTANCE_LAYOUT}' is not a valid layout tier; expected one of: full, pos_uv, compact.")
endif()

if(ZCSR_COLOR_TIER STREQUAL "linear")
  set(_zcsr_color_num 0)    # ZCSR_COLOR_OPT_LINEAR_HDR
elseif(ZCSR_COLOR_TIER STREQUAL "direct")
  set(_zcsr_color_num 1)    # ZCSR_COLOR_OPT_DIRECT_SRGB
else()
  message(FATAL_ERROR "ZCSR_COLOR_TIER='${ZCSR_COLOR_TIER}' is not a valid color tier; expected one of: linear, direct.")
endif()

if(ZCSR_SORT_TIER STREQUAL "none")
  set(_zcsr_sort_num 0)     # ZCSR_SORT_TIER_NONE
elseif(ZCSR_SORT_TIER STREQUAL "key")
  set(_zcsr_sort_num 1)     # ZCSR_SORT_TIER_KEY
elseif(ZCSR_SORT_TIER STREQUAL "full")
  set(_zcsr_sort_num 2)     # ZCSR_SORT_TIER_FULL
else()
  message(FATAL_ERROR "ZCSR_SORT_TIER='${ZCSR_SORT_TIER}' is not a valid sort tier; expected one of: none, key, full.")
endif()

# Persistent mapped instance ring: independent opt-in tier, off by default.
# Wired here so a command-line -DZCSR_INST_PERSISTENT_RING=ON reaches the
# global compile definitions; render_tier.h keeps its own `#ifndef` 0 default
# for TUs assembled outside this build.
option(ZCSR_INST_PERSISTENT_RING "Use a persistent mapped instance VBO ring" OFF)
if(ZCSR_INST_PERSISTENT_RING)
  set(_zcsr_persist_ring 1)
else()
  set(_zcsr_persist_ring 0)
endif()

# Global definitions (not scoped to the glrender target) so module TUs and
# every contract test inherit the same tier assembly.
add_compile_definitions(ZCSR_INSTANCE_LAYOUT=${_zcsr_layout_num})
add_compile_definitions(ZCSR_COLOR_TIER=${_zcsr_color_num})
add_compile_definitions(ZCSR_SORT_TIER=${_zcsr_sort_num})
add_compile_definitions(ZCSR_INST_PERSISTENT_RING=${_zcsr_persist_ring})

# macOS backends are Objective-C (.m). Enable only on Apple so Linux/Windows builds stay pure C.
if(APPLE)
  enable_language(OBJC)
endif()

# --- Optional Box2D v3 physics (fetched on demand; zero impact on default builds) ---
option(ZCSR_ENABLE_BOX2D "Fetch Box2D v3 for game projects" OFF)
option(ZCSR_BUILD_TESTS "Build repository-native contract tests" ${BUILD_TESTING})
option(ZCSR_ENABLE_FORMAT_GATE "Build the printf format-gate CTest" ON)
option(ZCSR_BUILD_FUZZERS "Build libFuzzer targets (requires Clang)" OFF)
option(ZCSR_ENABLE_SANITIZERS "Build with ASan+UBSan (GCC/Clang)" OFF)
option(ZCSR_ENABLE_TSAN "Build with ThreadSanitizer (GCC/Clang)" OFF)
if(ZCSR_ENABLE_SANITIZERS AND ZCSR_ENABLE_TSAN)
  message(FATAL_ERROR "ZCSR_ENABLE_SANITIZERS and ZCSR_ENABLE_TSAN are mutually exclusive")
endif()
if(ZCSR_ENABLE_SANITIZERS)
  if(MSVC)
    message(FATAL_ERROR "ZCSR_ENABLE_SANITIZERS is supported with GCC/Clang (use a Linux/GCC build)")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()
if(ZCSR_ENABLE_TSAN)
  if(MSVC)
    message(FATAL_ERROR "ZCSR_ENABLE_TSAN is supported with GCC/Clang (use a Linux/GCC build)")
  endif()
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
  add_link_options(-fsanitize=thread)
endif()
if(ZCSR_ENABLE_BOX2D)
  include(FetchContent)
  FetchContent_Declare(box2d
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG v3.1.1
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(box2d)
endif()

# --- Shared interface contracts: the ONLY include surface modules may use ---
add_library(zcsr_contracts INTERFACE)
target_include_directories(zcsr_contracts INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

# --- Per-camera projection single-source generation -------------------------
# Each camera identity owns an independent source under projection/. The
# generator renders the CPU forward-projection fragment and the GLSL vertex
# projection fragment; the 2D and 2.5D products are separate files and are
# never merged through a shared u_k branch. Artifacts are checked into the
# tree for review and CTest byte-comparison; this step regenerates them when a
# source or the generator changes (the MSVC build dir re-runs the command on
# the dependency refresh).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  set(ZCSR_PYTHON_EXECUTABLE "${Python3_EXECUTABLE}")
else()
  find_program(ZCSR_PYTHON_EXECUTABLE NAMES python3 python py)
endif()
if(NOT ZCSR_PYTHON_EXECUTABLE)
  message(FATAL_ERROR
    "Projection generator: Python interpreter not found (python/py/python3 "
    "must be on PATH); tools/gen_camera_projection.py depends only on the "
    "Python standard library.")
endif()

set(_zcsr_projection_sources
  ${CMAKE_CURRENT_SOURCE_DIR}/projection/camera_2d.proj.json
  ${CMAKE_CURRENT_SOURCE_DIR}/projection/camera_2_5d.proj.json)
set(_zcsr_projection_artifacts
  ${CMAKE_CURRENT_SOURCE_DIR}/include/zcsr/generated/camera_2d_forward.h
  ${CMAKE_CURRENT_SOURCE_DIR}/include/zcsr/generated/camera_2d_projection.h
  ${CMAKE_CURRENT_SOURCE_DIR}/include/zcsr/generated/camera_2_5d_forward.h
  ${CMAKE_CURRENT_SOURCE_DIR}/include/zcsr/generated/camera_2_5d_projection.h)

add_custom_command(
  OUTPUT ${_zcsr_projection_artifacts}
  COMMAND ${ZCSR_PYTHON_EXECUTABLE}
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_camera_projection.py
          ${CMAKE_CURRENT_SOURCE_DIR}/projection
          ${CMAKE_CURRENT_SOURCE_DIR}/include/zcsr/generated
  DEPENDS ${_zcsr_projection_sources}
          ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_camera_projection.py
  COMMENT "Generating per-camera CPU forward + GLSL projection fragments"
  VERBATIM)

# --- Log tier selection -----------------------------------------------------
# The log implementation is selected at compile time.  The API is one header
# and one contract; only the backend TU changes.  `auto` is the repository
# default: tier 1 sync when C17 atomics exist, tier 0 inert otherwise.  Active
# tiers require atomics; tiers 2/3 also require threads and are opt-in:
#   0 inert : no backend, macros stripped at compile level 6
#   1 sync  : no worker; formatting + sink dispatch on the caller thread
#   2 mutex : one worker; bounded ring protected by a mutex
#   3 async : one worker; bounded lock-free MPSC ring
option(ZCSR_LOG_FORCE_MINIMAL
  "Force tier 0 and strip all ZCSR_LOG_* call sites (CI proof target)" OFF)
set(ZCSR_LOG_MODE "auto" CACHE STRING "Log tier: auto | 0 | 1 | 2 | 3")
set_property(CACHE ZCSR_LOG_MODE PROPERTY STRINGS auto 0 1 2 3)
set(ZCSR_HAS_THREADS "AUTO" CACHE STRING
  "Thread capability for the log tier: AUTO | 0 | 1")
set(ZCSR_HAS_ATOMICS "AUTO" CACHE STRING
  "C17 atomics capability for the log tier: AUTO | 0 | 1")

if(ZCSR_HAS_THREADS STREQUAL "AUTO")
  if(WIN32)
    set(ZCSR_HAS_THREADS_RESOLVED 1)
  else()
    find_package(Threads QUIET)
    if(Threads_FOUND)
      set(ZCSR_HAS_THREADS_RESOLVED 1)
    else()
      set(ZCSR_HAS_THREADS_RESOLVED 0)
    endif()
  endif()
else()
  set(ZCSR_HAS_THREADS_RESOLVED ${ZCSR_HAS_THREADS})
endif()
if(NOT ZCSR_HAS_THREADS_RESOLVED MATCHES "0|1")
  message(FATAL_ERROR "ZCSR_HAS_THREADS must be AUTO, 0 or 1")
endif()

if(ZCSR_HAS_ATOMICS STREQUAL "AUTO")
  include(CheckCSourceCompiles)
  if(MSVC)
    set(CMAKE_REQUIRED_FLAGS "/std:c17 /experimental:c11atomics")
  else()
    set(CMAKE_REQUIRED_FLAGS "-std=c17")
  endif()
  check_c_source_compiles([=[
    #include <stdatomic.h>
    int main(void) {
      _Atomic int value = 0;
      atomic_fetch_add_explicit(&value, 1, memory_order_relaxed);
      return (int)atomic_load_explicit(&value, memory_order_relaxed);
    }
  ]=] ZCSR_ATOMICS_PROBE)
  unset(CMAKE_REQUIRED_FLAGS)
  if(ZCSR_ATOMICS_PROBE)
    set(ZCSR_HAS_ATOMICS_RESOLVED 1)
  else()
    set(ZCSR_HAS_ATOMICS_RESOLVED 0)
  endif()
else()
  set(ZCSR_HAS_ATOMICS_RESOLVED ${ZCSR_HAS_ATOMICS})
endif()
if(NOT ZCSR_HAS_ATOMICS_RESOLVED MATCHES "0|1")
  message(FATAL_ERROR "ZCSR_HAS_ATOMICS must be AUTO, 0 or 1")
endif()

if(ZCSR_LOG_FORCE_MINIMAL)
  set(ZCSR_LOG_MODE_RESOLVED 0)
elseif(NOT ZCSR_LOG_MODE STREQUAL "auto")
  set(ZCSR_LOG_MODE_RESOLVED ${ZCSR_LOG_MODE})
elseif(NOT ZCSR_HAS_ATOMICS_RESOLVED)
  # No active tier can work without C17 atomics: the crash ring, tag seqlock
  # and async accounting all depend on them.  Fall back to the inert proof
  # tier rather than failing a default configure.
  set(ZCSR_LOG_MODE_RESOLVED 0)
else()
  # Product default: synchronous, no worker threads, no queue.  Async tiers
  # must be requested explicitly so a deployment never silently changes its
  # ordering, drop and blocking behavior.
  set(ZCSR_LOG_MODE_RESOLVED 1)
endif()
if(NOT ZCSR_LOG_MODE_RESOLVED MATCHES "0|1|2|3")
  message(FATAL_ERROR "ZCSR_LOG_MODE must be auto, 0, 1, 2 or 3")
endif()
if(NOT ZCSR_LOG_MODE_RESOLVED STREQUAL "0"
   AND NOT ZCSR_HAS_ATOMICS_RESOLVED)
  message(FATAL_ERROR
    "active logging tiers require C17 atomics; use ZCSR_LOG_MODE=0 or ZCSR_LOG_FORCE_MINIMAL=ON")
endif()
if(ZCSR_LOG_MODE_RESOLVED STREQUAL "2" AND NOT ZCSR_HAS_THREADS_RESOLVED)
  message(FATAL_ERROR "ZCSR_LOG_MODE=2 requires ZCSR_HAS_THREADS=1")
endif()
if(ZCSR_LOG_MODE_RESOLVED STREQUAL "3"
   AND (NOT ZCSR_HAS_THREADS_RESOLVED OR NOT ZCSR_HAS_ATOMICS_RESOLVED))
  message(FATAL_ERROR "ZCSR_LOG_MODE=3 requires threads and atomics")
endif()

target_compile_definitions(zcsr_contracts INTERFACE
  ZCSR_HAS_ATOMICS=${ZCSR_HAS_ATOMICS_RESOLVED})

if(ZCSR_LOG_MODE_RESOLVED STREQUAL "0")
  # Tier 0 is a proof that the engine still builds with every log call site
  # removed; passing a different compile level would defeat that proof.
  add_compile_definitions(ZCSR_LOG_COMPILE_LEVEL=6)
endif()

message(STATUS
  "ZCSR log tier: ${ZCSR_LOG_MODE_RESOLVED} "
  "(threads=${ZCSR_HAS_THREADS_RESOLVED}, atomics=${ZCSR_HAS_ATOMICS_RESOLVED})")

# --- Optional media prebuilt dependencies (FFmpeg, libwebp) -------------------
# Probed, never fatal: a missing dependency leaves the matching backend compiled
# as an honest fail-closed fallback (caps/supported = false) and the build still
# succeeds. Cache overrides: ZCSR_DEPS_ROOT, ZCSR_FFMPEG_ROOT, ZCSR_LIBWEBP_ROOT.
if(WIN32)
  set(ZCSR_MEDIA_DEPS_PLATFORM "win64")
elseif(APPLE)
  set(ZCSR_MEDIA_DEPS_PLATFORM "macos")
elseif(ANDROID)
  if(CMAKE_ANDROID_ARCH_ABI)
    set(_ZCSR_MEDIA_ANDROID_ABI "${CMAKE_ANDROID_ARCH_ABI}")
  elseif(ANDROID_ABI)
    set(_ZCSR_MEDIA_ANDROID_ABI "${ANDROID_ABI}")
  endif()
  if(_ZCSR_MEDIA_ANDROID_ABI)
    set(ZCSR_MEDIA_DEPS_PLATFORM "android-${_ZCSR_MEDIA_ANDROID_ABI}")
  else()
    set(ZCSR_MEDIA_DEPS_PLATFORM "android")
  endif()
else()
  set(ZCSR_MEDIA_DEPS_PLATFORM "linux64")
endif()
if(NOT DEFINED ZCSR_DEPS_ROOT OR ZCSR_DEPS_ROOT STREQUAL "")
  set(ZCSR_DEPS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/prebuilt/${ZCSR_MEDIA_DEPS_PLATFORM}")
endif()
if(NOT DEFINED ZCSR_FFMPEG_ROOT OR ZCSR_FFMPEG_ROOT STREQUAL "")
  set(ZCSR_FFMPEG_ROOT "${ZCSR_DEPS_ROOT}/ffmpeg")
endif()
if(NOT DEFINED ZCSR_LIBWEBP_ROOT OR ZCSR_LIBWEBP_ROOT STREQUAL "")
  set(ZCSR_LIBWEBP_ROOT "${ZCSR_DEPS_ROOT}/libwebp")
endif()

# Apple dependencies may come from an optional prebuilt root, a Homebrew
# prefix, pkg-config, or the system include/library search. Windows, Linux and
# Android keep their existing prebuilt/distro/NDK search order.
set(ZCSR_MEDIA_EXTRA_INCLUDE_PATHS "")
set(ZCSR_MEDIA_EXTRA_LIBRARY_PATHS "")
if(APPLE)
  list(APPEND ZCSR_MEDIA_EXTRA_INCLUDE_PATHS
    /opt/homebrew/opt/ffmpeg/include
    /opt/homebrew/opt/webp/include
    /opt/homebrew/include
    /usr/local/opt/ffmpeg/include
    /usr/local/opt/webp/include
    /usr/local/include)
  list(APPEND ZCSR_MEDIA_EXTRA_LIBRARY_PATHS
    /opt/homebrew/opt/ffmpeg/lib
    /opt/homebrew/opt/webp/lib
    /opt/homebrew/lib
    /usr/local/opt/ffmpeg/lib
    /usr/local/opt/webp/lib
    /usr/local/lib)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(ZCSR_FFMPEG_PC QUIET
      libavcodec libavformat libavutil libswscale libswresample)
    pkg_check_modules(ZCSR_WEBP_PC QUIET
      libwebp libwebpdemux libsharpyuv)
    if(ZCSR_FFMPEG_PC_INCLUDE_DIRS)
      list(APPEND ZCSR_MEDIA_EXTRA_INCLUDE_PATHS ${ZCSR_FFMPEG_PC_INCLUDE_DIRS})
    endif()
    if(ZCSR_FFMPEG_PC_LIBRARY_DIRS)
      list(APPEND ZCSR_MEDIA_EXTRA_LIBRARY_PATHS ${ZCSR_FFMPEG_PC_LIBRARY_DIRS})
    endif()
    if(ZCSR_WEBP_PC_INCLUDE_DIRS)
      list(APPEND ZCSR_MEDIA_EXTRA_INCLUDE_PATHS ${ZCSR_WEBP_PC_INCLUDE_DIRS})
    endif()
    if(ZCSR_WEBP_PC_LIBRARY_DIRS)
      list(APPEND ZCSR_MEDIA_EXTRA_LIBRARY_PATHS ${ZCSR_WEBP_PC_LIBRARY_DIRS})
    endif()
  endif()
endif()

# Header + library lookup: a prebuilt root keeps headers directly under
# <root>/include, but a distro package lands them in the multiarch dir
# (Debian/Ubuntu: /usr/include/x86_64-linux-gnu) or a subdir (Fedora:
# /usr/include/ffmpeg). Both shapes are probed, so pointing the roots at /usr is
# enough after a plain `apt install libavcodec-dev` / `dnf install ffmpeg-devel`.
#
# A backend is enabled ONLY when BOTH its headers AND every required link
# library are present. A header-only match (dev headers without the import
# archive / shared object) must NOT claim support: that would surface as an
# undefined-symbol failure at link time instead of an honest configure-time
# fail-closed. Missing headers and missing libraries are listed item by item
# in the configure output.
set(ZCSR_MEDIA_ARCH_SUFFIX "")
if(CMAKE_LIBRARY_ARCHITECTURE)
  set(ZCSR_MEDIA_ARCH_SUFFIX "${CMAKE_LIBRARY_ARCHITECTURE}")
endif()

# ---- FFmpeg: header + 5 libraries (avcodec/avformat/avutil/swscale/swresample) ----
unset(ZCSR_AVCODEC_INCLUDE_DIR CACHE)
find_path(ZCSR_AVCODEC_INCLUDE_DIR
  NAMES libavcodec/avcodec.h
  PATHS "${ZCSR_FFMPEG_ROOT}/include"
        "${ZCSR_FFMPEG_ROOT}/include/${ZCSR_MEDIA_ARCH_SUFFIX}"
        "${ZCSR_FFMPEG_ROOT}/include/ffmpeg"
        ${ZCSR_MEDIA_EXTRA_INCLUDE_PATHS}
  NO_DEFAULT_PATH)
if(NOT ZCSR_AVCODEC_INCLUDE_DIR)
  # Distro package under /usr: fall back to the default system include search.
  find_path(ZCSR_AVCODEC_INCLUDE_DIR NAMES libavcodec/avcodec.h)
endif()

set(ZCSR_FFMPEG_LIB_VARS "")
foreach(_ff_lib IN ITEMS avcodec avformat avutil swscale swresample)
  string(TOUPPER "${_ff_lib}" _ff_up)
  unset(ZCSR_${_ff_up}_LIBRARY CACHE)
  find_library(ZCSR_${_ff_up}_LIBRARY
    NAMES ${_ff_lib} ${_ff_lib}-62 ${_ff_lib}-60 ${_ff_lib}-59 ${_ff_lib}-58
    PATHS "${ZCSR_FFMPEG_ROOT}/lib"
          ${ZCSR_MEDIA_EXTRA_LIBRARY_PATHS}
    NO_DEFAULT_PATH)
  if(NOT ZCSR_${_ff_up}_LIBRARY)
    find_library(ZCSR_${_ff_up}_LIBRARY NAMES ${_ff_lib})
  endif()
  list(APPEND ZCSR_FFMPEG_LIB_VARS ZCSR_${_ff_up}_LIBRARY)
endforeach()

# License compliance probe: this project links FFmpeg under the LGPL baseline.
# A GPL or nonfree build must NOT be enabled. Inspect ffmpeg -buildconf (falls
# back to -version) for --enable-gpl / --enable-nonfree. Detection only: this
# never installs or changes the system.
set(ZCSR_FFMPEG_LICENSE "unknown")
set(ZCSR_FFMPEG_GPL FALSE)
set(ZCSR_FFMPEG_NONFREE FALSE)
unset(ZCSR_FFMPEG_TOOL CACHE)
find_program(ZCSR_FFMPEG_TOOL ffmpeg
  PATHS "${ZCSR_FFMPEG_ROOT}/bin" NO_DEFAULT_PATH)
if(NOT ZCSR_FFMPEG_TOOL)
  find_program(ZCSR_FFMPEG_TOOL ffmpeg)
endif()
if(ZCSR_FFMPEG_TOOL)
  execute_process(
    COMMAND ${ZCSR_FFMPEG_TOOL} -buildconf
    OUTPUT_VARIABLE _ff_buildconf
    ERROR_VARIABLE _ff_buildconf_err
    RESULT_VARIABLE _ff_bc_rc)
  if(NOT _ff_bc_rc EQUAL 0 OR NOT _ff_buildconf)
    execute_process(
      COMMAND ${ZCSR_FFMPEG_TOOL} -version
      OUTPUT_VARIABLE _ff_buildconf
      ERROR_VARIABLE _ff_version_err
      RESULT_VARIABLE _ff_ver_rc)
  endif()
  if(_ff_buildconf MATCHES "--enable-gpl")
    set(ZCSR_FFMPEG_GPL TRUE)
  endif()
  if(_ff_buildconf MATCHES "--enable-nonfree")
    set(ZCSR_FFMPEG_NONFREE TRUE)
  endif()
  if(ZCSR_FFMPEG_GPL)
    set(ZCSR_FFMPEG_LICENSE "GPL")
  elseif(ZCSR_FFMPEG_NONFREE)
    set(ZCSR_FFMPEG_LICENSE "nonfree")
  else()
    set(ZCSR_FFMPEG_LICENSE "LGPL")
  endif()
endif()

set(ZCSR_FFMPEG_MISSING "")
if(NOT ZCSR_AVCODEC_INCLUDE_DIR)
  list(APPEND ZCSR_FFMPEG_MISSING "header libavcodec/avcodec.h")
endif()
foreach(_ff_lib IN ITEMS avcodec avformat avutil swscale swresample)
  string(TOUPPER "${_ff_lib}" _ff_up)
  if(NOT ZCSR_${_ff_up}_LIBRARY)
    list(APPEND ZCSR_FFMPEG_MISSING "library lib${_ff_lib}")
  endif()
endforeach()
set(ZCSR_FFMPEG_FOUND TRUE)
if(ZCSR_FFMPEG_MISSING)
  set(ZCSR_FFMPEG_FOUND FALSE)
endif()
if(ZCSR_FFMPEG_GPL OR ZCSR_FFMPEG_NONFREE)
  set(ZCSR_FFMPEG_FOUND FALSE)
endif()

# ---- libwebp: header + 3 libraries (webp / webpdemux / sharpyuv) ----
unset(ZCSR_WEBP_INCLUDE_DIR CACHE)
find_path(ZCSR_WEBP_INCLUDE_DIR
  NAMES webp/decode.h
  PATHS "${ZCSR_LIBWEBP_ROOT}/include"
        "${ZCSR_LIBWEBP_ROOT}/include/${ZCSR_MEDIA_ARCH_SUFFIX}"
        ${ZCSR_MEDIA_EXTRA_INCLUDE_PATHS}
  NO_DEFAULT_PATH)
if(NOT ZCSR_WEBP_INCLUDE_DIR)
  find_path(ZCSR_WEBP_INCLUDE_DIR NAMES webp/decode.h)
endif()

set(ZCSR_WEBP_LIB_VARS "")
foreach(_wp_lib IN ITEMS webp webpdemux sharpyuv)
  string(TOUPPER "${_wp_lib}" _wp_up)
  unset(ZCSR_${_wp_up}_LIBRARY CACHE)
  find_library(ZCSR_${_wp_up}_LIBRARY
    NAMES ${_wp_lib} lib${_wp_lib}
    PATHS "${ZCSR_LIBWEBP_ROOT}/lib"
          ${ZCSR_MEDIA_EXTRA_LIBRARY_PATHS}
    NO_DEFAULT_PATH)
  if(NOT ZCSR_${_wp_up}_LIBRARY)
    find_library(ZCSR_${_wp_up}_LIBRARY NAMES ${_wp_lib} lib${_wp_lib})
  endif()
  list(APPEND ZCSR_WEBP_LIB_VARS ZCSR_${_wp_up}_LIBRARY)
endforeach()

set(ZCSR_WEBP_MISSING "")
if(NOT ZCSR_WEBP_INCLUDE_DIR)
  list(APPEND ZCSR_WEBP_MISSING "header webp/decode.h")
endif()
foreach(_wp_lib IN ITEMS webp webpdemux sharpyuv)
  string(TOUPPER "${_wp_lib}" _wp_up)
  if(NOT ZCSR_${_wp_up}_LIBRARY)
    list(APPEND ZCSR_WEBP_MISSING "library lib${_wp_lib}")
  endif()
endforeach()
set(ZCSR_LIBWEBP_FOUND TRUE)
if(ZCSR_WEBP_MISSING)
  set(ZCSR_LIBWEBP_FOUND FALSE)
endif()

# FFmpeg: AAC/M4A/Opus music backend + video fallback/WebM-WebP backend.
add_library(zcsr_ffmpeg INTERFACE)
if(ZCSR_FFMPEG_FOUND)
  target_include_directories(zcsr_ffmpeg INTERFACE
    $<BUILD_INTERFACE:${ZCSR_AVCODEC_INCLUDE_DIR}>)
  target_compile_definitions(zcsr_ffmpeg INTERFACE ZCSR_HAVE_FFMPEG)
  if(NOT WIN32)
    target_link_directories(zcsr_ffmpeg INTERFACE
      $<BUILD_INTERFACE:${ZCSR_FFMPEG_ROOT}/lib>)
  endif()
  target_link_libraries(zcsr_ffmpeg INTERFACE
    ${ZCSR_AVCODEC_LIBRARY} ${ZCSR_AVFORMAT_LIBRARY} ${ZCSR_AVUTIL_LIBRARY}
    ${ZCSR_SWSCALE_LIBRARY} ${ZCSR_SWRESAMPLE_LIBRARY})
  if(MSVC)
    # The prebuilt FFmpeg import libraries carry a release-CRT defaultlib
    # directive. The Debug link owns msvcrtd; the FFmpeg DLL keeps its own
    # CRT internally, so suppress the release CRT directive here instead of
    # letting it collide with every Debug executable.
    target_link_options(zcsr_ffmpeg INTERFACE
      "$<$<CONFIG:Debug>:/NODEFAULTLIB:msvcrt.lib>")
  endif()
  message(STATUS "FFmpeg backend enabled: ${ZCSR_FFMPEG_ROOT} (license=${ZCSR_FFMPEG_LICENSE})")
else()
  if(ZCSR_FFMPEG_GPL OR ZCSR_FFMPEG_NONFREE)
    message(WARNING
      "FFmpeg backend DISABLED: detected a ${ZCSR_FFMPEG_LICENSE} build "
      "(${ZCSR_FFMPEG_TOOL}). This is GPL/nonfree, NOT the required LGPL "
      "variant, so it is non-compliant and must not be linked. Use an LGPL "
      "shared build (BtbN FFmpeg.LGPL.Shared / vcpkg x64-windows / distro LGPL).")
  else()
    message(STATUS "FFmpeg backend DISABLED (fail-closed) under ${ZCSR_FFMPEG_ROOT}.")
    foreach(_ff_missing IN LISTS ZCSR_FFMPEG_MISSING)
      message(STATUS "  missing: ${_ff_missing}")
    endforeach()
    if(APPLE)
      message(STATUS "  macOS: set ZCSR_FFMPEG_ROOT to an LGPL shared macOS prebuilt root; optional Homebrew/pkg-config/system paths are probed, and the GPL/non-free probe still disables non-compliant FFmpeg.")
    elseif(ANDROID)
      message(STATUS "  Android: set ZCSR_FFMPEG_ROOT to an Android-compatible LGPL shared FFmpeg root; without it this backend stays disabled and its CTest entry is skipped.")
    endif()
    message(STATUS "  music AAC/M4A/Opus and the video FFmpeg fallback are disabled.")
  endif()
endif()

# libwebp: static WebP static/animated image backend.
add_library(zcsr_libwebp INTERFACE)
if(ZCSR_LIBWEBP_FOUND)
  target_include_directories(zcsr_libwebp INTERFACE
    $<BUILD_INTERFACE:${ZCSR_WEBP_INCLUDE_DIR}>)
  target_compile_definitions(zcsr_libwebp INTERFACE ZCSR_HAVE_LIBWEBP)
  if(NOT WIN32)
    target_link_directories(zcsr_libwebp INTERFACE
      $<BUILD_INTERFACE:${ZCSR_LIBWEBP_ROOT}/lib>)
  endif()
  target_link_libraries(zcsr_libwebp INTERFACE
    ${ZCSR_WEBP_LIBRARY} ${ZCSR_WEBPDEMUX_LIBRARY} ${ZCSR_SHARPYUV_LIBRARY})
  message(STATUS "libwebp backend enabled: ${ZCSR_LIBWEBP_ROOT}")
else()
  message(STATUS "libwebp backend DISABLED (fail-closed) under ${ZCSR_LIBWEBP_ROOT}.")
  foreach(_wp_missing IN LISTS ZCSR_WEBP_MISSING)
    message(STATUS "  missing: ${_wp_missing}")
  endforeach()
  if(APPLE)
    message(STATUS "  macOS: install libwebp through Homebrew, or set ZCSR_LIBWEBP_ROOT to a macOS prebuilt root.")
  elseif(ANDROID)
    message(STATUS "  Android: set ZCSR_LIBWEBP_ROOT to an Android-compatible libwebp root; without it WebP stays disabled and its CTest entry is skipped.")
  endif()
  message(STATUS "  WebP decode and animated WebP are disabled.")
endif()

# Keep the wrapper interfaces in the install/export set so install(EXPORT) does
# not complain that an installed module requires a non-exported target.
set_property(GLOBAL APPEND PROPERTY ZCSR_INSTALL_TARGETS zcsr_ffmpeg zcsr_libwebp)

# Off Windows, test executables resolve the shared FFmpeg libraries through
# the build rpath; Windows resolves DLLs via the POST_BUILD copy below
# (zcsr_copy_ffmpeg_runtime).
if(NOT WIN32 AND ZCSR_FFMPEG_FOUND)
  list(APPEND CMAKE_BUILD_RPATH "${ZCSR_FFMPEG_ROOT}/lib")
  if(APPLE)
    list(APPEND CMAKE_BUILD_RPATH ${ZCSR_MEDIA_EXTRA_LIBRARY_PATHS})
  endif()
endif()
if(NOT WIN32 AND ZCSR_LIBWEBP_FOUND)
  list(APPEND CMAKE_BUILD_RPATH "${ZCSR_LIBWEBP_ROOT}/lib")
  if(APPLE)
    list(APPEND CMAKE_BUILD_RPATH ${ZCSR_MEDIA_EXTRA_LIBRARY_PATHS})
  endif()
endif()

# FFmpeg ships as shared DLLs; every test executable that links the backend
# needs them next to the .exe. The copy is one build-wide step, not a POST_BUILD
# per target: with MSBuild building targets in parallel, several copy_directory
# processes wrote the same files and one of them died with "Permission denied".
# The two output roots below cover tests/ and tests/engine/. No-op off Windows.
if(WIN32 AND ZCSR_FFMPEG_FOUND AND ZCSR_BUILD_TESTS
   AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_custom_target(zcsr_ffmpeg_runtime ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/tests/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${ZCSR_FFMPEG_ROOT}/bin" "${CMAKE_BINARY_DIR}/tests/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/tests/engine/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${ZCSR_FFMPEG_ROOT}/bin" "${CMAKE_BINARY_DIR}/tests/engine/$<CONFIG>"
    COMMENT "Copying FFmpeg runtime DLLs (once per build)")
endif()

function(zcsr_copy_ffmpeg_runtime target)
  if(WIN32 AND ZCSR_FFMPEG_FOUND)
    add_dependencies(${target} zcsr_ffmpeg_runtime)
  endif()
endfunction()

# --- Each module compiles independently, seeing ONLY the contracts (zero-coupling) ---
function(zcsr_module name)
  file(GLOB SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/modules/${name}/*.c)
  if(APPLE)
    file(GLOB MSRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/modules/${name}/*.m)
    list(APPEND SRC ${MSRC})
  endif()
  add_library(zcsr_${name} STATIC ${SRC})
  target_link_libraries(zcsr_${name} PUBLIC zcsr_contracts)
  # Conversion checks are enabled only for the two core modules that already
  # carry the strict arithmetic/ABI surface; MSVC has no -Wconversion equivalent.
  if(ZCSR_ENABLE_WCONVERSION AND NOT MSVC AND
     (name STREQUAL "glrender" OR name STREQUAL "scene_io"))
    # Report implicit conversions on the strict core modules. Keep the global
    # -Werror for every other warning; conversion diagnostics stay non-fatal
    # until the type audit for these two modules is complete.
    target_compile_options(zcsr_${name} PRIVATE -Wconversion -Wno-error=conversion -Wno-error=sign-conversion)
  endif()
  set_property(GLOBAL APPEND PROPERTY ZCSR_INSTALL_TARGETS zcsr_${name})
  # 每个模块都可能通过 ZCSR_LOG_* / zcsr_log_write 打日志，而 log 实现在 core。
  # 之前没有声明这条依赖，Windows(link.exe) 靠重扫静态库掩盖了问题；GNU ld 单遍
  # 扫描时，libzcsr_ui.a / libzcsr_file_service.a / libzcsr_viewport.a 里的
  # zcsr_log_write 全都解析不到（undefined reference）。在宏里统一声明，链接顺序
  # 与传递依赖一次性闭合。
  if(NOT name STREQUAL "core" AND NOT name STREQUAL "thread")
    target_link_libraries(zcsr_${name} PUBLIC zcsr_core)
  endif()
  if(APPLE AND MSRC)
    set_source_files_properties(${MSRC} PROPERTIES COMPILE_OPTIONS "-fobjc-arc") # Cocoa backends use ARC
  endif()
endfunction()

zcsr_module(core)      # Core
zcsr_module(thread)    # Thread/sync primitives; no log dependency
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(zcsr_thread PUBLIC Threads::Threads)
endif()
target_link_libraries(zcsr_core PUBLIC zcsr_thread)

# Log implementation: one API header, one backend TU.  The subdirectory is
# deliberately outside the non-recursive `modules/core/*.c` glob so the tier
# choice is explicit and a stale `log.c` cannot be compiled by accident.
set(ZCSR_LOG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules/core/log")
# Canonical list of every compileable log TU.  The source selection below is
# intentionally explicit per tier, and tests/check_log_source_manifest.cmake
# fails if the directory gains or loses a .c file without this list changing.
set(ZCSR_LOG_MANIFEST_NAMES
  log_api_inert.c
  log_api.c
  log_sink.c
  log_format.c
  log_file.c
  log_crash.c
  log_platform.c
  log_backend_sync.c
  log_backend_mutex.c
  log_backend_atomic.c)
if(ZCSR_LOG_MODE_RESOLVED STREQUAL "0")
  set(ZCSR_LOG_SOURCES "${ZCSR_LOG_DIR}/log_api_inert.c")
else()
  if(ZCSR_LOG_MODE_RESOLVED STREQUAL "1")
    set(ZCSR_LOG_BACKEND "${ZCSR_LOG_DIR}/log_backend_sync.c")
  elseif(ZCSR_LOG_MODE_RESOLVED STREQUAL "2")
    set(ZCSR_LOG_BACKEND "${ZCSR_LOG_DIR}/log_backend_mutex.c")
  else()
    set(ZCSR_LOG_BACKEND "${ZCSR_LOG_DIR}/log_backend_atomic.c")
  endif()
  set(ZCSR_LOG_SOURCES
    "${ZCSR_LOG_DIR}/log_api.c"
    "${ZCSR_LOG_DIR}/log_sink.c"
    "${ZCSR_LOG_DIR}/log_format.c"
    "${ZCSR_LOG_DIR}/log_file.c"
    "${ZCSR_LOG_DIR}/log_crash.c"
    "${ZCSR_LOG_DIR}/log_platform.c"
    "${ZCSR_LOG_BACKEND}")
endif()
target_sources(zcsr_core PRIVATE ${ZCSR_LOG_SOURCES})
target_include_directories(zcsr_core PRIVATE "${ZCSR_LOG_DIR}")
target_compile_definitions(zcsr_core PRIVATE
  ZCSR_LOG_MODE=${ZCSR_LOG_MODE_RESOLVED}
  ZCSR_HAS_THREADS=${ZCSR_HAS_THREADS_RESOLVED})
zcsr_module(signal)    # Signal
zcsr_module(hsm)       # HSM
zcsr_module(platform)  # Platform
if(NOT WIN32)
  set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/modules/platform/platform_win32.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()

# --- Classic 2D Game Core extension (zero-coupling, builds on the contracts above) ---
zcsr_module(input)     # input / window / 60FPS timer
zcsr_module(audio)     # WAV audio (signals only)
# ---------------------------------------------------------------------------
# audio platform leaves: audio_win32.c (PlaySound) / audio_posix.c (Cocoa shim
# or no-op backend). The thread and sync primitives live in zcsr/thread.h and
# are owned by audio.c, not by these leaves. The glob collects both; hide the
# non-matching one so MSVC /WX does not reject an empty translation unit.
# ---------------------------------------------------------------------------
if(WIN32)
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/audio/audio_posix.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
else()
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/audio/audio_win32.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()
# zcsr_module(render)  # 已删除：PNG 解码归 modules/image（同样 vendor stb_image），
#                       批渲染归 modules/glrender + modules/sprite。
#                       原 modules/render 全仓零引用（仅 android_main.c 里一个同名局部变量
#                       zcsr_renderer_storage，不是该模块的 API），故整目录移除。
zcsr_module(collision) # AABB collision only
zcsr_module(save)      # binary save/load only

# --- Engine extension (Game-Usable Core): additive, zero-coupling, optional next to the above ---
zcsr_module(color_pipeline) # Replaceable color transfer / LUT algorithm (no GL, no UI)
if(UNIX AND NOT APPLE)
  # color_pipeline.c uses powf(); libm must be a transitive dependency so
  # standalone consumers (e.g. color_pipeline_test) link on Linux too.
  target_link_libraries(zcsr_color_pipeline PUBLIC m)
endif()
zcsr_module(glrender)  # OpenGL 3.3 renderer (vendors glad; coexists w/ software render)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # The 3D baseline shader is one contiguous GLSL source string longer than
    # the ISO C99 4095-byte minimum; GCC 16 raises -Woverlength-strings under
    # -Werror. The shader is compiled by the GL driver, not a C compiler limit.
    target_compile_options(zcsr_glrender PRIVATE -Wno-overlength-strings)
endif()
target_sources(zcsr_glrender PRIVATE ${_zcsr_projection_artifacts})
zcsr_module(audiomix)  # multi-channel WAV mixer (coexists w/ single-stream audio)

# --- audiomix backend leaf sources ----------------------------------------
# Core TU: audiomix.c — platform-neutral mixer state machine, command queue,
# render path and public API. Output backends are one leaf TU each; the
# zcsr_module glob above collects them and each leaf guards its body with its
# own platform/backend macro, keeping an anchor typedef when compiled out, so
# no HEADER_FILE_ONLY override is required here.
#
#   audiomix_win32.c         Windows: WASAPI + waveOut fallback
#   audiomix_android.c       Android: AAudio
#   audiomix_apple.c         macOS: CoreAudio / AudioUnit
#   audiomix_linux_common.c  Linux: worker pacing + /proc/asound/cards poll
#   audiomix_linux_alsa.c    Linux: ALSA
#   audiomix_pipewire.c      Linux: PipeWire
#   audiomix_silent.c        headless / no-real-backend fallback
#   audiomix_device_stub.c   non-Win32 output-device selection stubs
#
# Linux PW / ALSA / silent selection follows the ZCSR_AUDIO_BACKEND_*
# definitions in the Linux backend block further below.
# ---------------------------------------------------------------------------

zcsr_module(inputext)  # mouse + gamepad (additive to keyboard input)
if(WIN32 OR APPLE OR ANDROID)
  # Linux evdev gamepad TU is empty on these targets; MSVC /WX rejects C4206.
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_linux_gamepad.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()

# ---------------------------------------------------------------------------
# inputext platform leaves: exactly one backend TU compiled per target. The
# glob collects all leaves; hide the non-matching ones so MSVC /WX does not
# reject an empty translation unit (the per-TU anchor typedefs are a second
# line of defense). Backend selection for X11/Wayland happens in the Linux
# block below; this block only removes the non-Linux leaves on Linux.
# ---------------------------------------------------------------------------
if(WIN32)
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_android.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_x11.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_null.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
elseif(APPLE)
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_win32.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_android.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_x11.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_null.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
elseif(ANDROID)
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_win32.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_x11.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_null.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
else()
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_win32.c
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/inputext/inputext_android.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()
zcsr_module(linear_env_common) # shared linear env types, matrices, PCF, compose
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_linear_env_common PUBLIC m)
endif()
zcsr_module(linear_env_2d_common) # formulas shared by 2D and 2.5D only
target_link_libraries(zcsr_linear_env_2d_common PUBLIC zcsr_linear_env_common)
zcsr_module(linear_env_2d)
target_link_libraries(zcsr_linear_env_2d PUBLIC zcsr_linear_env_common zcsr_linear_env_2d_common zcsr_camera_2d)
zcsr_module(linear_env_2_5d)
target_link_libraries(zcsr_linear_env_2_5d PUBLIC zcsr_linear_env_common zcsr_linear_env_2d_common zcsr_camera_2_5d)
zcsr_module(linear_env_3d_ortho)
target_link_libraries(zcsr_linear_env_3d_ortho PUBLIC zcsr_linear_env_common)
zcsr_module(linear_env_3d_perspective)
target_link_libraries(zcsr_linear_env_3d_perspective PUBLIC zcsr_linear_env_common)
zcsr_module(linear_space) # external coordinator: one closed env + backend slot, no carrier dependency
target_link_libraries(zcsr_linear_space PUBLIC
  zcsr_linear_env_common
  zcsr_linear_env_2d
  zcsr_linear_env_2_5d
  zcsr_linear_env_3d_ortho
  zcsr_linear_env_3d_perspective
  zcsr_camera_3d_ortho
  zcsr_camera_3d_persp)

zcsr_module(light2d_scene_lighting) # pure scene lighting params (ambient + sun) input to the selected env; no GL calls
if(UNIX AND NOT APPLE)
  # sqrtf in sun normalization/shadow length; MSVC links it via the CRT.
  target_link_libraries(zcsr_light2d_scene_lighting PUBLIC m)
endif()
zcsr_module(light2d)   # Light2D additive lighting (no GL calls; drives glrender via gl_render_light2d_ext.h)
target_link_libraries(zcsr_light2d PUBLIC zcsr_glrender zcsr_light2d_scene_lighting zcsr_camera_2d zcsr_camera_2_5d)
target_include_directories(zcsr_light2d PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glad/include)
zcsr_module(image)
if(ZCSR_LIBWEBP_FOUND)
  target_link_libraries(zcsr_image PUBLIC zcsr_libwebp)
endif()
zcsr_module(assets)   # 开发者自带资源导入（相对路径 -> 纹理/字体/WAV）
target_link_libraries(zcsr_assets PUBLIC zcsr_image zcsr_glrender zcsr_audiomix)     # decode→RGBA32 + offline CPU processing (separated from rendering; vendors stb_image)
zcsr_module(atlas)     # Texture atlas shelf-packing + region table (pure logic, no GL)
zcsr_module(culling)   # Viewport culling: linear + uniform grid (pure logic, no GL)
zcsr_module(instance_sort) # Pipeline-stage instance order sort (4 B key / index, pure CPU)
zcsr_module(space)     # Projection-space bundles + attachment preconditions (pure logic, no GL)
zcsr_module(mesh_presets) # CPU-only preset mesh generation (no GL, no heap)
if(UNIX AND NOT APPLE)
  # mesh_presets.c uses sinf/cosf/sqrtf; libm is a transitive dependency on
  # Linux/Android. MSVC resolves these through the CRT and has no separate libm.
  target_link_libraries(zcsr_mesh_presets PUBLIC m)
endif()
zcsr_module(font)      # TrueType font loader/rasterizer (stb_truetype, no GL dependency)
# glrender calls surface/font/atlas entry points; declare the dependency so
# GNU ld orders them after libzcsr_glrender.a instead of reporting undefined
# references when a consumer links only zcsr_glrender.
target_link_libraries(zcsr_glrender PUBLIC zcsr_platform zcsr_font zcsr_atlas zcsr_color_pipeline)
# glrender_instanced.c calls zcsr_bitmap_set/clear (culling). No culling type
# appears in any public glrender header, so this is an implementation dependency:
# PRIVATE keeps it out of the public link surface while CMake still propagates it
# to final executables as LINK_ONLY, so consumers that list only zcsr_glrender
# still resolve the symbols. tests/glrender_only_consumer pins that behavior.
target_link_libraries(zcsr_glrender PRIVATE zcsr_culling)

# --- glrender instanced layout-tier TU split ---------------------------------
# The COMPACT 36 B entry chain lives in its own TU
# (glrender_instanced_compact.c). The layout tier is a closed compile-time
# choice; the inactive tier TU is hidden as a header-only source so MSVC /WX
# does not compile an empty translation unit, and the tier symbol-absence gate
# (tests/check_tier_symbol_absence.cmake) stays true: a non-COMPACT assembly
# must not define zcsr_gl_draw_instances_compact. The TU keeps its own
# ZCSR_INSTANCE_LAYOUT guard for builds that glob modules/glrender/*.c outside
# this target (e.g. the Android shell).
if(NOT ZCSR_INSTANCE_LAYOUT STREQUAL "compact")
  set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/glrender/glrender_instanced_compact.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_font PUBLIC m)  # stb_truetype uses sqrt/floor/ceil/fmod/pow
endif()
zcsr_module(music)     # Streaming music player (OGG/MP3, depends on audiomix)
# --- Video module: MF primary (Windows MP4/H.264), FFmpeg fallback + WebM/VP9 ---
# zcsr_module(video) globs non-recursive modules/video/*.c. video_ff.c compiles
# on every host; video_mf.c is Windows-only and is hidden as a header-only TU
# off Windows so the glob does not compile an empty translation unit under /WX.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/modules/video/video.c)
  zcsr_module(video)
  if(ZCSR_FFMPEG_FOUND)
    target_link_libraries(zcsr_video PUBLIC zcsr_ffmpeg)
    # video_ff.c gates its real backend on this video-specific macro.
    target_compile_definitions(zcsr_video PRIVATE ZCSR_VIDEO_HAVE_FFMPEG)
  endif()
  if(WIN32)
    # MF source reader + decoder MFTs (MP4/H.264 primary backend).
    target_link_libraries(zcsr_video PUBLIC
      mfplat mfreadwrite mfuuid propsys ole32 uuid)
  else()
    # MF backend TU is Windows-only; hide it on Linux/macOS/Android.
    set_source_files_properties(
      ${CMAKE_CURRENT_SOURCE_DIR}/modules/video/video_mf.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
  endif()
endif()
zcsr_module(ui)        # Generic UI runtime (node/input/focus/apply/preset/draw-list + GL backend)

# --- Paint pipeline package (C2, DEC-PAINT-ROLES) -----------------------------
# Neutral Paint command buffer + GL consumer, independent of the legacy widget
# runtime above. The two sources live under modules/ui per the engine UI scope
# boundary and are picked up by the zcsr_ui glob like the existing GL backend TU;
# they are also compiled into the dedicated zcsr_ui_paint static package so other
# consumers (e.g. the UIM golden target) can link the paint contract directly.
# This block touches only the paint target and its tests; no other module target
# is modified.
# 中立 Paint 命令缓冲 + GL 消费者，独立于上面的旧控件运行时。两个源文件按引擎 UI 边界
# 放在 modules/ui 下，和既有 GL 后端 TU 一样被 zcsr_ui glob 收录；同时单独编进
# zcsr_ui_paint 静态包，供 UIM golden 等其他消费方直接链接 paint 契约。本块只改动
# paint 目标及其测试，不影响其他模块目标。
add_library(zcsr_ui_paint STATIC
    modules/ui/ui_paint.c
    modules/ui/ui_paint_gl.c)
target_link_libraries(zcsr_ui_paint PUBLIC zcsr_contracts zcsr_core)
target_link_libraries(zcsr_ui_paint PRIVATE zcsr_glrender)
set_property(GLOBAL APPEND PROPERTY ZCSR_INSTALL_TARGETS zcsr_ui_paint)
# Strong-typed cameras own their formulas independently. Each camera's forward
# projection has a single source under projection/: the generator emits the CPU
# forward fragment consumed by the matching camera module and the GLSL fragment
# consumed by glrender's 2D / 2.5D programs. The GL carrier no longer computes a
# second projection formula by hand.

zcsr_module(camera_2d) # strong-typed 2D orthographic similarity camera (CAM_2D), pure C
target_sources(zcsr_camera_2d PRIVATE ${_zcsr_projection_artifacts})
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_camera_2d PUBLIC m)
endif()
zcsr_module(camera_2_5d) # strong-typed 2.5D height-shear camera (CAM_2_5D), pure C
target_sources(zcsr_camera_2_5d PRIVATE ${_zcsr_projection_artifacts})
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_camera_2_5d PUBLIC m)
endif()
zcsr_module(camera_3d_ortho) # strong-typed 3D orthographic camera (CAM_3D_ORTHO), pure C
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_camera_3d_ortho PUBLIC m)
endif()
zcsr_module(camera_3d_persp) # strong-typed 3D perspective camera (CAM_3D_PERSP), pure C
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_camera_3d_persp PUBLIC m)
endif()
zcsr_module(scene)        # fixed-capacity entity list for 2.5D/projected-quad scenes + stable order
target_link_libraries(zcsr_scene PUBLIC zcsr_camera_3d_ortho)
zcsr_module(scene_io)     # versioned .uiscene text IO shared by editor/player
target_link_libraries(zcsr_scene_io PUBLIC zcsr_scene)
zcsr_module(scene_render) # scene entities -> ordered rectangle instances
target_link_libraries(zcsr_scene_render PUBLIC zcsr_scene zcsr_glrender zcsr_camera_3d_ortho)
zcsr_module(scene_submit) # unified scene -> path A display / path B Light2D bridge
target_link_libraries(zcsr_scene_submit PUBLIC
  zcsr_scene zcsr_scene_render zcsr_glrender
  zcsr_camera_2_5d zcsr_camera_3d_ortho zcsr_camera_3d_persp zcsr_linear_space)
zcsr_module(sprite)     # Lit sprite renderer (uses G-buffer from light2d)
# Camera types appear in the public sprite header (PUBLIC). glrender is an
# implementation dependency: the source submits through the glrender batch
# queue, atlas rotation and Light2D geo face; the header only forwards
# zcsr_gl_renderer, so glrender stays PRIVATE, mirroring the glrender/culling rule.
target_link_libraries(zcsr_sprite PUBLIC zcsr_camera_2d zcsr_camera_2_5d)
target_link_libraries(zcsr_sprite PRIVATE zcsr_glrender)
zcsr_module(viewport)  # Engine-owned viewport fit + coordinate transform
zcsr_module(file_service) # Unified File Service + VFS/Mount + Win32(file_win32.c) / POSIX(file_posix.c) backends
if(NOT WIN32)
  set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/modules/file_service/file_win32.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
endif()
zcsr_module(resource)      # Resource Manager + Handle + Generation + Cache
# zcsr_module(app_shell) removed: settings is zcsr_ui_page_manager/pages/settings.
# zcsr_module(overlay) removed: debug overlay is zcsr_tools/zcsr_debug_overlay.
# zcsr_module(gamelogic) split: collision + save, each one responsibility.
# Per-backend system libs are added by the implementer when each backend lands, e.g.:
#   glrender: opengl32+gdi32 (Win) / GLX+X11 or EGL+Wayland (Linux) / -framework OpenGL (mac)
#   audiomix: WASAPI (Win) / PipeWire or ALSA (Linux) / AudioToolbox,AudioUnit (mac) / AAudio (Android)
#   inputext: xinput (Win) / X11+XIM or Wayland+xkbcommon + evdev gamepads (Linux)
#             / GameController (mac) / AInputEvent+JNI KeyEvent (Android)
# Phase-0 stubs make no backend calls, so they link with no extra libs.
if(NOT WIN32)
  find_package(Threads REQUIRED)
  target_link_libraries(zcsr_audiomix PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
else()
  target_link_libraries(zcsr_audio PUBLIC winmm)

  target_link_libraries(zcsr_audiomix
    PUBLIC ole32 uuid avrt mmdevapi winmm
  )

  target_link_libraries(zcsr_inputext
    PUBLIC xinput comctl32
  )
endif()
# --- glrender: vendored minimal glad loader compiles on every platform ---------------------
target_sources(zcsr_glrender PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glad/src/glad.c)
target_include_directories(zcsr_glrender PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glad/include)

# music depends on audiomix (stream channels)
target_link_libraries(zcsr_music PUBLIC zcsr_audiomix)
if(ZCSR_FFMPEG_FOUND)
  # AAC (ADTS), AAC-in-MP4 (M4A), Ogg Opus decoders live behind the FFmpeg backend.
  target_link_libraries(zcsr_music PUBLIC zcsr_ffmpeg)
endif()
if(UNIX AND NOT APPLE)
  target_link_libraries(zcsr_music PUBLIC m)  # stb_vorbis uses log/exp/pow/sin/cos
endif()

if(UNIX AND NOT APPLE)
  # Linux: X11/GLX and Wayland/EGL window backends, PipeWire/ALSA audio,
  # evdev gamepads. X11 is the default when both window stacks are present.
  #
  # 依赖全部改成"探测到才启用"：这台机器没有 Wayland/PipeWire 开发包时（默认 Kali
  # X11 桌面、容器、CI），configure 仍然成功，所有库与纯 CPU 测试照常构建，只是
  # 窗口/音频后端不参与链接 —— 引擎本身零依赖，不该被宿主显示栈挡住编译。

  find_package(PkgConfig REQUIRED)

  # ---- 窗口后端探测：X11/GLX 与 Wayland/EGL 各一套，选中的那套才参与编译 ----
  pkg_check_modules(WAYLAND_CLIENT wayland-client)
  pkg_check_modules(XKBCOMMON xkbcommon)
  find_program(WAYLAND_SCANNER wayland-scanner)
  find_file(XDG_SHELL_XML NAMES xdg-shell.xml
      PATHS /usr/share/wayland-protocols/stable/xdg-shell)
  pkg_check_modules(X11 x11)
  # XRandR is optional: it is only used for display refresh reporting and
  # exclusive-fullscreen mode switching.  Window creation, input and GLX do
  # not require its headers, so a missing libxrandr-dev must not disable X11.
  pkg_check_modules(XRANDR xrandr)
  find_package(OpenGL)          # X11/GLX 需要 libGL（GLVND 的 OpenGL::OpenGL）
  pkg_check_modules(WAYLAND_EGL wayland-egl)
  pkg_check_modules(EGL egl)

  set(ZCSR_LINUX_HAS_WAYLAND FALSE)
  if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER AND XDG_SHELL_XML AND XKBCOMMON_FOUND
     AND WAYLAND_EGL_FOUND AND EGL_FOUND AND OpenGL_FOUND)
    set(ZCSR_LINUX_HAS_WAYLAND TRUE)
  endif()
  set(ZCSR_LINUX_HAS_X11 FALSE)
  if(X11_FOUND AND OpenGL_FOUND)
    set(ZCSR_LINUX_HAS_X11 TRUE)
  endif()

  # AUTO：两套都装时优先 X11 —— X11 客户端在纯 X11 会话和 Wayland 桌面的
  # XWayland 里都能跑，覆盖面比 Wayland-only 大。指定 WAYLAND/X11 可强制。
  set(ZCSR_LINUX_WINDOW_BACKEND "auto" CACHE STRING
      "Linux window backend: auto | x11 | wayland | none")
  set_property(CACHE ZCSR_LINUX_WINDOW_BACKEND PROPERTY STRINGS auto x11 wayland none)

  set(ZCSR_LINUX_BACKEND "none")
  if(ZCSR_LINUX_WINDOW_BACKEND STREQUAL "x11")
    if(NOT ZCSR_LINUX_HAS_X11)
      message(FATAL_ERROR "ZCSR_LINUX_WINDOW_BACKEND=x11 但缺 X11/GL 开发包（libx11-dev + libgl1-mesa-dev；XRandR 可选，装 libxrandr-dev 才启用刷新率/独占全屏模式切换）")
    endif()
    set(ZCSR_LINUX_BACKEND "x11")
  elseif(ZCSR_LINUX_WINDOW_BACKEND STREQUAL "wayland")
    if(NOT ZCSR_LINUX_HAS_WAYLAND)
      message(FATAL_ERROR
        "ZCSR_LINUX_WINDOW_BACKEND=wayland requires wayland-client, wayland-scanner, "
        "xdg-shell.xml, xkbcommon, wayland-egl, egl and OpenGL development packages "
        "(WAYLAND_CLIENT_FOUND=${WAYLAND_CLIENT_FOUND} WAYLAND_SCANNER=${WAYLAND_SCANNER} "
        "XDG_SHELL_XML=${XDG_SHELL_XML} XKBCOMMON_FOUND=${XKBCOMMON_FOUND} "
        "WAYLAND_EGL_FOUND=${WAYLAND_EGL_FOUND} EGL_FOUND=${EGL_FOUND} "
        "OpenGL_FOUND=${OpenGL_FOUND})")
    endif()
    set(ZCSR_LINUX_BACKEND "wayland")
  elseif(ZCSR_LINUX_WINDOW_BACKEND STREQUAL "none")
    set(ZCSR_LINUX_BACKEND "none")
  else() # auto
    if(ZCSR_LINUX_HAS_X11)
      set(ZCSR_LINUX_BACKEND "x11")
    elseif(ZCSR_LINUX_HAS_WAYLAND)
      set(ZCSR_LINUX_BACKEND "wayland")
    endif()
  endif()
  message(STATUS "Linux window backend: ${ZCSR_LINUX_BACKEND} (x11=${ZCSR_LINUX_HAS_X11} wayland=${ZCSR_LINUX_HAS_WAYLAND})")

  # Do not compile backends that cannot be selected on this host.  An empty TU
  # is not valid ISO C and -Wpedantic flags it even though the glob includes it.
  if(NOT ZCSR_LINUX_BACKEND STREQUAL "x11")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/modules/platform/platform_x11.c
        PROPERTIES HEADER_FILE_ONLY TRUE)
  endif()
  if(NOT ZCSR_LINUX_BACKEND STREQUAL "wayland")
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/modules/platform/platform_wayland.c
        PROPERTIES HEADER_FILE_ONLY TRUE)
  endif()

  # ==========================================================================
  # [glrender platform-leaf selection] — platform-header split wiring
  # Only the leaf matching the selected Linux backend is compiled into
  # zcsr_glrender; every other glrender platform TU is marked header-only so no
  # guarded empty TU reaches the compiler. Leaf files themselves contain only
  # their own platform code (no cross-platform #if blocks).
  # Boundary marker: keep this block self-contained to ease parallel-branch merge.
  # ==========================================================================
  set(_zcsr_glrender_leaves
      modules/glrender/glrender_platform_wgl.c
      modules/glrender/glrender_platform_egl.c
      modules/glrender/glrender_platform_glx.c
      modules/glrender/glrender_platform_egl_wayland.c
      modules/glrender/glrender_platform_headless.c)
  if(ZCSR_LINUX_BACKEND STREQUAL "x11")
    set(_zcsr_glrender_active_leaf modules/glrender/glrender_platform_glx.c)
  elseif(ZCSR_LINUX_BACKEND STREQUAL "wayland")
    set(_zcsr_glrender_active_leaf modules/glrender/glrender_platform_egl_wayland.c)
  else()
    set(_zcsr_glrender_active_leaf modules/glrender/glrender_platform_headless.c)
  endif()
  foreach(_leaf IN LISTS _zcsr_glrender_leaves)
    if(NOT _leaf STREQUAL _zcsr_glrender_active_leaf)
      set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/${_leaf}
          PROPERTIES HEADER_FILE_ONLY TRUE)
    endif()
  endforeach()

  if(ZCSR_LINUX_BACKEND STREQUAL "x11")
    target_sources(zcsr_platform PRIVATE modules/platform/platform_x11.c)
    target_compile_definitions(zcsr_platform PRIVATE ZCSR_LINUX_BACKEND_X11)
    target_link_libraries(zcsr_platform PUBLIC ${X11_LIBRARIES} m)
    if(XRANDR_FOUND)
      target_compile_definitions(zcsr_platform PRIVATE ZCSR_HAVE_XRANDR)
      target_include_directories(zcsr_platform PRIVATE ${XRANDR_INCLUDE_DIRS})
      target_link_libraries(zcsr_platform PUBLIC ${XRANDR_LIBRARIES})
    endif()

    target_compile_definitions(zcsr_input PRIVATE ZCSR_LINUX_BACKEND_X11)
    target_compile_definitions(zcsr_inputext PRIVATE ZCSR_LINUX_BACKEND_X11)
    target_link_libraries(zcsr_input PUBLIC ${X11_LIBRARIES})
    target_link_libraries(zcsr_inputext PUBLIC ${X11_LIBRARIES})

    target_compile_definitions(zcsr_glrender PRIVATE ZCSR_LINUX_BACKEND_X11)
    target_include_directories(zcsr_glrender PRIVATE ${X11_INCLUDE_DIRS})
    # GLX entry points (glXChooseFBConfig / glXMakeCurrent ...) live in libGL, not libOpenGL
    target_link_libraries(zcsr_glrender PUBLIC ${X11_LIBRARIES} OpenGL::GL OpenGL::OpenGL m)
  elseif(ZCSR_LINUX_BACKEND STREQUAL "wayland")
    if(NOT XKBCOMMON_FOUND)
      message(FATAL_ERROR "Wayland text input requires libxkbcommon-dev (xkbcommon pkg-config not found)")
    endif()
    add_custom_command(
        OUTPUT ${CMAKE_BINARY_DIR}/gen/xdg-shell-client-protocol.h
               ${CMAKE_BINARY_DIR}/gen/xdg-shell-protocol.c
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_BINARY_DIR}/gen
        COMMAND ${WAYLAND_SCANNER} client-header
                ${XDG_SHELL_XML} ${CMAKE_BINARY_DIR}/gen/xdg-shell-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} private-code
                ${XDG_SHELL_XML} ${CMAKE_BINARY_DIR}/gen/xdg-shell-protocol.c
        DEPENDS ${XDG_SHELL_XML}
        VERBATIM)
    target_sources(zcsr_platform PRIVATE
        modules/platform/platform_wayland.c
        ${CMAKE_BINARY_DIR}/gen/xdg-shell-protocol.c)
    target_include_directories(zcsr_platform PRIVATE
        ${CMAKE_BINARY_DIR}/gen
        ${WAYLAND_CLIENT_INCLUDE_DIRS})
    target_compile_definitions(zcsr_platform PRIVATE ZCSR_LINUX_BACKEND_WAYLAND)
    target_link_libraries(zcsr_platform PUBLIC ${WAYLAND_CLIENT_LIBRARIES} m)

    target_compile_definitions(zcsr_input PRIVATE ZCSR_LINUX_BACKEND_WAYLAND)
    target_compile_definitions(zcsr_inputext PRIVATE ZCSR_LINUX_BACKEND_WAYLAND)
    target_include_directories(zcsr_input PRIVATE ${CMAKE_BINARY_DIR}/gen ${WAYLAND_CLIENT_INCLUDE_DIRS})
    target_include_directories(zcsr_inputext PRIVATE
        ${CMAKE_BINARY_DIR}/gen
        ${WAYLAND_CLIENT_INCLUDE_DIRS}
        ${XKBCOMMON_INCLUDE_DIRS})
    target_link_libraries(zcsr_input PUBLIC ${WAYLAND_CLIENT_LIBRARIES})
    target_link_libraries(zcsr_inputext PUBLIC
        ${WAYLAND_CLIENT_LIBRARIES}
        ${XKBCOMMON_LIBRARIES})

    target_compile_definitions(zcsr_glrender PRIVATE ZCSR_LINUX_BACKEND_WAYLAND)
    target_include_directories(zcsr_glrender PRIVATE
        ${CMAKE_BINARY_DIR}/gen
        ${WAYLAND_CLIENT_INCLUDE_DIRS}
        ${WAYLAND_EGL_INCLUDE_DIRS}
        ${EGL_INCLUDE_DIRS})
    target_link_libraries(zcsr_glrender PUBLIC
        ${WAYLAND_CLIENT_LIBRARIES}
        ${WAYLAND_EGL_LIBRARIES}
        ${EGL_LIBRARIES}
        OpenGL::OpenGL
        ${CMAKE_DL_LIBS}
        m)
  else()
    # Headless: no window backend. glrender is globbed into the build anyway
    # (CPU tests and UI runtime tests link it); its platform entry points come
    # from glrender_platform_headless.c, and libGL supplies the GL 1.1 symbols.
    if(OpenGL_FOUND)
      target_link_libraries(zcsr_glrender PUBLIC OpenGL::GL OpenGL::OpenGL m)
    endif()
    message(STATUS "Linux: 无窗口后端（headless）—— 库与纯 CPU 测试仍可构建")
  endif()

  # ---- Linux audio backend selection ----
  # Availability only. This never selects Intel/AMD GPU behavior and never
  # requires the application to call anything: auto uses PipeWire when present,
  # otherwise ALSA when present, otherwise the explicit silent contract.
  set(ZCSR_AUDIO_BACKEND "auto" CACHE STRING "Linux audiomix backend: auto|pipewire|alsa|none")
  set_property(CACHE ZCSR_AUDIO_BACKEND PROPERTY STRINGS auto pipewire alsa none)
  pkg_check_modules(PIPEWIRE IMPORTED_TARGET libpipewire-0.3)
  pkg_check_modules(SPA IMPORTED_TARGET libspa-0.2)
  find_package(ALSA QUIET)
  set(ZCSR_CAN_PIPEWIRE FALSE)
  if(PIPEWIRE_FOUND AND SPA_FOUND)
    set(ZCSR_CAN_PIPEWIRE TRUE)
  endif()
  if(ZCSR_AUDIO_BACKEND STREQUAL "pipewire" AND NOT ZCSR_CAN_PIPEWIRE)
    message(FATAL_ERROR "ZCSR_AUDIO_BACKEND=pipewire 但缺 libpipewire-0.3 / libspa-0.2")
  endif()
  if(ZCSR_AUDIO_BACKEND STREQUAL "alsa" AND NOT ALSA_FOUND)
    message(FATAL_ERROR "ZCSR_AUDIO_BACKEND=alsa 但找不到 ALSA 开发包")
  endif()

  if(ZCSR_CAN_PIPEWIRE AND (ZCSR_AUDIO_BACKEND STREQUAL "auto" OR
                            ZCSR_AUDIO_BACKEND STREQUAL "pipewire"))
    target_compile_definitions(zcsr_audiomix PRIVATE ZCSR_AUDIO_BACKEND_PIPEWIRE)
    target_include_directories(zcsr_audiomix PRIVATE
        ${PIPEWIRE_INCLUDE_DIRS}
        ${SPA_INCLUDE_DIRS})
    # pkg-config's -L is not emitted by the imported target on all CMake
    # generators. Resolve the actual soname link path from the pkg-config
    # library directory first; fall back to the imported target for a system
    # install where the linker search path is already complete.
    if(PIPEWIRE_LIBRARY_DIRS)
      list(GET PIPEWIRE_LIBRARY_DIRS 0 ZCSR_PIPEWIRE_LIBDIR)
    else()
      set(ZCSR_PIPEWIRE_LIBDIR "")
    endif()
    set(ZCSR_PIPEWIRE_LIBRARY "${ZCSR_PIPEWIRE_LIBDIR}/libpipewire-0.3.so")
    if(NOT EXISTS "${ZCSR_PIPEWIRE_LIBRARY}")
      find_library(ZCSR_PIPEWIRE_LIBRARY
          NAMES pipewire-0.3
          PATHS ${PIPEWIRE_LIBRARY_DIRS}
          NO_DEFAULT_PATH)
    endif()
    message(STATUS "PipeWire link path: ${ZCSR_PIPEWIRE_LIBRARY}")
    if(ZCSR_PIPEWIRE_LIBRARY AND EXISTS "${ZCSR_PIPEWIRE_LIBRARY}")
      target_link_libraries(zcsr_audiomix PUBLIC "${ZCSR_PIPEWIRE_LIBRARY}")
    else()
      target_link_libraries(zcsr_audiomix PUBLIC PkgConfig::PIPEWIRE)
    endif()
    target_link_libraries(zcsr_audiomix PUBLIC PkgConfig::SPA)
    message(STATUS "Linux: audio backend = PipeWire")
  elseif(ALSA_FOUND AND (ZCSR_AUDIO_BACKEND STREQUAL "auto" OR
                         ZCSR_AUDIO_BACKEND STREQUAL "alsa"))
    # Old laptops often have no PipeWire session. ALSA is the dependency-free
    # output path that always exists on a Debian/Kali install.
    target_compile_definitions(zcsr_audiomix PRIVATE ZCSR_AUDIO_BACKEND_ALSA)
    target_include_directories(zcsr_audiomix PRIVATE ${ALSA_INCLUDE_DIRS})
    if(TARGET ALSA::ALSA)
      target_link_libraries(zcsr_audiomix PUBLIC ALSA::ALSA)
    else()
      target_link_libraries(zcsr_audiomix PUBLIC ${ALSA_LIBRARIES})
    endif()
    message(STATUS "Linux: audio backend = ALSA (${ALSA_LIBRARIES})")
  else()
    message(STATUS "Linux: audio backend = silent (PipeWire/ALSA unavailable or disabled)")
  endif()

elseif(WIN32)
  # ==========================================================================
  # [glrender platform-leaf selection] — Windows compiles only the WGL leaf.
  # The EGL / GLX / Wayland / headless TUs are marked header-only so they never
  # reach the Windows compiler. Boundary marker: keep this block self-contained.
  # ==========================================================================
  set_source_files_properties(
      modules/glrender/glrender_platform_egl.c
      modules/glrender/glrender_platform_glx.c
      modules/glrender/glrender_platform_egl_wayland.c
      modules/glrender/glrender_platform_headless.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
  # GL 1.1 entry points (textures, glDrawArrays, ...) live in opengl32; the WGL/DC calls
  # (ChoosePixelFormat / SetPixelFormat / SwapBuffers / GetDC / ReleaseDC) live in gdi32. The
  # GL 2.0+ entry points are resolved at run time by glad via wglGetProcAddress.
  target_link_libraries(zcsr_glrender PUBLIC opengl32 gdi32)
endif()

if(APPLE)
  # ==========================================================================
  # [glrender platform-leaf selection] — macOS compiles only glrender_cocoa.m.
  # The WGL / EGL / GLX / Wayland / headless C leaves are marked header-only.
  # Boundary marker: keep this block self-contained.
  # ==========================================================================
  set_source_files_properties(
      modules/glrender/glrender_platform_wgl.c
      modules/glrender/glrender_platform_egl.c
      modules/glrender/glrender_platform_glx.c
      modules/glrender/glrender_platform_egl_wayland.c
      modules/glrender/glrender_platform_headless.c
      PROPERTIES HEADER_FILE_ONLY TRUE)
  # Cocoa backends (NSWindow / NSOpenGL / NSEvent / NSSound). overlay and
  # render are no longer module targets, so linking them here would make
  # macOS configure fail before compilation.
  find_library(COCOA_FRAMEWORK Cocoa)
  if(NOT COCOA_FRAMEWORK)
    message(FATAL_ERROR "Cocoa framework not found — required for the macOS backends.")
  endif()
  foreach(m platform input audio inputext)
    target_link_libraries(zcsr_${m} PUBLIC ${COCOA_FRAMEWORK})
  endforeach()
  find_library(ZCSR_GAMECONTROLLER_FRAMEWORK GameController)
  if(NOT ZCSR_GAMECONTROLLER_FRAMEWORK)
    message(FATAL_ERROR "GameController framework not found — required for macOS inputext.")
  endif()
  target_link_libraries(zcsr_inputext PUBLIC ${ZCSR_GAMECONTROLLER_FRAMEWORK})
  # glrender's NSOpenGL backend (glrender_cocoa.m) needs Cocoa plus the OpenGL framework.
  find_library(OPENGL_FRAMEWORK OpenGL)
  if(NOT OPENGL_FRAMEWORK)
    message(FATAL_ERROR "OpenGL framework not found — required for the macOS glrender backend.")
  endif()
  target_link_libraries(zcsr_glrender PUBLIC ${COCOA_FRAMEWORK} ${OPENGL_FRAMEWORK})

  # B1: macOS AudioUnit backend for audiomix.
  find_library(ZCSR_COREAUDIO_FRAMEWORK CoreAudio)
  find_library(ZCSR_AUDIOTOOLBOX_FRAMEWORK AudioToolbox)
  find_library(ZCSR_AUDIOUNIT_FRAMEWORK AudioUnit)
  if(NOT ZCSR_COREAUDIO_FRAMEWORK OR NOT ZCSR_AUDIOTOOLBOX_FRAMEWORK OR NOT ZCSR_AUDIOUNIT_FRAMEWORK)
    message(FATAL_ERROR "CoreAudio/AudioToolbox/AudioUnit frameworks not found — required for the macOS audiomix backend.")
  endif()
  target_link_libraries(zcsr_audiomix PUBLIC
    "${ZCSR_COREAUDIO_FRAMEWORK}"
    "${ZCSR_AUDIOTOOLBOX_FRAMEWORK}"
    "${ZCSR_AUDIOUNIT_FRAMEWORK}"
  )
endif()

# --- Zero-coupling guard: fail if a module includes another module ---
add_custom_target(check_coupling
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_cross_includes.sh
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  COMMENT "Verifying no cross-module includes")

# --- Install / export package -------------------------------------------------
# A consumer must be able to `find_package(zcsr CONFIG REQUIRED)` and link
# `zcsr::zcsr_scene`, `zcsr::zcsr_platform`, ... without sibling source paths.
get_property(ZCSR_ALL_MODULES GLOBAL PROPERTY ZCSR_INSTALL_TARGETS)
install(TARGETS zcsr_contracts ${ZCSR_ALL_MODULES}
  EXPORT zcsrTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT zcsrTargets
  FILE zcsrTargets.cmake
  NAMESPACE zcsr::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zcsr)
configure_package_config_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/zcsrConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/zcsrConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zcsr)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/zcsrConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/zcsrConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/zcsrConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/zcsr)

# --- Repository-native contract tests ---
# Only when this repository is the top-level project. When it is consumed via
# add_subdirectory (for example by game_test), the consumer owns its test target
# names and must not collide with the engine's own CTest entries.
if(ZCSR_BUILD_TESTS AND BUILD_TESTING AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_subdirectory(tests)
endif()

# --- Repeatable CPU-stage benchmark (opt-in; NOT a CTest entry) -------------
# Independent target, deliberately outside the default CTest path so ordinary
# configure/build/CTest runs are not slowed down. Configure with
# -DZCSR_BUILD_BENCHMARKS=ON and run the produced binary directly. The benchmark
# measures pre-submission CPU stages only (instance key sort, linear viewport
# cull); it never creates a GL context, and the GPU/draw segment is reported
# as skipped by design rather than measured on borrowed hardware.
option(ZCSR_BUILD_BENCHMARKS "Build the repeatable CPU-stage benchmark target" OFF)
if(ZCSR_BUILD_BENCHMARKS)
  find_package(Git QUIET)
  if(NOT GIT_EXECUTABLE)
    find_program(GIT_EXECUTABLE NAMES git git.exe)
  endif()
  set(_zcsr_bench_commit "unknown")
  if(GIT_EXECUTABLE)
    execute_process(
      COMMAND ${GIT_EXECUTABLE} rev-parse HEAD
      WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
      OUTPUT_VARIABLE _zcsr_bench_commit
      ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  endif()
  add_executable(zcsr_benchmark tools/benchmark/bench_cpu_stages.c)
  set_target_properties(zcsr_benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/benchmark")
  target_link_libraries(zcsr_benchmark PRIVATE zcsr_culling zcsr_core zcsr_contracts)
  if(UNIX AND NOT APPLE)
    target_link_libraries(zcsr_benchmark PRIVATE m) # sqrt in the stats pass
  endif()
  target_compile_definitions(zcsr_benchmark PRIVATE
    ZCSR_BENCH_COMMIT="${_zcsr_bench_commit}"
    ZCSR_BENCH_SYSTEM="${CMAKE_SYSTEM_NAME}"
    ZCSR_BENCH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
    ZCSR_BENCH_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
    ZCSR_BENCH_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}")

  if(NOT ANDROID)
    add_executable(zcsr_benchmark_gpu tools/benchmark/bench_gpu_stages.c)
    set_target_properties(zcsr_benchmark_gpu PROPERTIES
      RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/benchmark")
    target_link_libraries(zcsr_benchmark_gpu PRIVATE
      zcsr_glrender zcsr_platform zcsr_core zcsr_contracts)
    target_compile_definitions(zcsr_benchmark_gpu PRIVATE
      ZCSR_BENCH_COMMIT="${_zcsr_bench_commit}"
      ZCSR_BENCH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
      ZCSR_BENCH_COMPILER_ID="${CMAKE_C_COMPILER_ID}"
      ZCSR_BENCH_COMPILER_VERSION="${CMAKE_C_COMPILER_VERSION}")
    if(UNIX AND NOT APPLE)
      target_link_libraries(zcsr_benchmark_gpu PRIVATE m)
    endif()
  endif()
endif()
