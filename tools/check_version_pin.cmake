# Fail if the internal tree's version pin moves. This tree is not a release and
# must stay at 1.0.0 until the owner approves a version boundary. This script
# cannot create a tag; it only guards the source-level pin.
file(READ "${CMAKE_CURRENT_LIST_DIR}/../include/zcsr/version.h" _version_h)
if(NOT _version_h MATCHES "#define ZCSR_VERSION_MAJOR 1")
  message(FATAL_ERROR "version_pin: ZCSR_VERSION_MAJOR changed; this tree is internal 1.0.0")
endif()
if(NOT _version_h MATCHES "#define ZCSR_VERSION_MINOR 0")
  message(FATAL_ERROR "version_pin: ZCSR_VERSION_MINOR changed; this tree is internal 1.0.0")
endif()
if(NOT _version_h MATCHES "#define ZCSR_VERSION_PATCH 0")
  message(FATAL_ERROR "version_pin: ZCSR_VERSION_PATCH changed; this tree is internal 1.0.0")
endif()
if(NOT _version_h MATCHES "#define ZCSR_VERSION_STRING \"1\\.0\\.0\"")
  message(FATAL_ERROR "version_pin: ZCSR_VERSION_STRING is not 1.0.0")
endif()
message(STATUS "version_pin: internal 1.0.0 (no tag, no release)")
