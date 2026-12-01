#include "log_internal.h"

#include <stdio.h>
#include <string.h>

static const char* level_name(zcsr_log_level level)
{
    switch (level) {
    case ZCSR_LOG_LEVEL_TRACE: return "TRACE";
    case ZCSR_LOG_LEVEL_DEBUG: return "DEBUG";
    case ZCSR_LOG_LEVEL_INFO:  return "INFO";
    case ZCSR_LOG_LEVEL_WARN:  return "WARN";
    case ZCSR_LOG_LEVEL_ERROR: return "ERROR";
    case ZCSR_LOG_LEVEL_FATAL: return "FATAL";
    default:                   return "?";
    }
}

size_t zcsr_log_format_line(char* out, size_t cap,
                            const zcsr_log_record* record)
{
    size_t used;
    size_t message_len;

    if (out == NULL || cap == 0 || record == NULL ||
        record->message == NULL) {
        return 0;
    }

    used = (size_t)snprintf(out, cap, "[%s][%s] ",
                            level_name(record->level),
                            record->tag != NULL ? record->tag : "zcsr");
    if (used >= cap) {
        return cap - 1;
    }
    /* Keep room for at least the trailing newline and the NUL. */
    if (used + 2 > cap) {
        return cap - 1;
    }

    message_len = strlen(record->message);
    if (message_len > cap - used - 2) {
        message_len = cap - used - 2;
    }
    memcpy(out + used, record->message, message_len);
    used += message_len;

    if (message_len == 0 || record->message[message_len - 1] != '\n') {
        out[used++] = '\n';
    }
    out[used] = '\0';
    return used;
}

/* --------------------------------------------------------------- event */

typedef struct {
    char*  out;
    size_t cap;
    size_t used;
    bool   truncated;
} json_buf;

static bool json_append_raw(json_buf* buf, const char* text)
{
    size_t len = strlen(text);
    if (buf->used + len >= buf->cap) {
        buf->truncated = true;
        return false;
    }
    memcpy(buf->out + buf->used, text, len);
    buf->used += len;
    buf->out[buf->used] = '\0';
    return true;
}

static void json_escape_into(char* out, size_t cap, const char* text,
                             size_t max_bytes)
{
    size_t used = 0;
    size_t i;

    if (cap == 0) {
        return;
    }

    for (i = 0; text != NULL && text[i] != '\0' && i < max_bytes; ++i) {
        unsigned char c = (unsigned char)text[i];
        const char* esc = NULL;
        char unicode[8];
        size_t need;

        switch (c) {
        case '"':  esc = "\\\""; break;
        case '\\': esc = "\\\\"; break;
        case '\b': esc = "\\b";  break;
        case '\f': esc = "\\f";  break;
        case '\n': esc = "\\n";  break;
        case '\r': esc = "\\r";  break;
        case '\t': esc = "\\t";  break;
        default:
            if (c < 0x20u) {
                snprintf(unicode, sizeof(unicode), "\\u%04x", (unsigned)c);
                esc = unicode;
            }
            break;
        }

        need = (esc != NULL) ? strlen(esc) : 1u;
        if (used + need + 2 >= cap) {
            break;
        }
        if (esc != NULL) {
            memcpy(out + used, esc, need);
            used += need;
        } else {
            out[used++] = (char)c;
        }
    }

    if (text != NULL && text[i] != '\0') {
        /* The value was longer than the fragment budget.  Keep the JSON
         * string valid and visible. */
        if (used + 5 < cap) {
            memcpy(out + used, "...", 3);
            used += 3;
        }
    }
    out[used] = '\0';
}

static void append_field(json_buf* buf, const zcsr_log_field* field,
                         bool first)
{
    char escaped_key[80];
    char key[96];
    char value[240];
    char fragment[352];
    size_t key_len = 0;
    size_t value_len = 0;
    size_t escaped_len;
    size_t fragment_len;
    size_t prefix;

    json_escape_into(escaped_key, sizeof(escaped_key), field->key, 64);
    escaped_len = strlen(escaped_key);
    if (escaped_len + 4 >= sizeof(key)) {
        buf->truncated = true;
        return;
    }
    key[0] = '"';
    memcpy(key + 1, escaped_key, escaped_len);
    key[escaped_len + 1] = '"';
    key[escaped_len + 2] = ':';
    key[escaped_len + 3] = '\0';
    key_len = escaped_len + 3;

    switch (field->type) {
    case ZCSR_LOG_FIELD_I64:
        snprintf(value, sizeof(value), "%lld", (long long)field->v.i64);
        break;
    case ZCSR_LOG_FIELD_U64:
        snprintf(value, sizeof(value), "%llu",
                 (unsigned long long)field->v.u64);
        break;
    case ZCSR_LOG_FIELD_F64:
        if (field->v.f64 != field->v.f64 ||
            field->v.f64 > 1.7976931348623157e308 ||
            field->v.f64 < -1.7976931348623157e308) {
            snprintf(value, sizeof(value), "null");
        } else {
            snprintf(value, sizeof(value), "%.17g", field->v.f64);
        }
        break;
    case ZCSR_LOG_FIELD_BOOL:
        snprintf(value, sizeof(value), "%s",
                 field->v.b ? "true" : "false");
        break;
    case ZCSR_LOG_FIELD_PTR:
        snprintf(value, sizeof(value), "\"0x%llx\"",
                 (unsigned long long)(uintptr_t)field->v.ptr);
        break;
    case ZCSR_LOG_FIELD_STR:
        value[0] = '"';
        json_escape_into(value + 1, sizeof(value) - 2, field->v.str, 180);
        value_len = strlen(value);
        value[value_len++] = '"';
        value[value_len] = '\0';
        break;
    default:
        snprintf(value, sizeof(value), "null");
        break;
    }

    if (field->type != ZCSR_LOG_FIELD_STR) {
        value_len = strlen(value);
    }

    if (key_len + value_len + 4 >= sizeof(fragment)) {
        buf->truncated = true;
        return;
    }
    prefix = first ? 0u : 1u;
    if (prefix != 0u) {
        fragment[0] = ',';
    }
    memcpy(fragment + prefix, key, key_len);
    memcpy(fragment + prefix + key_len, value, value_len);
    fragment_len = prefix + key_len + value_len;
    fragment[fragment_len] = '\0';

    /* Reserve enough room for the root-level truncation marker and the two
     * closing braces.  A field is appended whole or not at all; a partial
     * fragment would leave invalid JSON behind. */
    if (buf->used + fragment_len + 24 >= buf->cap) {
        buf->truncated = true;
        return;
    }
    (void)json_append_raw(buf, fragment);
}

size_t zcsr_log_format_event(char* out, size_t cap,
                             const zcsr_log_record* record,
                             uint32_t event_id,
                             const zcsr_log_field* fields,
                             size_t count)
{
    json_buf buf;
    char head[320];
    char tag[ZCSR_LOG_TAG_MAX * 6 + 8];
    size_t i;
    size_t reserve = 40;

    if (out == NULL || cap < 64 || record == NULL) {
        if (out != NULL && cap > 0) {
            out[0] = '\0';
        }
        return 0;
    }

    json_escape_into(tag, sizeof(tag), record->tag != NULL ? record->tag
                                                           : "zcsr",
                     ZCSR_LOG_TAG_MAX);

    buf.out = out;
    buf.cap = cap;
    buf.used = 0;
    buf.truncated = false;
    out[0] = '\0';

    snprintf(head, sizeof(head),
             "{\"ts\":%llu,\"tid\":%llu,\"level\":\"%s\",\"tag\":\"%s\","
             "\"event\":%u,\"fields\":{",
             (unsigned long long)record->timestamp_ns,
             (unsigned long long)record->thread_id,
             level_name(record->level), tag, (unsigned)event_id);

    if (strlen(head) >= cap - reserve) {
        snprintf(out, cap, "{\"truncated\":true}");
        return strlen(out);
    }
    json_append_raw(&buf, head);

    for (i = 0; i < count && !buf.truncated; ++i) {
        append_field(&buf, &fields[i], i == 0);
    }

    if (buf.truncated) {
        (void)json_append_raw(&buf, "},\"truncated\":true}");
    } else {
        (void)json_append_raw(&buf, "}}");
    }

    if (!buf.truncated && buf.used > 0) {
        return buf.used;
    }
    return strlen(out);
}
