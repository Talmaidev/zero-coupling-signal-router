#include "zcsr/platform_predicates.h"
/*
 * The single platform leaf for the logging subsystem.
 *
 * Everything above this file (log_api.c, log_sink.c, log_file.c, log_crash.c,
 * the tier backends) is OS-neutral.  If a platform header is needed by the
 * logging subsystem, it is needed here and nowhere else.  Thread primitives
 * have their own platform leaves in modules/thread.  This is enforced by
 * tools/check_log_platform_isolation.sh.
 */

#include "log_internal.h"

#include <string.h>

#if ZCSR_PLATFORM_IS_WINDOWS

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>

/* ------------------------------------------------------------------ time */

uint64_t zcsr_log_os_now_ns(void)
{
    static LONGLONG frequency = 0;
    LARGE_INTEGER counter;
    LONGLONG value;

    if (frequency == 0) {
        LARGE_INTEGER f;
        if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0) {
            return 0;
        }
        InterlockedCompareExchange64(&frequency, f.QuadPart, 0);
    }

    if (!QueryPerformanceCounter(&counter)) {
        return 0;
    }

    value = counter.QuadPart;
    /* Split the multiply to avoid overflowing a signed 64-bit temporary on
     * very long uptimes (QPC frequency is typically 10 MHz, so 2^63 ns is
     * reached after ~292 years; still, keep the arithmetic defined). */
    {
        LONGLONG seconds = value / frequency;
        LONGLONG remainder = value % frequency;
        return (uint64_t)seconds * 1000000000ULL +
               ((uint64_t)remainder * 1000000000ULL) / (uint64_t)frequency;
    }
}

uint64_t zcsr_log_os_thread_id(void)
{
    return (uint64_t)GetCurrentThreadId();
}

/* ----------------------------------------------------------------- write */

static size_t win_write_console(HANDLE handle, const char* line, size_t len)
{
    wchar_t wide[ZCSR_LOG_MESSAGE_MAX + 2];
    int wide_len;
    DWORD written = 0;

    if (len == 0) {
        return 0;
    }
    if (len > ZCSR_LOG_MESSAGE_MAX) {
        len = ZCSR_LOG_MESSAGE_MAX;
    }

    wide_len = MultiByteToWideChar(CP_UTF8, 0, line, (int)len, wide,
                                   (int)(sizeof(wide) / sizeof(wide[0])) - 1);
    if (wide_len <= 0) {
        return 0;
    }
    wide[wide_len] = L'\0';

    if (!WriteConsoleW(handle, wide, (DWORD)wide_len, &written, NULL)) {
        return 0;
    }
    return (size_t)wide_len;
}

size_t zcsr_log_os_write(zcsr_log_fd fd,
                         zcsr_log_level level,
                         const char* line,
                         size_t len)
{
    HANDLE handle;
    DWORD mode = 0;
    size_t result = 0;

    (void)level;

    if (line == NULL || len == 0) {
        return 0;
    }
    if (len > ZCSR_LOG_MESSAGE_MAX) {
        len = ZCSR_LOG_MESSAGE_MAX;
    }

    handle = GetStdHandle(fd == ZCSR_LOG_FD_STDOUT ? STD_OUTPUT_HANDLE
                                                   : STD_ERROR_HANDLE);
    if (handle != NULL && handle != INVALID_HANDLE_VALUE) {
        if (GetConsoleMode(handle, &mode)) {
            result = win_write_console(handle, line, len);
        } else {
            DWORD written = 0;
            if (WriteFile(handle, line, (DWORD)len, &written, NULL)) {
                result = (size_t)written;
            }
        }
    }

    if (fd == ZCSR_LOG_FD_STDERR && IsDebuggerPresent()) {
        char copy[ZCSR_LOG_MESSAGE_MAX + 2];
        size_t copy_len = len;
        if (copy_len > ZCSR_LOG_MESSAGE_MAX) {
            copy_len = ZCSR_LOG_MESSAGE_MAX;
        }
        memcpy(copy, line, copy_len);
        copy[copy_len] = '\0';
        OutputDebugStringA(copy);
    }

    return result;
}

/* ------------------------------------------------------------------ file */

zcsr_log_os_file zcsr_log_os_file_open_append(const char* path)
{
    HANDLE handle;
    LARGE_INTEGER zero;
    LARGE_INTEGER end;

    if (path == NULL || path[0] == '\0') {
        return ZCSR_LOG_OS_FILE_INVALID;
    }

    handle = CreateFileA(path,
                         GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         NULL,
                         OPEN_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL,
                         NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        return ZCSR_LOG_OS_FILE_INVALID;
    }

    zero.QuadPart = 0;
    end.QuadPart = 0;
    if (!SetFilePointerEx(handle, zero, &end, FILE_END)) {
        CloseHandle(handle);
        return ZCSR_LOG_OS_FILE_INVALID;
    }
    return (zcsr_log_os_file)(intptr_t)handle;
}

bool zcsr_log_os_file_write(zcsr_log_os_file file, const char* data,
                            size_t len)
{
    HANDLE handle = (HANDLE)(uintptr_t)file;
    const char* cursor = data;
    size_t remaining = len;

    if (handle == NULL || handle == INVALID_HANDLE_VALUE ||
        (data == NULL && len != 0)) {
        return false;
    }

    while (remaining > 0) {
        DWORD chunk = (remaining > 0x7FFFFFFFu)
                          ? 0x7FFFFFFFu
                          : (DWORD)remaining;
        DWORD written = 0;
        if (!WriteFile(handle, cursor, chunk, &written, NULL) ||
            written == 0) {
            return false;
        }
        cursor += written;
        remaining -= (size_t)written;
    }
    return true;
}

bool zcsr_log_os_file_sync(zcsr_log_os_file file)
{
    HANDLE handle = (HANDLE)(uintptr_t)file;
    return handle != NULL && handle != INVALID_HANDLE_VALUE &&
           FlushFileBuffers(handle) != 0;
}

uint64_t zcsr_log_os_file_size(zcsr_log_os_file file)
{
    HANDLE handle = (HANDLE)(uintptr_t)file;
    LARGE_INTEGER size;
    if (handle == NULL || handle == INVALID_HANDLE_VALUE ||
        !GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        return 0;
    }
    return (uint64_t)size.QuadPart;
}

void zcsr_log_os_file_close(zcsr_log_os_file file)
{
    HANDLE handle = (HANDLE)(uintptr_t)file;
    if (handle != NULL && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}

bool zcsr_log_os_file_rename(const char* from, const char* to)
{
    if (from == NULL || to == NULL) {
        return false;
    }
    return MoveFileExA(from, to,
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool zcsr_log_os_file_remove(const char* path)
{
    if (path == NULL) {
        return false;
    }
    return DeleteFileA(path) != 0;
}

#else /* POSIX, including Android and Apple */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if ZCSR_PLATFORM_IS_ANDROID
#  include <android/log.h>
#endif

#if ZCSR_PLATFORM_IS_MACOS
#  include <os/log.h>
#endif

/* ------------------------------------------------------------------ time */

uint64_t zcsr_log_os_now_ns(void)
{
    struct timespec ts;
#if defined(CLOCK_MONOTONIC)
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
    }
#endif
#if ZCSR_PLATFORM_IS_ANDROID
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
    }
#else
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
    }
#endif
    return 0;
}

uint64_t zcsr_log_os_thread_id(void)
{
    pthread_t self = pthread_self();
    /* pthread_t is an integer or pointer on every supported target.  The
     * cast is intentionally lossless for the identity comparison use case. */
    return (uint64_t)(uintptr_t)self;
}

/* ----------------------------------------------------------------- write */

#if ZCSR_PLATFORM_IS_ANDROID
static int android_priority(zcsr_log_level level)
{
    switch (level) {
    case ZCSR_LOG_LEVEL_TRACE: return ANDROID_LOG_VERBOSE;
    case ZCSR_LOG_LEVEL_DEBUG: return ANDROID_LOG_DEBUG;
    case ZCSR_LOG_LEVEL_INFO:  return ANDROID_LOG_INFO;
    case ZCSR_LOG_LEVEL_WARN:  return ANDROID_LOG_WARN;
    case ZCSR_LOG_LEVEL_ERROR: return ANDROID_LOG_ERROR;
    case ZCSR_LOG_LEVEL_FATAL: return ANDROID_LOG_FATAL;
    default:                   return ANDROID_LOG_DEFAULT;
    }
}
#endif

size_t zcsr_log_os_write(zcsr_log_fd fd,
                         zcsr_log_level level,
                         const char* line,
                         size_t len)
{
    (void)level;
    if (line == NULL || len == 0) {
        return 0;
    }
    if (len > ZCSR_LOG_MESSAGE_MAX) {
        len = ZCSR_LOG_MESSAGE_MAX;
    }

#if ZCSR_PLATFORM_IS_ANDROID
    {
        char copy[ZCSR_LOG_MESSAGE_MAX + 1];
        size_t copy_len = len;
        while (copy_len > 0 &&
               (line[copy_len - 1] == '\n' || line[copy_len - 1] == '\r')) {
            --copy_len;
        }
        memcpy(copy, line, copy_len);
        copy[copy_len] = '\0';
        __android_log_write(android_priority(level), "zcsr", copy);
        return len;
    }
#elif ZCSR_PLATFORM_IS_MACOS
    {
        os_log_type_t type;
        switch (level) {
        case ZCSR_LOG_LEVEL_TRACE:
        case ZCSR_LOG_LEVEL_DEBUG: type = OS_LOG_TYPE_DEBUG; break;
        case ZCSR_LOG_LEVEL_INFO:  type = OS_LOG_TYPE_INFO;  break;
        case ZCSR_LOG_LEVEL_WARN:  type = OS_LOG_TYPE_DEFAULT; break;
        case ZCSR_LOG_LEVEL_ERROR: type = OS_LOG_TYPE_ERROR; break;
        case ZCSR_LOG_LEVEL_FATAL: type = OS_LOG_TYPE_FAULT; break;
        default:                   type = OS_LOG_TYPE_DEFAULT; break;
        }
        os_log_with_type(OS_LOG_DEFAULT, type, "%{public}s", line);
        return len;
    }
#else
    {
        int target = (fd == ZCSR_LOG_FD_STDOUT) ? STDOUT_FILENO
                                                : STDERR_FILENO;
        const char* cursor = line;
        size_t remaining = len;
        while (remaining > 0) {
            ssize_t written = write(target, cursor, remaining);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (written == 0) {
                break;
            }
            cursor += (size_t)written;
            remaining -= (size_t)written;
        }
        return len - remaining;
    }
#endif
}

/* ------------------------------------------------------------------ file */

zcsr_log_os_file zcsr_log_os_file_open_append(const char* path)
{
    int fd;
    if (path == NULL || path[0] == '\0') {
        return ZCSR_LOG_OS_FILE_INVALID;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    return (fd < 0) ? ZCSR_LOG_OS_FILE_INVALID : (zcsr_log_os_file)fd;
}

bool zcsr_log_os_file_write(zcsr_log_os_file file, const char* data,
                            size_t len)
{
    int fd = (int)file;
    const char* cursor = data;
    size_t remaining = len;

    if (fd < 0 || (data == NULL && len != 0)) {
        return false;
    }
    while (remaining > 0) {
        ssize_t written = write(fd, cursor, remaining);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (written == 0) {
            return false;
        }
        cursor += (size_t)written;
        remaining -= (size_t)written;
    }
    return true;
}

bool zcsr_log_os_file_sync(zcsr_log_os_file file)
{
    int fd = (int)file;
    if (fd < 0) {
        return false;
    }
#if ZCSR_PLATFORM_IS_MACOS
    return fsync(fd) == 0;
#else
    return fsync(fd) == 0;
#endif
}

uint64_t zcsr_log_os_file_size(zcsr_log_os_file file)
{
    int fd = (int)file;
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 0) {
        return 0;
    }
    return (uint64_t)st.st_size;
}

void zcsr_log_os_file_close(zcsr_log_os_file file)
{
    int fd = (int)file;
    if (fd >= 0) {
        close(fd);
    }
}

bool zcsr_log_os_file_rename(const char* from, const char* to)
{
    if (from == NULL || to == NULL) {
        return false;
    }
    return rename(from, to) == 0;
}

bool zcsr_log_os_file_remove(const char* path)
{
    if (path == NULL) {
        return false;
    }
    return unlink(path) == 0;
}

#endif /* ZCSR_PLATFORM_IS_WINDOWS */
