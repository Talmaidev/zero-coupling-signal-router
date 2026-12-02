# Normative documents must reference a section anchor, target, type, or symbol,
# never a `path:line`. Line numbers drift as soon as a file changes; a symbol or
# heading is checked by the compiler/test that uses it.
set(_docs
  "${CMAKE_CURRENT_LIST_DIR}/../docs/ADMISSION_CONTRACT.md"
  "${CMAKE_CURRENT_LIST_DIR}/../docs/MEMORY_OWNERSHIP.md"
  "${CMAKE_CURRENT_LIST_DIR}/../docs/RELEASE_POLICY.md"
  "${CMAKE_CURRENT_LIST_DIR}/../docs/API_REFERENCE.md"
  "${CMAKE_CURRENT_LIST_DIR}/../docs/TESTING.md"
  "${CMAKE_CURRENT_LIST_DIR}/../docs/ARCHITECTURE.md")
foreach(_doc IN LISTS _docs)
  if(NOT EXISTS "${_doc}")
    message(FATAL_ERROR "doc_refs: missing normative document: ${_doc}")
  endif()
  file(READ "${_doc}" _text)
  if(_text MATCHES "[A-Za-z0-9_./-]+\\.(c|h|md|txt):[0-9]")
    message(FATAL_ERROR
      "doc_refs: line-number reference found in ${_doc}; use a section anchor, target, type, or symbol instead")
  endif()
endforeach()
message(STATUS "doc_refs: normative documents use anchors/symbols, not path:line")
