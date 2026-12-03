#ifndef ZCSR_PLATFORM_PREDICATES_H
#define ZCSR_PLATFORM_PREDICATES_H

/* Single source for compile-time platform/compiler predicates.
 * Do not test host macros (_WIN32, __APPLE__, __linux__, __ANDROID__,
 * _MSC_VER) outside this header. The family predicates are mutually exclusive:
 * Android is not Linux; macOS is the Cocoa desktop target, not every Apple
 * platform. Non-macOS Apple targets are deliberately left unknown so they
 * cannot silently inherit the Cocoa host. Test them with #if:
 *   #if ZCSR_PLATFORM_IS_WINDOWS
 * Each predicate is defined to 0 or 1, so #ifdef is not the intended form. */

#if defined(_WIN32)
#  define ZCSR_PLATFORM_IS_WINDOWS 1
#else
#  define ZCSR_PLATFORM_IS_WINDOWS 0
#endif

#if defined(__APPLE__)
#  include <TargetConditionals.h>
#  if defined(TARGET_OS_OSX) && TARGET_OS_OSX
#    define ZCSR_PLATFORM_IS_MACOS 1
#  else
#    define ZCSR_PLATFORM_IS_MACOS 0
#  endif
#else
#  define ZCSR_PLATFORM_IS_MACOS 0
#endif

#if defined(__ANDROID__)
#  define ZCSR_PLATFORM_IS_ANDROID 1
#else
#  define ZCSR_PLATFORM_IS_ANDROID 0
#endif

#if defined(__linux__) && !ZCSR_PLATFORM_IS_ANDROID
#  define ZCSR_PLATFORM_IS_LINUX 1
#else
#  define ZCSR_PLATFORM_IS_LINUX 0
#endif

#if ZCSR_PLATFORM_IS_LINUX || ZCSR_PLATFORM_IS_MACOS || ZCSR_PLATFORM_IS_ANDROID
#  define ZCSR_PLATFORM_IS_POSIX 1
#else
#  define ZCSR_PLATFORM_IS_POSIX 0
#endif

#if ZCSR_PLATFORM_IS_WINDOWS || ZCSR_PLATFORM_IS_MACOS || ZCSR_PLATFORM_IS_ANDROID || ZCSR_PLATFORM_IS_LINUX
#  define ZCSR_PLATFORM_IS_UNKNOWN 0
#else
#  define ZCSR_PLATFORM_IS_UNKNOWN 1
#endif

#if defined(_MSC_VER)
#  define ZCSR_COMPILER_IS_MSVC 1
#else
#  define ZCSR_COMPILER_IS_MSVC 0
#endif

#if defined(__clang__)
#  define ZCSR_COMPILER_IS_CLANG 1
#else
#  define ZCSR_COMPILER_IS_CLANG 0
#endif

#if defined(__GNUC__) && !defined(__clang__)
#  define ZCSR_COMPILER_IS_GCC 1
#else
#  define ZCSR_COMPILER_IS_GCC 0
#endif

#if ZCSR_COMPILER_IS_GCC || ZCSR_COMPILER_IS_CLANG
#  define ZCSR_COMPILER_IS_GNU_STYLE 1
#else
#  define ZCSR_COMPILER_IS_GNU_STYLE 0
#endif

#if ZCSR_COMPILER_IS_MSVC || ZCSR_COMPILER_IS_CLANG || ZCSR_COMPILER_IS_GCC
#  define ZCSR_COMPILER_IS_UNKNOWN 0
#else
#  define ZCSR_COMPILER_IS_UNKNOWN 1
#endif

#endif /* ZCSR_PLATFORM_PREDICATES_H */
