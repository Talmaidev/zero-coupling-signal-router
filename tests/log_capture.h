#ifndef ZCSR_TEST_LOG_CAPTURE_H
#define ZCSR_TEST_LOG_CAPTURE_H

#include "zcsr/log.h"

#include <stdio.h>
#include <string.h>

#ifndef ZCSR_EXPECT_LOG_MODE
#  define ZCSR_EXPECT_LOG_MODE 3
#endif

/* Some log tests compile the capture helpers but skip the body at tier 0/1;
 * keep those helpers warning-clean under -Werror without changing their use. */
#if defined(__GNUC__) || defined(__clang__)
#  define ZCSR_TEST_UNUSED __attribute__((unused))
#else
#  define ZCSR_TEST_UNUSED
#endif

typedef struct {
    int            count;
    zcsr_log_level last_level;
    char           last_tag[ZCSR_LOG_TAG_MAX + 1];
    char           last_message[ZCSR_LOG_MESSAGE_MAX + 1];
} log_capture;

static ZCSR_TEST_UNUSED void log_capture_reset(log_capture* capture)
{
    memset(capture, 0, sizeof(*capture));
}

static ZCSR_TEST_UNUSED void log_capture_write(void* user, const zcsr_log_record* record)
{
    log_capture* capture = (log_capture*)user;
    size_t tag_len;
    size_t message_len;

    if (capture == NULL || record == NULL) {
        return;
    }

    ++capture->count;
    capture->last_level = record->level;

    tag_len = record->tag != NULL ? strlen(record->tag) : 0;
    if (tag_len > ZCSR_LOG_TAG_MAX) {
        tag_len = ZCSR_LOG_TAG_MAX;
    }
    if (tag_len > 0) {
        memcpy(capture->last_tag, record->tag, tag_len);
    }
    capture->last_tag[tag_len] = '\0';

    message_len = record->message != NULL ? strlen(record->message) : 0;
    if (message_len > ZCSR_LOG_MESSAGE_MAX) {
        message_len = ZCSR_LOG_MESSAGE_MAX;
    }
    if (message_len > 0) {
        memcpy(capture->last_message, record->message, message_len);
    }
    capture->last_message[message_len] = '\0';
}

static ZCSR_TEST_UNUSED void log_capture_flush(void* user)
{
    (void)user;
}

static inline int test_file_contains(const char* path, const char* needle)
{
    FILE* file;
    char buffer[8192];
    size_t n;

    file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    n = fread(buffer, 1, sizeof(buffer) - 1, file);
    fclose(file);
    buffer[n] = '\0';
    return strstr(buffer, needle) != NULL;
}

#endif /* ZCSR_TEST_LOG_CAPTURE_H */
