cmake_minimum_required(VERSION 3.21)

# Hard guard: this standalone Android project must not write its build tree
# into the repository. The root CMakeLists.txt guard does not cover `-S android`.
# Run before project() so an in-tree configure fails before compiler probing.
# 中文对照：硬门禁——独立 Android 工程不得把构建树写入仓库；根 CMakeLists.txt 的 guard
# 不覆盖 `-S android`。在 project() 之前运行，使树内配置在编译器探测前失败。
if(CMAKE_BINARY_DIR)
    get_filename_component(_zcsr_android_repo_root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
    file(TO_CMAKE_PATH "${_zcsr_android_repo_root}" _zcsr_android_repo_root)
    file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" _zcsr_android_bin)
    if(WIN32)
        string(TOLOWER "${_zcsr_android_repo_root}" _zcsr_android_repo_root)
        string(TOLOWER "${_zcsr_android_bin}" _zcsr_android_bin)
    endif()
    string(FIND "${_zcsr_android_bin}" "${_zcsr_android_repo_root}/" _zcsr_android_in_tree)
    if(_zcsr_android_bin STREQUAL _zcsr_android_repo_root OR _zcsr_android_in_tree EQUAL 0)
        message(FATAL_ERROR
            "Android build tree must live outside the repository. "
            "Use -B <out-of-tree>/android-arm64; see android/README.md.")
    endif()
endif()

project(zcsr_phase0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "T2 only supports ABI arm64-v8a; got: ${ANDROID_ABI}")
endif()

# zcsr repo root: android/ -> ..
# zcsr 仓库根：android/ 的上一级目录。
set(ZCSR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

if(DEFINED CMAKE_ANDROID_NDK AND NOT CMAKE_ANDROID_NDK STREQUAL "")
    set(ZCSR_NDK_ROOT "${CMAKE_ANDROID_NDK}")
elseif(DEFINED ENV{ANDROID_NDK_HOME} AND NOT "$ENV{ANDROID_NDK_HOME}" STREQUAL "")
    set(ZCSR_NDK_ROOT "$ENV{ANDROID_NDK_HOME}")
else()
    message(FATAL_ERROR "Cannot determine NDK root. Set ANDROID_NDK_HOME.")
endif()

set(NATIVE_APP_GLUE_DIR "${ZCSR_NDK_ROOT}/sources/android/native_app_glue")

if(NOT EXISTS "${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c")
    message(FATAL_ERROR "native_app_glue source not found: ${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c")
endif()
if(NOT EXISTS "${NATIVE_APP_GLUE_DIR}/android_native_app_glue.h")
    message(FATAL_ERROR "native_app_glue header not found: ${NATIVE_APP_GLUE_DIR}/android_native_app_glue.h")
endif()

file(GLOB_RECURSE ZCSR_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${ZCSR_ROOT}/modules/*.c"
    "${ZCSR_ROOT}/modules/*/*.c"
    "${ZCSR_ROOT}/third_party/glad/src/glad.c"
)
list(FILTER ZCSR_ENGINE_SOURCES EXCLUDE REGEX
    "/(platform_win32|platform_x11|platform_wayland|glrender_platform_glx|glrender_platform_wgl|glrender_platform_egl_wayland|glrender_platform_headless|audiomix_pipewire|inputext_wayland)\\.c$")

list(FILTER ZCSR_ENGINE_SOURCES EXCLUDE REGEX "/modules/core/log/")

# The logging implementation is one tier-selected subdirectory. A recursive
# engine glob must not pick up every backend; this explicit list mirrors the
# main build and selects the portable synchronous tier for the Android shell.
set(ZCSR_LOG_DIR "${ZCSR_ROOT}/modules/core/log")
set(ZCSR_LOG_SOURCES
    "${ZCSR_LOG_DIR}/log_api.c"
    "${ZCSR_LOG_DIR}/log_sink.c"
    "${ZCSR_LOG_DIR}/log_format.c"
    "${ZCSR_LOG_DIR}/log_file.c"
    "${ZCSR_LOG_DIR}/log_crash.c"
    "${ZCSR_LOG_DIR}/log_platform.c"
    "${ZCSR_LOG_DIR}/log_backend_sync.c"
)

add_library(zcsr_phase0 SHARED
    "${CMAKE_CURRENT_SOURCE_DIR}/android_main.c"
    ${ZCSR_ENGINE_SOURCES}
    ${ZCSR_LOG_SOURCES}
    "${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c"
)

target_compile_definitions(zcsr_phase0 PRIVATE
    ZCSR_LOG_MODE=1
    ZCSR_HAS_ATOMICS=1
)

target_include_directories(zcsr_phase0 PRIVATE
    "${ZCSR_ROOT}/include"
    "${ZCSR_ROOT}/third_party/glad/include"
    "${NATIVE_APP_GLUE_DIR}"
)

target_link_libraries(zcsr_phase0 PRIVATE
    android
    log
    EGL
    GLESv3
    dl
    m
)

set_target_properties(zcsr_phase0 PROPERTIES
    OUTPUT_NAME "zcsr_phase0"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
