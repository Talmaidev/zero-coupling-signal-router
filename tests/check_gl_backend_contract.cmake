# Static/source checks for docs/GL_BACKEND_CONTRACT.md.
#
# Run with: cmake -DREPO_ROOT=<repo> -P tests/check_gl_backend_contract.cmake
#
# These checks cover the parts of matrix rows 1-61 that are verifiable without
# a real GL 3.3 / GLES 3.1 device: public-header declarations and ordering,
# resolver ABI, absence of a global GL function table and of flush entry points,
# sync typedef signatures, platform leaf resolver/fallback shapes, and the
# presence of target-state internal fields used by the behavioral test target.
# Real-GPU behaviour and non-Windows platform execution remain unverified.

if(NOT DEFINED REPO_ROOT)
    message(FATAL_ERROR "REPO_ROOT is required (pass -DREPO_ROOT=${PROJECT_SOURCE_DIR})")
endif()

set(_glrender_dir "${REPO_ROOT}/modules/glrender")
set(_public_gl "${REPO_ROOT}/include/zcsr/gl_render.h")
set(_gl_abi "${_glrender_dir}/glrender_gl.h")
set(_internal_h "${_glrender_dir}/glrender_internal.h")

foreach(_f IN ITEMS "${_public_gl}" "${_gl_abi}" "${_internal_h}")
    if(NOT EXISTS "${_f}")
        message(FATAL_ERROR "gl backend contract static check: missing ${_f}")
    endif()
endforeach()

function(_strip_c text out_var)
    # Remove block comments first, then line comments. CMake regex `.` spans
    # newlines for these file sizes; this is a coarse source scanner, not a
    # C parser.
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" "" _s "${text}")
    string(REGEX REPLACE "//[^\n]*" "" _s "${_s}")
    set(${out_var} "${_s}" PARENT_SCOPE)
endfunction()

function(_normalize_ws text out_var)
    string(REGEX REPLACE "[ \t\r\n]+" "" _s "${text}")
    set(${out_var} "${_s}" PARENT_SCOPE)
endfunction()

# Functions rather than macros: macro arguments are substituted textually and
# re-parsed, so source text containing a C escape such as '\0' would trigger
# CMake's "Invalid character escape '\0'" parser error. Function arguments are
# values and are not re-parsed.
function(_require_substr content needle label)
    string(FIND "${content}" "${needle}" _pos)
    if(_pos EQUAL -1)
        message(FATAL_ERROR
            "gl backend contract static check FAILED [${label}]: missing '${needle}'")
    endif()
endfunction()

function(_forbid_substr content needle label)
    string(FIND "${content}" "${needle}" _pos)
    if(NOT _pos EQUAL -1)
        message(FATAL_ERROR
            "gl backend contract static check FAILED [${label}]: forbidden '${needle}' present")
    endif()
endfunction()

function(_require_any_substr content label)
    foreach(_needle IN LISTS ARGN)
        string(FIND "${content}" "${_needle}" _pos)
        if(NOT _pos EQUAL -1)
            return()
        endif()
    endforeach()
    list(JOIN ARGN " | " _needles)
    message(FATAL_ERROR
        "gl backend contract static check FAILED [${label}]: none of '${_needles}' present")
endfunction()

# ---------------------------------------------------------------------------
# Public header: predicate placement, bytes_required, no fault switch
# ---------------------------------------------------------------------------
file(READ "${_public_gl}" _pub_raw)
_strip_c("${_pub_raw}" _pub_stripped)
_normalize_ws("${_pub_stripped}" _pub_norm)

string(FIND "${_pub_stripped}" "zcsr_gl_destroy" _destroy_pos)
string(FIND "${_pub_stripped}" "zcsr_gl_renderer_failed" _failed_pos)
if(_destroy_pos EQUAL -1)
    message(FATAL_ERROR "gl backend contract static check FAILED [56]: zcsr_gl_destroy missing in public header")
endif()
if(_failed_pos EQUAL -1)
    message(FATAL_ERROR "gl backend contract static check FAILED [56]: zcsr_gl_renderer_failed missing in public header")
endif()
if(NOT _failed_pos GREATER _destroy_pos)
    message(FATAL_ERROR "gl backend contract static check FAILED [56]: zcsr_gl_renderer_failed must be declared after zcsr_gl_destroy")
endif()
_require_substr("${_pub_norm}" "boolzcsr_gl_renderer_failed(constzcsr_gl_renderer*" "56 predicate signature")
_require_substr("${_pub_norm}" "size_tzcsr_gl_renderer_bytes_required(void)" "58 bytes_required declaration")
_require_substr("${_pub_norm}" "ZCSR_GL_RENDERER_BYTES" "58 renderer bytes macro")
_require_substr("${_pub_norm}" "zcsr_gl_set_instance_orphan" "61 orphan setter declaration")
_require_substr("${_pub_norm}" "zcsr_gl_instance_plain" "60 plain public record")

string(TOLOWER "${_pub_norm}" _pub_lower)
_forbid_substr("${_pub_lower}" "zcsr_gl_test_" "no public test/fault entry point")
_forbid_substr("${_pub_lower}" "fault_inject" "no public fault injector")
_forbid_substr("${_pub_lower}" "set_fault" "no public fault setter")

# ---------------------------------------------------------------------------
# Resolver / entry-point ABI
# ---------------------------------------------------------------------------
file(READ "${_gl_abi}" _abi_raw)
_strip_c("${_abi_raw}" _abi_stripped)
_normalize_ws("${_abi_stripped}" _abi_norm)

_require_substr("${_abi_norm}" "typedefvoid(GLAPIENTRY*zcsr_gl_proc)(void);" "4 resolver proc typedef")
_require_substr("${_abi_norm}" "zcsr_gl_proczcsr_gl_resolve(constchar*name);" "4 resolver function")
_require_substr("${_abi_norm}" "typedefvoid*(GLAPIENTRY*zcsr_pfn_map_buffer_range)(GLenum,GLintptr,GLsizeiptr,GLbitfield);" "5 map range signature")
_require_substr("${_abi_norm}" "typedefvoid(GLAPIENTRY*zcsr_pfn_buffer_storage)(GLenum,GLsizeiptr,constvoid*,GLbitfield);" "5 buffer storage signature")
_require_substr("${_abi_norm}" "typedefGLboolean(GLAPIENTRY*zcsr_pfn_unmap_buffer)(GLenum);" "5 unmap signature")
_require_substr("${_abi_norm}" "typedefvoid(GLAPIENTRY*zcsr_pfn_vertex_attrib_i_pointer)(GLuint,GLint,GLenum,GLsizei,constvoid*);" "5 vertex attrib I pointer signature")
_require_substr("${_abi_norm}" "typedefvoid(GLAPIENTRY*zcsr_pfn_uniform_matrix4fv)(GLint,GLsizei,GLboolean,constGLfloat*);" "5 uniform matrix4fv signature")
_require_substr("${_abi_norm}" "typedefGLsync(GLAPIENTRY*zcsr_pfn_fence_sync)(GLenum,GLbitfield);" "5 fence sync signature")
_require_substr("${_abi_norm}" "typedefGLenum(GLAPIENTRY*zcsr_pfn_client_wait_sync)(GLsync,GLbitfield,GLuint64);" "5 client wait sync signature")
_require_substr("${_abi_norm}" "typedefvoid(GLAPIENTRY*zcsr_pfn_delete_sync)(GLsync);" "5 delete sync signature")
_forbid_substr("${_abi_norm}" "zcsr_gl_load_proc" "4 no load_proc byte bridge")
_forbid_substr("${_abi_norm}" "zcsr_pfn_flush" "no flush slot")
_forbid_substr("${_abi_norm}" "flush_mapped" "no flush entry")

# ---------------------------------------------------------------------------
# Target-state internal fields required by behavioral tests (rows 4-6, 11-16,
# 46-50, 55, 60, 61) — static presence check only, semantics live in tests.
# ---------------------------------------------------------------------------
file(READ "${_internal_h}" _int_raw)
_strip_c("${_int_raw}" _int_stripped)
_normalize_ws("${_int_stripped}" _int_norm)

foreach(_field IN ITEMS
        render_failed
        inst_persist_ready
        inst_skip_upload
        inst_diag_drew
        inst_persist_map
        inst_vbo
        inst_slot_fence
        inst_slot
        inst_frame_off
        inst_wraps
        plain_vbo
        plain_slot
        plain_frame_off
        inst_orphan
        st_vp_valid
        st_program_valid
        st_uview_valid
        st_vao_valid
        st_tex0_valid
        st_tex1_valid
        ZCSR_GL_MAX_INSTANCE_STRIDE
        ZCSR_GL_MAX_INSTANCES
        ZCSR_GL_INSTANCE_SLOTS
        ZCSR_INST_PERSISTENT_SLOTS)
    _require_substr("${_int_norm}" "${_field}" "target-state field/macro ${_field}")
endforeach()

# ---------------------------------------------------------------------------
# No global GL function table, no resolver byte copy, no flush entry points in
# the production glrender module.
# ---------------------------------------------------------------------------
file(GLOB _gl_sources
    "${_glrender_dir}/*.c"
    "${_glrender_dir}/*.h"
    "${_glrender_dir}/*.m")

foreach(_src IN LISTS _gl_sources)
    get_filename_component(_name "${_src}" NAME)
    file(READ "${_src}" _raw)
    _strip_c("${_raw}" _stripped)
    _normalize_ws("${_stripped}" _norm)

    _forbid_substr("${_norm}" "glFlushMappedBufferRange" "no flush entry (${_name})")
    _forbid_substr("${_norm}" "zcsr_pfn_flush" "no flush slot (${_name})")
    _forbid_substr("${_norm}" "flush_mapped" "no flush slot (${_name})")
    _forbid_substr("${_norm}" "zcsr_gl_proc_address" "resolver renamed to zcsr_gl_resolve (${_name})")
    _forbid_substr("${_norm}" "zcsr_gl_load_proc" "no load_proc bridge (${_name})")
    _forbid_substr("${_norm}" "memcpy(&u.proc" "no proc memcpy bridge (${_name})")

    # A global/static array of zcsr_gl_proc would be a second entry-point table.
    if(_norm MATCHES "staticzcsr_gl_proc[a-zA-Z_][a-zA-Z0-9_]*\\[")
        message(FATAL_ERROR
            "gl backend contract static check FAILED [4/no-table]: static zcsr_gl_proc[] table in ${_name}")
    endif()
    if(_norm MATCHES "(^|;|})zcsr_gl_proc[a-zA-Z_][a-zA-Z0-9_]*\\[")
        message(FATAL_ERROR
            "gl backend contract static check FAILED [4/no-table]: global zcsr_gl_proc[] table in ${_name}")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Platform leaves: resolver fallbacks and non-shared context tokens.
# ---------------------------------------------------------------------------
function(_read_norm path out_var)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "gl backend contract static check: missing leaf ${path}")
    endif()
    file(READ "${path}" _r)
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" "" _r "${_r}")
    string(REGEX REPLACE "//[^\n]*" "" _r "${_r}")
    string(REGEX REPLACE "[ \t\r\n]+" "" _r "${_r}")
    set(${out_var} "${_r}" PARENT_SCOPE)
endfunction()

_read_norm("${_glrender_dir}/glrender_platform_wgl.c" _wgl)
_require_substr("${_wgl}" "zcsr_gl_proczcsr_gl_resolve(constchar*name)" "6 WGL resolver")
_require_substr("${_wgl}" "wglGetProcAddress" "6 WGL proxy lookup")
_require_substr("${_wgl}" "opengl32.dll" "6 WGL client-library fallback")
_require_substr("${_wgl}" "GetProcAddress" "6 WGL GetProcAddress fallback")
_require_substr("${_wgl}" "create33(hdc,NULL," "5.6 WGL non-shared context (hShareContext NULL)")
_require_substr("${_wgl}" "wglMakeCurrent(NULL,NULL);wglDeleteContext(ctx)" "8.8 WGL destroy order")

_read_norm("${_glrender_dir}/glrender_platform_glx.c" _glx)
_require_substr("${_glx}" "zcsr_gl_proczcsr_gl_resolve(constchar*name)" "6 GLX resolver")
_require_substr("${_glx}" "glXGetProcAddressARB" "6 GLX resolver entry")
_require_substr("${_glx}" ",NULL,True,ctx_attrs)" "5.6 GLX non-shared context (shareList NULL)")

_read_norm("${_glrender_dir}/glrender_platform_egl.c" _egl)
_require_substr("${_egl}" "zcsr_gl_proczcsr_gl_resolve(constchar*name)" "6 EGL resolver")
_require_substr("${_egl}" "eglGetProcAddress" "6 EGL resolver entry")
_require_substr("${_egl}" "EGL_KHR_get_all_proc_addresses" "6 EGL<1.5 fallback condition")
_require_substr("${_egl}" "dlsym(lib,name)" "6 EGL client-library fallback")
_require_substr("${_egl}" "eglCreateContext(disp,config,EGL_NO_CONTEXT" "5.6 EGL non-shared context")

_read_norm("${_glrender_dir}/glrender_platform_egl_wayland.c" _egl_wl)
_require_substr("${_egl_wl}" "zcsr_gl_proczcsr_gl_resolve(constchar*name)" "6 EGL-Wayland resolver")
_require_substr("${_egl_wl}" "eglCreateContext(disp,config,EGL_NO_CONTEXT" "5.6 EGL-Wayland non-shared context")

if(EXISTS "${_glrender_dir}/glrender_cocoa.m")
    _read_norm("${_glrender_dir}/glrender_cocoa.m" _cocoa)
    _require_substr("${_cocoa}" "shareContext:nil" "5.6 Cocoa non-shared context")
endif()

if(NOT EXISTS "${_glrender_dir}/glrender_platform_headless.c")
    message(FATAL_ERROR "gl backend contract static check: missing headless leaf")
endif()

# ---------------------------------------------------------------------------
# Teardown / creation-phase marker checks in production source (source-level
# only; runtime behavior is covered by test_gl_backend_contract.c under fake
# leaf, and rows needing real GL remain unverified).
# ---------------------------------------------------------------------------
set(_any_drain false)
set(_any_finish false)
foreach(_src IN LISTS _gl_sources)
    file(READ "${_src}" _raw2)
    _strip_c("${_raw2}" _s2)
    if(_s2 MATCHES "zcsr_gl_drain_errors")
        set(_any_drain true)
    endif()
    if(_s2 MATCHES "glFinish")
        set(_any_finish true)
    endif()
endforeach()
if(NOT _any_drain)
    message(FATAL_ERROR "gl backend contract static check FAILED [39-45,59]: no zcsr_gl_drain_errors in glrender sources")
endif()
if(NOT _any_finish)
    message(FATAL_ERROR "gl backend contract static check FAILED [52/59]: no glFinish teardown barrier in glrender sources")
endif()

# ---------------------------------------------------------------------------
# Deployment-contract checks (section 2.1, section 10, section 11 rows
# 34-38/41/45/58): written baselines, per-platform actual-context validation,
# failure classification and resource-reclamation tokens.
# These are static source checks only. Real-context/driver behavior remains a
# device test concern.
# ---------------------------------------------------------------------------

# ---- Android 13+ baseline and GLES feature declaration --------------------
set(_manifest "${REPO_ROOT}/android/AndroidManifest.xml")
if(NOT EXISTS "${_manifest}")
    message(FATAL_ERROR "gl backend contract static check: missing ${_manifest}")
endif()
file(READ "${_manifest}" _manifest_raw)
_strip_c("${_manifest_raw}" _manifest_s)
_normalize_ws("${_manifest_s}" _manifest_norm)
_require_substr("${_manifest_norm}" "android:minSdkVersion=\"33\"" "10.1 Android minSdkVersion=33")
_require_substr("${_manifest_norm}" "android:targetSdkVersion=" "10.1 Android targetSdkVersion present")
_require_substr("${_manifest_norm}" "android:glEsVersion=\"0x00030000\"" "10.1 Android glEsVersion=0x00030000")
_require_substr("${_manifest_norm}" "android:required=\"true\"" "10.1 Android GLES feature required=true")

# ---- Root CMake: macOS 15.0 and Wayland dependency/dl gating --------------
set(_root_cmake "${REPO_ROOT}/CMakeLists.txt")
if(NOT EXISTS "${_root_cmake}")
    message(FATAL_ERROR "gl backend contract static check: missing ${_root_cmake}")
endif()
file(READ "${_root_cmake}" _cmake_raw)
# Strip CMake line comments only for the dependency/gate checks.
string(REGEX REPLACE "#[^\n]*" "" _cmake_nocomment "${_cmake_raw}")
_normalize_ws("${_cmake_nocomment}" _cmake_norm)
_require_substr("${_cmake_norm}" "CMAKE_OSX_DEPLOYMENT_TARGET\"15.0\"" "10.1 macOS deployment target 15.0")

string(FIND "${_cmake_raw}" "# ---- 窗口后端探测" _linux_start)
string(FIND "${_cmake_raw}" "# ---- Linux audio backend selection ----" _linux_end)
if(_linux_start EQUAL -1 OR _linux_end EQUAL -1 OR NOT _linux_end GREATER _linux_start)
    message(FATAL_ERROR "gl backend contract static check: could not locate Linux CMake block")
endif()
math(EXPR _linux_len "${_linux_end} - ${_linux_start}")
string(SUBSTRING "${_cmake_raw}" "${_linux_start}" "${_linux_len}" _linux_raw)
string(REGEX REPLACE "#[^\n]*" "" _linux_raw "${_linux_raw}")
_normalize_ws("${_linux_raw}" _linux_norm)
_require_substr("${_linux_norm}" "pkg_check_modules(WAYLAND_EGLwayland-egl)" "10.3 Wayland wayland-egl probe")
_require_substr("${_linux_norm}" "pkg_check_modules(EGLegl)" "10.3 Wayland EGL probe")
_require_substr("${_linux_norm}" "WAYLAND_EGL_FOUND" "10.3 Wayland wayland-egl availability gate")
_require_substr("${_linux_norm}" "EGL_FOUND" "10.3 Wayland EGL availability gate")
_require_substr("${_linux_norm}" "OpenGL_FOUND" "10.3 Wayland OpenGL availability gate")
_require_substr("${_linux_norm}" "CMAKE_DL_LIBS" "10.3 Wayland/dl link dependency")
_require_substr("${_linux_norm}" "FATAL_ERROR" "10.3 Wayland missing dependency explicit failure")

# ---- Platform leaves: API request, context validation/classification, and
#      current-context cleanup tokens ----------------------------------------
_read_norm("${_glrender_dir}/glrender_platform_wgl.c" _wgl2)
_read_norm("${_glrender_dir}/glrender_platform_glx.c" _glx2)
_read_norm("${_glrender_dir}/glrender_platform_egl.c" _egl2)
_read_norm("${_glrender_dir}/glrender_platform_egl_wayland.c" _egl_wl2)
_read_norm("${_glrender_dir}/glrender_cocoa.m" _cocoa2)

function(_check_leaf_deployment_tokens name body)
    _require_substr("${body}" "zcsr_gl_platform_expect" "10.3 ${name} expected-context declaration")
    _require_substr("${body}" "zcsr_gl_platform_fail" "10.4 ${name} failure classification")
    _require_substr("${body}" "gladLoadGLLoader" "10.3 ${name} GLAD load step")
endfunction()
_check_leaf_deployment_tokens("wgl" "${_wgl2}")
_check_leaf_deployment_tokens("glx" "${_glx2}")
_check_leaf_deployment_tokens("android-egl" "${_egl2}")
_check_leaf_deployment_tokens("wayland-egl" "${_egl_wl2}")
_check_leaf_deployment_tokens("cocoa" "${_cocoa2}")

# ---- Unified actual-context validation (shared, called before capability
#      probing/module init) and its required evidence tokens -----------------
set(_all_gl_text "")
foreach(_src IN LISTS _gl_sources)
    file(READ "${_src}" _raw3)
    _strip_c("${_raw3}" _s3)
    _normalize_ws("${_s3}" _n3)
    string(APPEND _all_gl_text "${_n3}")
endforeach()
_require_substr("${_glx2}" "glXQueryVersion" "10.3 GLX query version")
_require_substr("${_glx2}" "GLX_ARB_create_context" "10.3 GLX ARB_create_context check")
_require_substr("${_glx2}" "GLX_ARB_create_context_profile" "10.3 GLX ARB_create_context_profile check")
_require_substr("${_glx2}" "XDestroyWindow" "10.3 GLX child-window cleanup")
_require_substr("${_glx2}" "s_glx_child_window" "10.3 GLX child-window state")

_require_substr("${_wgl2}" "WGL_ARB_create_context" "10.3 WGL ARB_create_context check")
_require_substr("${_wgl2}" "WGL_ARB_create_context_profile" "10.3 WGL ARB_create_context_profile check")
_require_substr("${_wgl2}" "wglMakeCurrent(NULL,NULL)" "10.4 WGL current release/cleanup")
string(REGEX MATCHALL "SetPixelFormat\\(" _spf_matches "${_wgl2}")
list(LENGTH _spf_matches _spf_count)
if(NOT _spf_count EQUAL 1)
    message(FATAL_ERROR
        "gl backend contract static check FAILED [10.3 WGL single SetPixelFormat]: expected one SetPixelFormat on the window DC, found ${_spf_count}")
endif()

_require_substr("${_egl_wl2}" "eglBindAPI(EGL_OPENGL_API)" "10.2 Wayland Desktop OpenGL API binding")
_require_substr("${_egl_wl2}" "EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT" "10.2 Wayland Desktop EGL_OPENGL_BIT")
_require_substr("${_egl_wl2}" "EGL_KHR_create_context" "10.3 Wayland EGL_KHR_create_context check")
_require_substr("${_egl_wl2}" "EGL_KHR_get_all_proc_addresses" "10.3 Wayland EGL<1.5 all-addresses check")
_require_substr("${_egl_wl2}" "eglQueryContext" "10.3 Wayland eglQueryContext actual client API")
_require_substr("${_egl_wl2}" "EGL_CONTEXT_CLIENT_TYPE" "10.3 Wayland current context client type")
# Wayland Desktop query only enforces CLIENT_TYPE where EGL exposes it; the
# actual Desktop version/profile/GLSL check is the shared validation tokens.
_require_substr("${_egl_wl2}" "dlopen(" "6/10.3 Wayland Desktop GL client-library fallback dlopen")
_require_substr("${_egl_wl2}" "dlsym(" "6/10.3 Wayland Desktop GL client-library fallback dlsym")
_require_any_substr("${_egl_wl2}" "6/10.3 Wayland Desktop GL client library"
    "libGL.so" "libOpenGL.so")
_require_substr("${_egl_wl2}" "wl_egl_window_destroy" "10.3 Wayland window lifetime cleanup")
_require_substr("${_egl_wl2}" "eglMakeCurrent(disp,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT)"
    "10.4 Wayland current release")
_forbid_substr("${_egl_wl2}" "EGL_OPENGL_ES_API" "10.2 Wayland must not bind GLES")
_forbid_substr("${_egl_wl2}" "EGL_OPENGL_ES2_BIT" "10.2 Wayland must not request GLES2 config")
_forbid_substr("${_egl_wl2}" "EGL_OPENGL_ES3_BIT" "10.2 Wayland must not request GLES3 config")
_forbid_substr("${_egl_wl2}" "EGL_CLIENT_APIS" "10.3 Wayland no EGL_CLIENT_APIS as context substitute")

_require_substr("${_egl2}" "eglBindAPI(EGL_OPENGL_ES_API)" "10.2 Android GLES API binding")
_require_substr("${_egl2}" "EGL_OPENGL_ES3_BIT_KHR" "10.2 Android ES3 renderable bit")
_require_substr("${_egl2}" "eglQueryContext" "10.3 Android eglQueryContext actual client API")
_require_substr("${_egl2}" "EGL_CONTEXT_CLIENT_TYPE" "10.3 Android current context client type")
_require_substr("${_egl2}" "EGL_CONTEXT_CLIENT_VERSION" "10.3 Android current context client version")
_require_substr("${_egl2}" "EGL_KHR_create_context" "10.3 Android EGL 1.4 KHR_create_context check")
_require_substr("${_egl2}" "EGL_KHR_get_all_proc_addresses" "6/10.3 Android all-addresses check")
_require_substr("${_egl2}" "dlopen(" "6 Android client-library fallback dlopen")
_require_substr("${_egl2}" "dlsym(" "6 Android client-library fallback dlsym")
_require_substr("${_egl2}" "eglMakeCurrent(disp,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT)"
    "10.4 Android current release")
_forbid_substr("${_egl2}" "EGL_CLIENT_APIS" "10.3 Android no EGL_CLIENT_APIS as context substitute")
string(REGEX MATCHALL "EGL_RENDERABLE_TYPE" _renderable_matches "${_egl2}")
list(LENGTH _renderable_matches _renderable_count)
if(_renderable_count LESS 2)
    message(FATAL_ERROR
        "gl backend contract static check FAILED [10.2 Android runtime renderable verification]: EGL_RENDERABLE_TYPE must appear in both config request and selected-config verification (found ${_renderable_count})")
endif()
string(REGEX MATCHALL "EGL_OPENGL_ES3_BIT_KHR" _es3_matches "${_egl2}")
list(LENGTH _es3_matches _es3_count)
if(_es3_count LESS 2)
    message(FATAL_ERROR
        "gl backend contract static check FAILED [10.2 Android runtime ES3 renderable verification]: EGL_OPENGL_ES3_BIT_KHR must be checked at runtime as well as requested (found ${_es3_count})")
endif()

_require_substr("${_cocoa2}" "NSOpenGLProfileVersion4_1Core" "10.2/10.3 Cocoa 4.1 Core profile")
_require_substr("${_cocoa2}" "clearCurrentContext" "10.3/10.4 Cocoa current context cleanup")
_require_substr("${_cocoa2}" "shareContext:nil" "5.6 Cocoa unshared context")

# Shared validation implementation + call order gate: build target must call
# actual-context validation after platform_init and before capability/module init.
file(READ "${_glrender_dir}/glrender.c" _glr_raw)
_strip_c("${_glr_raw}" _glr_s)
_normalize_ws("${_glr_s}" _glr_norm)
_require_substr("${_glr_norm}" "zcsr_gl_validate_context(" "10.3 create calls actual-context validation")
_require_substr("${_all_gl_text}" "zcsr_gl_validate_context(" "10.3 validation implementation present")
foreach(_vt IN ITEMS
        "GL_VERSION"
        "GL_MAJOR_VERSION"
        "GL_MINOR_VERSION"
        "GL_CONTEXT_PROFILE_MASK"
        "GL_CONTEXT_CORE_PROFILE_BIT"
        "GL_CONTEXT_COMPATIBILITY_PROFILE_BIT"
        "GL_SHADING_LANGUAGE_VERSION"
        "OpenGLES"
        "cap_core_33"
        "cap_gles3")
    _require_substr("${_all_gl_text}" "${_vt}" "2.1/10.3 actual-context validation token ${_vt}")
endforeach()
_require_substr("${_glr_norm}" "platform_failure_stage" "10.4 failure classification stage logging")
_require_substr("${_glr_norm}" "platform_failure_detail" "10.4 failure classification detail logging")
_forbid_substr("${_all_gl_text}" "noGL3.3corecontext" "10.4 no fixed misleading GL 3.3 core failure text")

# No per-draw glUniformMatrix4fv resolver; 3D bridge must use an init/GLAD slot.
file(READ "${_glrender_dir}/glrender_3d_gl.h" _3d_gl_raw)
_strip_c("${_3d_gl_raw}" _3d_gl_s)
_normalize_ws("${_3d_gl_s}" _3d_gl_norm)
_require_substr("${_3d_gl_norm}" "uniform_matrix4fv" "3/10.3 3D uniform-matrix bridge")
_forbid_substr("${_3d_gl_norm}" "zcsr_gl_resolve" "3/10.3 no per-draw glUniformMatrix4fv resolver in glrender_3d_gl.h")
file(READ "${_glrender_dir}/glrender_3d.c" _3d_raw)
_strip_c("${_3d_raw}" _3d_s)
_normalize_ws("${_3d_s}" _3d_norm)
_require_substr("${_3d_norm}" "zcsr_gl_uniform_matrix4fv_available" "3/10.3 3D slot availability initialized at init time")
_require_substr("${_3d_norm}" "zcsr_gl_3d_gl_reset" "3/10.3 3D slot reset per context")
# The resolver may appear only in the init/available helper, never inside the
# per-draw wrapper/header; the header forbid above enforces the draw-path rule.

# No process-level clip-control cache and no macOS get_stringi special case.
_forbid_substr("${_all_gl_text}" "s_clip_control_probed" "7.2 no process-level clip-control probe cache")
_forbid_substr("${_all_gl_text}" "get_stringi=glGetStringi" "10.3 no macOS-only get_stringi resolution special case")

# Default framebuffer audit: frame_encode binds FBO 0 and disables depth test;
# platform pixel-format/EGLConfig depth and stencil requests remain 0.
file(READ "${_glrender_dir}/glrender_core.c" _core_raw)
_strip_c("${_core_raw}" _core_s)
_normalize_ws("${_core_s}" _core_norm)
string(FIND "${_core_norm}" "boolzcsr_gl_frame_encode(zcsr_gl_renderer*r){" _fe_pos)
if(_fe_pos EQUAL -1)
    message(FATAL_ERROR "gl backend contract static check FAILED [10.5]: zcsr_gl_frame_encode not found in glrender_core.c")
endif()
string(SUBSTRING "${_core_norm}" ${_fe_pos} 3000 _fe_body)
_require_substr("${_fe_body}" "glBindFramebuffer(GL_FRAMEBUFFER,0)" "10.5 frame_encode binds FBO 0")
_require_substr("${_fe_body}" "glDisable(GL_DEPTH_TEST)" "10.5 frame_encode disables depth test")

_require_substr("${_wgl2}" "pfd.cDepthBits=0" "10.5 WGL PFD depth 0")
if(_wgl2 MATCHES "cDepthBits=[1-9]" OR _wgl2 MATCHES "cStencilBits=[1-9]")
    message(FATAL_ERROR "gl backend contract static check FAILED [10.5]: WGL PFD requests nonzero depth/stencil")
endif()
_require_substr("${_glx2}" "GLX_DEPTH_SIZE,0" "10.5 GLX depth 0")
_require_substr("${_glx2}" "GLX_STENCIL_SIZE,0" "10.5 GLX stencil 0")
_require_substr("${_egl_wl2}" "EGL_DEPTH_SIZE,0" "10.5 Wayland depth 0")
_require_substr("${_egl_wl2}" "EGL_STENCIL_SIZE,0" "10.5 Wayland stencil 0")
_require_substr("${_egl2}" "EGL_DEPTH_SIZE,0" "10.5 Android depth 0")
_require_substr("${_egl2}" "EGL_STENCIL_SIZE,0" "10.5 Android stencil 0")
if(_cocoa2 MATCHES "NSOpenGLPFADepthSize,[1-9]" OR _cocoa2 MATCHES "NSOpenGLPFAStencilSize,[1-9]")
    message(FATAL_ERROR "gl backend contract static check FAILED [10.5]: Cocoa pixel format requests nonzero depth/stencil")
endif()
string(FIND "${_cocoa2}" "NSOpenGLPFADepthSize" _cocoa_depth)
if(NOT _cocoa_depth EQUAL -1)
    _require_substr("${_cocoa2}" "NSOpenGLPFADepthSize,0" "10.5 Cocoa explicit depth 0")
endif()
string(FIND "${_cocoa2}" "NSOpenGLPFAStencilSize" _cocoa_stencil)
if(NOT _cocoa_stencil EQUAL -1)
    _require_substr("${_cocoa2}" "NSOpenGLPFAStencilSize,0" "10.5 Cocoa explicit stencil 0")
endif()

message(STATUS "gl backend contract static checks: ok")