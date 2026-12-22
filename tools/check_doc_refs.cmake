# Normative documents must reference a section anchor, target, type, or symbol,
# never a `path:line`. Line numbers drift as soon as a file changes; a symbol or
# heading is checked by the compiler/test that uses it.
#
# This gate has two checks:
#   1. No `file:line` reference in the normative docs (anchors/symbols only).
#   2. Every `zcsr_*` symbol named in a doc resolves in the engine source
#      corpus (public headers, module sources, root/test CMakeLists), or is
#      listed in tools/doc_refs_allowlist.txt with a reason. A token that looks
#      like an API but is absent from the tree is a doc defect, not an
#      allowlist entry.
#
# 中文对照：规范文档必须引用章节锚点、target、类型或符号，不能使用 `path:line`。文件改动
# 后行号会漂移，符号或标题则由使用它的编译器/测试检查。门禁包含两项：规范文档中没有
# file:line 引用；文档中出现的每个 `zcsr_*` 符号都能在引擎源码语料中解析，或在
# tools/doc_refs_allowlist.txt 中记录原因。看似 API 但源码树缺失的 token 是文档缺陷，
# 不应作为 allowlist 条目。

set(_root "${CMAKE_CURRENT_LIST_DIR}/..")

# --- Collect the source corpus ---------------------------------------------
file(GLOB_RECURSE _corpus_headers "${_root}/include/zcsr/*.h")
file(GLOB_RECURSE _corpus_modules "${_root}/modules/*.c"
                                  "${_root}/modules/*.h")
set(_corpus_extra
    "${_root}/CMakeLists.txt"
    "${_root}/tests/CMakeLists.txt"
    "${_root}/tests/engine/CMakeLists.txt")

set(_corpus "")
foreach(_f IN LISTS _corpus_headers _corpus_modules _corpus_extra)
    if(EXISTS "${_f}")
        file(READ "${_f}" _chunk)
        set(_corpus "${_corpus}${_chunk}")
    endif()
endforeach()

# --- Allowlist: non-source symbols with a recorded reason -------------------
set(_allowlist_file "${CMAKE_CURRENT_LIST_DIR}/doc_refs_allowlist.txt")
set(_allowlist "")
if(EXISTS "${_allowlist_file}")
    file(READ "${_allowlist_file}" _allow_raw)
    # Strip comments and whitespace; one symbol per non-empty line.
    string(REGEX REPLACE "[#][^\n]*" "" _allow_raw "${_allow_raw}")
    string(REGEX REPLACE "[ \t]+" "" _allow_raw "${_allow_raw}")
    string(REPLACE "\n" ";" _allowlist "${_allow_raw}")
    list(REMOVE_DUPLICATES _allowlist)
endif()

# --- Normative documents -----------------------------------------------------
file(GLOB _docs "${_root}/docs/*.md")
list(APPEND _docs "${_root}/README.md")

foreach(_doc IN LISTS _docs)
    if(NOT EXISTS "${_doc}")
        message(FATAL_ERROR "doc_refs: missing normative document: ${_doc}")
    endif()
    file(READ "${_doc}" _text)

    # Check 1: no path:line reference.
    if(_text MATCHES "[A-Za-z0-9_./-]+\\.(c|h|md|txt):[0-9]")
        message(FATAL_ERROR
            "doc_refs: line-number reference found in ${_doc}; use a section anchor, target, type, or symbol instead")
    endif()

    # Check 2: every zcsr_* symbol resolves in the corpus or allowlist.
    string(REGEX MATCHALL "zcsr_[A-Za-z0-9_]+" _symbols "${_text}")
    list(REMOVE_DUPLICATES _symbols)
    foreach(_sym IN LISTS _symbols)
        list(FIND _allowlist "${_sym}" _allowed)
        if(_allowed GREATER -1)
            continue()
        endif()
        # Escape regex metacharacters; `_` and alphanumerics are literal.
        string(REGEX REPLACE "([][.*+?^$()|])" "\\\\1" _escaped "${_sym}")
        if(NOT _corpus MATCHES "${_escaped}")
            message(FATAL_ERROR
                "doc_refs: symbol '${_sym}' referenced in ${_doc} is not declared in any engine header, module source, or CMake target; if it is a retired cross-repo/legacy name, record the reason in tools/doc_refs_allowlist.txt")
        endif()
    endforeach()
endforeach()

message(STATUS "doc_refs: normative documents use anchors/symbols, and every referenced symbol resolves")
