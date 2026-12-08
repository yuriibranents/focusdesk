#include "sync_protocol.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <inttypes.h>

#include "cJSON.h"

static bool is_leap_year(int year)
{
    return (year % 4 == 0 && year % 100 != 0)
           || year % 400 == 0;
}

static int days_in_month(int year, int month)
{
    static const int days[] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    if (month < 1 || month > 12) {
        return 0;
    }

    if (month == 2 && is_leap_year(year)) {
        return 29;
    }

    return days[month - 1];
}

bool sync_protocol_parse_utc(
    const char *text,
    fd_unix_t *out
)
{
    if (!text || !out || strlen(text) != 20) {
        return false;
    }

    for (size_t i = 0; i < 20; i++) {
        switch (i) {
        case 4:
        case 7:
            if (text[i] != '-') return false;
            break;

        case 10:
            if (text[i] != 'T') return false;
            break;

        case 13:
        case 16:
            if (text[i] != ':') return false;
            break;

        case 19:
            if (text[i] != 'Z') return false;
            break;

        default:
            if (text[i] < '0' || text[i] > '9') {
                return false;
            }
        }
    }

    int year, month, day;
    int hour, minute, second;

    if (sscanf(
            text,
            "%4d-%2d-%2dT%2d:%2d:%2dZ",
            &year, &month, &day,
            &hour, &minute, &second
        ) != 6) {
        return false;
    }

    if (year < 1970 || year > 9999 ||
        month < 1 || month > 12 ||
        day < 1 || day > days_in_month(year, month) ||
        hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 ||
        second < 0 || second > 59) {
        return false;
    }

    int64_t days = 0;

    for (int y = 1970; y < year; y++) {
        days += is_leap_year(y) ? 366 : 365;
    }

    for (int m = 1; m < month; m++) {
        days += days_in_month(year, m);
    }

    days += day - 1;

    *out = days * 86400LL
         + hour * 3600LL
         + minute * 60LL
         + second;

    return true;
}

bool sync_protocol_format_utc(
    fd_unix_t timestamp,
    char *out,
    size_t capacity
)
{
    if (!out || capacity < 21 ||
        timestamp < 0 ||
        timestamp > 253402300799LL) {
        return false;
    }

    time_t value = (time_t)timestamp;

    if ((fd_unix_t)value != timestamp) {
        return false;
    }

    struct tm utc;

    if (!gmtime_r(&value, &utc)) {
        return false;
    }

    return strftime(
        out,
        capacity,
        "%Y-%m-%dT%H:%M:%SZ",
        &utc
    ) == 20;
}

bool sync_protocol_build_ack(
    uint32_t version,
    char *out,
    size_t capacity
)
{
    if (!out || capacity == 0 || version == 0) {
        return false;
    }

    int written = snprintf(
        out,
        capacity,
        "{\"schedule_version\":%" PRIu32 "}",
        version
    );

    return written >= 0 &&
           (size_t)written < capacity;
}

static bool read_uint(
    const cJSON *item,
    uint32_t min,
    uint32_t max,
    uint32_t *out
)
{
    if (!cJSON_IsNumber(item) || !out) {
        return false;
    }

    double value = item->valuedouble;

    if (!(value >= min && value <= max)) {
        return false;
    }

    uint32_t number = (uint32_t)value;

    if ((double)number != value) {
        return false;
    }

    *out = number;
    return true;
}

static bool valid_utf8(const char *text)
{
    const unsigned char *p =
        (const unsigned char *)text;

    while (*p) {
        uint32_t cp;
        size_t count;
        uint32_t minimum;

        if (*p <= 0x7F) {
            p++;
            continue;
        }

        if ((*p & 0xE0) == 0xC0) {
            cp = *p & 0x1F;
            count = 1;
            minimum = 0x80;
        } else if ((*p & 0xF0) == 0xE0) {
            cp = *p & 0x0F;
            count = 2;
            minimum = 0x800;
        } else if ((*p & 0xF8) == 0xF0) {
            cp = *p & 0x07;
            count = 3;
            minimum = 0x10000;
        } else {
            return false;
        }

        p++;

        for (size_t i = 0; i < count; i++) {
            if ((*p & 0xC0) != 0x80) {
                return false;
            }

            cp = (cp << 6) | (*p & 0x3F);
            p++;
        }

        if (cp < minimum ||
            cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
    }

    return true;
}

static bool read_text(
    const cJSON *item,
    char *out,
    size_t capacity
)
{
    if (!cJSON_IsString(item) ||
        !item->valuestring ||
        !out ||
        capacity == 0) {
        return false;
    }

    const char *text = item->valuestring;
    size_t len = strlen(text);

    if (len == 0 ||
        len >= capacity ||
        !valid_utf8(text)) {
        return false;
    }

    memcpy(out, text, len + 1);
    return true;
}

static bool valid_date(const cJSON *item)
{
    if (!cJSON_IsString(item) ||
        !item->valuestring ||
        strlen(item->valuestring) != 10) {
        return false;
    }

    char timestamp[21];

    snprintf(
        timestamp,
        sizeof(timestamp),
        "%sT00:00:00Z",
        item->valuestring
    );

    fd_unix_t unused;

    return sync_protocol_parse_utc(
        timestamp,
        &unused
    );
}

static bool get_timezone_offset(
    fd_unix_t timestamp,
    int16_t *out
)
{
    time_t value = (time_t)timestamp;
    struct tm local;

    if (!out ||
        (fd_unix_t)value != timestamp ||
        !localtime_r(&value, &local)) {
        return false;
    }

    char local_as_utc[21];

    if (strftime(
            local_as_utc,
            sizeof(local_as_utc),
            "%Y-%m-%dT%H:%M:%SZ",
            &local
        ) != 20) {
        return false;
    }

    fd_unix_t local_timestamp;

    if (!sync_protocol_parse_utc(
            local_as_utc,
            &local_timestamp
        )) {
        return false;
    }

    int64_t offset =
        (local_timestamp - timestamp) / 60;

    if (offset < -840 || offset > 840) {
        return false;
    }

    *out = (int16_t)offset;
    return true;
}

/* Reject duplicate keys in a JSON object. */
static bool unique_object_keys(const cJSON *object)
{
    if (!cJSON_IsObject(object)) {
        return false;
    }

    for (const cJSON *a = object->child;
         a != NULL;
         a = a->next) {

        if (!a->string) {
            return false;
        }

        for (const cJSON *b = a->next;
             b != NULL;
             b = b->next) {

            if (!b->string ||
                strcmp(a->string, b->string) == 0) {
                return false;
            }
        }
    }

    return true;
}

fd_err_t sync_protocol_parse_schedule(
    const char *json,
    size_t len,
    schedule_t *out
)
{
    if (!json || !out ||
        len == 0 || len > SYNC_MAX_PAYLOAD) {
        return FD_ERR_INVALID_ARG;
    }

    /* Reject embedded NUL bytes. */
    if (memchr(json, '\0', len) != NULL) {
        return FD_ERR_INVALID_ARG;
    }

    /* Reject escaped NUL characters. */
    for (size_t i = 0; i < len; i++) {
        if (json[i] == '\\' && i + 1 < len) {
            if (i + 6 <= len &&
                memcmp(json + i, "\\u0000", 6) == 0) {
                return FD_ERR_INVALID_ARG;
            }

            i++;
        }
    }

    const char *end = NULL;

    cJSON *root = cJSON_ParseWithLengthOpts(
        json,
        len,
        &end,
        false
    );

    if (!root) {
        return FD_ERR_INVALID_ARG;
    }

    fd_err_t result = FD_ERR_INVALID_ARG;
    schedule_t parsed = {0};

    /* Reject trailing non-whitespace characters. */
    while (end && end < json + len &&
           (*end == ' ' || *end == '\t' ||
            *end == '\r' || *end == '\n')) {
        end++;
    }

    /* Validate root object and reject duplicate keys. */
    if (end != json + len ||
        !unique_object_keys(root)) {
        goto cleanup;
    }

    if (!read_uint(
            cJSON_GetObjectItemCaseSensitive(
                root, "schedule_version"
            ),
            1,
            UINT32_MAX,
            &parsed.schedule_version
        )) {
        goto cleanup;
    }

    if (!valid_date(
            cJSON_GetObjectItemCaseSensitive(
                root, "date"
            )
        )) {
        goto cleanup;
    }

    const cJSON *goals =
        cJSON_GetObjectItemCaseSensitive(
            root, "goals"
        );

    const cJSON *tasks =
        cJSON_GetObjectItemCaseSensitive(
            root, "tasks"
        );

    if (!cJSON_IsArray(goals) ||
        !cJSON_IsArray(tasks)) {
        goto cleanup;
    }

    int goal_count = cJSON_GetArraySize(goals);
    int task_count = cJSON_GetArraySize(tasks);

    if (goal_count > FD_MAX_GOALS ||
        task_count > FD_MAX_TASKS) {
        goto cleanup;
    }

    parsed.goal_count = (uint8_t)goal_count;
    parsed.task_count = (uint8_t)task_count;

    /* Parse goals. */
    for (int i = 0; i < goal_count; i++) {
        const cJSON *item =
            cJSON_GetArrayItem(goals, i);

        goal_t *goal = &parsed.goals[i];

        uint32_t id;
        uint32_t minutes;

        if (!unique_object_keys(item) ||
            !read_uint(
                cJSON_GetObjectItemCaseSensitive(
                    item, "id"
                ),
                1, UINT16_MAX, &id
            ) ||
            !read_uint(
                cJSON_GetObjectItemCaseSensitive(
                    item, "minutes"
                ),
                1, 600, &minutes
            ) ||
            !read_text(
                cJSON_GetObjectItemCaseSensitive(
                    item, "title"
                ),
                goal->title,
                sizeof(goal->title)
            )) {
            goto cleanup;
        }

        for (int j = 0; j < i; j++) {
            if (parsed.goals[j].id == id) {
                goto cleanup;
            }
        }

        goal->id = (uint16_t)id;
        goal->minutes = (uint16_t)minutes;
    }

    /* Parse tasks. */
    for (int i = 0; i < task_count; i++) {
        const cJSON *item =
            cJSON_GetArrayItem(tasks, i);

        task_t *task = &parsed.tasks[i];

        uint32_t id;

        if (!unique_object_keys(item) ||
            !read_uint(
                cJSON_GetObjectItemCaseSensitive(
                    item, "id"
                ),
                1, UINT16_MAX, &id
            ) ||
            !read_text(
                cJSON_GetObjectItemCaseSensitive(
                    item, "text"
                ),
                task->text,
                sizeof(task->text)
            )) {
            goto cleanup;
        }

        for (int j = 0; j < i; j++) {
            if (parsed.tasks[j].id == id) {
                goto cleanup;
            }
        }

        const cJSON *time_item =
            cJSON_GetObjectItemCaseSensitive(
                item, "time"
            );

        if (!cJSON_IsString(time_item) ||
            !sync_protocol_parse_utc(
                time_item->valuestring,
                &task->time_utc
            ) ||
            !get_timezone_offset(
                task->time_utc,
                &task->tz_offset_min
            )) {
            goto cleanup;
        }

        task->id = (uint16_t)id;
        task->status = TASK_SCHEDULED;
    }

    /* Commit only a completely valid schedule. */
    *out = parsed;
    result = FD_OK;

cleanup:
    cJSON_Delete(root);
    return result;
}

bool sync_protocol_build_status(
    bool online,
    const char *fw,
    uint32_t heap,
    uint32_t schedule_version,
    char *out,
    size_t capacity
)
{
    if (!out || capacity == 0 ||
        capacity > INT32_MAX) {
        return false;
    }

    cJSON *root = cJSON_CreateObject();

    if (!root) {
        return false;
    }

    bool ok = false;

    if (!cJSON_AddStringToObject(
            root, "state",
            online ? "online" : "offline"
        )) {
        goto cleanup;
    }

    if (fw && fw[0] != '\0') {
        if (!cJSON_AddStringToObject(
                root, "fw", fw
            )) {
            goto cleanup;
        }
    }

    if (!cJSON_AddNumberToObject(
            root, "heap", heap
        ) ||
        !cJSON_AddNumberToObject(
            root, "schedule_version",
            schedule_version
        )) {
        goto cleanup;
    }

    ok = cJSON_PrintPreallocated(
        root, out, (int)capacity, false
    );

cleanup:
    cJSON_Delete(root);
    return ok;
}

bool sync_protocol_build_event(
    const event_t *event,
    fd_unix_t utc,
    uint32_t paused_s,
    char *out,
    size_t capacity
)
{
    if (!event || !out ||
        capacity == 0 ||
        capacity > INT32_MAX) {
        return false;
    }

    const char *type;

    switch (event->type) {
    case EVT_FOCUS_DONE:
        type = "FOCUS_DONE";
        break;

    case EVT_TASK_DONE:
        type = "TASK_DONE";
        break;

    case EVT_BREAK_DUE:
        type = "BREAK_DUE";
        break;

    case EVT_BREAK_DONE:
        type = "BREAK_DONE";
        break;

    default:
        return false;
    }

    cJSON *root = cJSON_CreateObject();

    if (!root) {
        return false;
    }

    bool ok = false;

    char text[FD_TEXT_MAX];

    memcpy(text, event->text, sizeof(text));
    text[sizeof(text) - 1] = '\0';

    if (!cJSON_AddStringToObject(
            root, "type", type
        )) {
        goto cleanup;
    }

    /* Include UTC only when it is known. */
    if (utc >= 0) {
        char timestamp[21];

        if (!sync_protocol_format_utc(
                utc,
                timestamp,
                sizeof(timestamp)
            ) ||
            !cJSON_AddStringToObject(
                root, "ts", timestamp
            )) {
            goto cleanup;
        }
    }

    switch (event->type) {
    case EVT_FOCUS_DONE:

        if (event->id == 0 ||
            event->value <= 0 ||
            !valid_utf8(text)) {
            goto cleanup;
        }

        if (!cJSON_AddNumberToObject(
                root, "goal_id", event->id
            ) ||
            !cJSON_AddStringToObject(
                root, "title", text
            ) ||
            !cJSON_AddNumberToObject(
                root, "minutes", event->value
            ) ||
            !cJSON_AddNumberToObject(
                root, "paused_s", paused_s
            )) {
            goto cleanup;
        }

        break;

    case EVT_TASK_DONE:

        if (event->id == 0) {
            goto cleanup;
        }

        if (!cJSON_AddNumberToObject(
                root, "task_id", event->id
            )) {
            goto cleanup;
        }

        if (text[0] != '\0' &&
            valid_utf8(text)) {
            if (!cJSON_AddStringToObject(
                    root, "text", text
                )) {
                goto cleanup;
            }
        }

        break;

    case EVT_BREAK_DUE:
    case EVT_BREAK_DONE:
        break;

    default:
        goto cleanup;
    }

    ok = cJSON_PrintPreallocated(
        root, out, (int)capacity, false
    );

cleanup:
    cJSON_Delete(root);
    return ok;
}