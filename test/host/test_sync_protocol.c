#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#include "sync_protocol.h"
#include "cJSON.h"

/* UTC */

static void test_parse_utc(void)
{
    fd_unix_t timestamp = -1;

    assert(sync_protocol_parse_utc(
        "1970-01-01T00:00:00Z", &timestamp));

    assert(timestamp == 0);

    assert(sync_protocol_parse_utc(
        "2024-02-29T12:30:00Z", &timestamp));

    assert(!sync_protocol_parse_utc(
        "2025-02-29T12:30:00Z", &timestamp));

    assert(!sync_protocol_parse_utc(
        "2026-13-01T00:00:00Z", &timestamp));

    assert(!sync_protocol_parse_utc(
        "2026-12-01T25:00:00Z", &timestamp));

    assert(!sync_protocol_parse_utc(
        "invalid", &timestamp));

    assert(!sync_protocol_parse_utc(
        NULL, &timestamp));

    puts("PASS: parse UTC");
}

static void test_format_utc(void)
{
    char buffer[32];

    assert(sync_protocol_format_utc(
        0, buffer, sizeof(buffer)));

    assert(strcmp(
        buffer, "1970-01-01T00:00:00Z") == 0);

    assert(!sync_protocol_format_utc(
        -1, buffer, sizeof(buffer)));

    assert(!sync_protocol_format_utc(
        0, buffer, 5));

    puts("PASS: format UTC");
}

static void test_utc_roundtrip(void)
{
    const char *original = "2026-12-04T16:30:00Z";

    fd_unix_t timestamp;
    char buffer[32];

    assert(sync_protocol_parse_utc(
        original, &timestamp));

    assert(sync_protocol_format_utc(
        timestamp, buffer, sizeof(buffer)));

    assert(strcmp(original, buffer) == 0);

    puts("PASS: UTC roundtrip");
}

/* Schedule */

static void test_valid_schedule(void)
{
    const char *json =
        "{"
        "\"schedule_version\":7,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"Python\","
            "\"minutes\":60"
            "}"
        "],"
        "\"tasks\":["
            "{"
            "\"id\":11,"
            "\"time\":\"2026-12-04T16:30:00Z\","
            "\"text\":\"Read book\""
            "}"
        "]"
        "}";

    schedule_t schedule = {0};

    assert(sync_protocol_parse_schedule(
        json, strlen(json), &schedule) == FD_OK);

    assert(schedule.schedule_version == 7);
    assert(schedule.goal_count == 1);
    assert(schedule.task_count == 1);

    assert(schedule.goals[0].id == 1);
    assert(schedule.goals[0].minutes == 60);

    assert(strcmp(
        schedule.goals[0].title, "Python") == 0);

    assert(schedule.tasks[0].id == 11);

    assert(strcmp(
        schedule.tasks[0].text, "Read book") == 0);

    assert(schedule.tasks[0].status == TASK_SCHEDULED);

    fd_unix_t expected;

    assert(sync_protocol_parse_utc(
        "2026-12-04T16:30:00Z", &expected));

    assert(schedule.tasks[0].time_utc == expected);

    puts("PASS: valid schedule");
}

static void test_empty_schedule(void)
{
    const char *json =
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}";

    schedule_t schedule = {0};

    assert(sync_protocol_parse_schedule(
        json, strlen(json), &schedule) == FD_OK);

    assert(schedule.goal_count == 0);
    assert(schedule.task_count == 0);

    puts("PASS: empty schedule");
}

static void test_ukrainian_text(void)
{
    const char *json =
        "{"
        "\"schedule_version\":2,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"Англійська\","
            "\"minutes\":120"
            "}"
        "],"
        "\"tasks\":["
            "{"
            "\"id\":2,"
            "\"time\":\"2026-12-04T16:30:00Z\","
            "\"text\":\"Піти в магазин\""
            "}"
        "]"
        "}";

    schedule_t schedule = {0};

    assert(sync_protocol_parse_schedule(
        json, strlen(json), &schedule) == FD_OK);

    assert(strcmp(
        schedule.goals[0].title,
        "Англійська") == 0);

    assert(strcmp(
        schedule.tasks[0].text,
        "Піти в магазин") == 0);

    puts("PASS: Ukrainian UTF-8 text");
}

static void assert_invalid_schedule(const char *json)
{
    schedule_t schedule = {0};

    schedule.schedule_version = 99;

    assert(sync_protocol_parse_schedule(
        json, strlen(json), &schedule) != FD_OK);

    /* Invalid JSON must not modify the output. */
    assert(schedule.schedule_version == 99);
}

static void test_invalid_json(void)
{
    assert_invalid_schedule("invalid");
    assert_invalid_schedule("{");
    assert_invalid_schedule("[]");
    assert_invalid_schedule("{}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "} garbage");

    puts("PASS: invalid JSON");
}

static void test_invalid_version(void)
{
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":0,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":-1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1.5,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":4294967296,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}");

    puts("PASS: invalid schedule version");
}

static void test_invalid_goal(void)
{
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"Python\","
            "\"minutes\":0"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":0,"
            "\"title\":\"Python\","
            "\"minutes\":60"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"Python\","
            "\"minutes\":601"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    puts("PASS: invalid goal");
}

static void test_duplicate_goal_ids(void)
{
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{\"id\":1,\"title\":\"Python\",\"minutes\":60},"
            "{\"id\":1,\"title\":\"English\",\"minutes\":30}"
        "],"
        "\"tasks\":[]"
        "}");

    puts("PASS: duplicate goal IDs");
}

static void test_duplicate_task_ids(void)
{
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":["
            "{"
            "\"id\":1,"
            "\"time\":\"2026-12-04T10:00:00Z\","
            "\"text\":\"Task 1\""
            "},"
            "{"
            "\"id\":1,"
            "\"time\":\"2026-12-04T11:00:00Z\","
            "\"text\":\"Task 2\""
            "}"
        "]"
        "}");

    puts("PASS: duplicate task IDs");
}

static void test_schedule_limits(void)
{
    cJSON *root = cJSON_CreateObject();

    assert(root != NULL);

    cJSON_AddNumberToObject(
        root, "schedule_version", 1);

    cJSON_AddStringToObject(
        root, "date", "2026-12-04");

    cJSON *goals =
        cJSON_AddArrayToObject(root, "goals");

    cJSON *tasks =
        cJSON_AddArrayToObject(root, "tasks");

    assert(goals != NULL);
    assert(tasks != NULL);

    for (int i = 0; i < FD_MAX_GOALS; i++) {
        cJSON *goal = cJSON_CreateObject();

        assert(goal != NULL);

        cJSON_AddNumberToObject(goal, "id", i + 1);
        cJSON_AddStringToObject(goal, "title", "Goal");
        cJSON_AddNumberToObject(goal, "minutes", 60);

        cJSON_AddItemToArray(goals, goal);
    }

    for (int i = 0; i < FD_MAX_TASKS; i++) {
        cJSON *task = cJSON_CreateObject();

        assert(task != NULL);

        cJSON_AddNumberToObject(task, "id", i + 1);

        cJSON_AddStringToObject(
            task, "time", "2026-12-04T16:30:00Z");

        cJSON_AddStringToObject(task, "text", "Task");

        cJSON_AddItemToArray(tasks, task);
    }

    char *json = cJSON_PrintUnformatted(root);

    assert(json != NULL);

    schedule_t schedule = {0};

    assert(sync_protocol_parse_schedule(
        json, strlen(json), &schedule) == FD_OK);

    assert(schedule.goal_count == FD_MAX_GOALS);
    assert(schedule.task_count == FD_MAX_TASKS);

    cJSON_free(json);

    /* Exceed the maximum number of goals. */
    cJSON *extra_goal = cJSON_CreateObject();

    assert(extra_goal != NULL);

    cJSON_AddNumberToObject(
        extra_goal, "id", FD_MAX_GOALS + 1);

    cJSON_AddStringToObject(
        extra_goal, "title", "Extra");

    cJSON_AddNumberToObject(
        extra_goal, "minutes", 60);

    cJSON_AddItemToArray(goals, extra_goal);

    json = cJSON_PrintUnformatted(root);

    assert(json != NULL);

    assert_invalid_schedule(json);

    cJSON_free(json);

    cJSON_DeleteItemFromArray(goals, FD_MAX_GOALS);

    /* Exceed the maximum number of tasks. */
    cJSON *extra_task = cJSON_CreateObject();

    assert(extra_task != NULL);

    cJSON_AddNumberToObject(
        extra_task, "id", FD_MAX_TASKS + 1);

    cJSON_AddStringToObject(
        extra_task, "time", "2026-12-04T16:30:00Z");

    cJSON_AddStringToObject(
        extra_task, "text", "Extra");

    cJSON_AddItemToArray(tasks, extra_task);

    json = cJSON_PrintUnformatted(root);

    assert(json != NULL);

    assert_invalid_schedule(json);

    cJSON_free(json);
    cJSON_Delete(root);

    puts("PASS: schedule limits");
}

static void test_text_limits(void)
{
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"12345678901234567890123456789012\","
            "\"minutes\":60"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"\","
            "\"minutes\":60"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{"
            "\"id\":1,"
            "\"title\":\"Python\\u0000hidden\","
            "\"minutes\":60"
            "}"
        "],"
        "\"tasks\":[]"
        "}");

    puts("PASS: text limits");
}

static void test_duplicate_json_keys(void)
{
    /* Duplicate key in root object. */
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":7,"
        "\"schedule_version\":15,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":[]"
        "}");

    /* Duplicate key in goal object. */
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{\"id\":1,\"id\":2,"
            "\"title\":\"Python\",\"minutes\":60}"
        "],"
        "\"tasks\":[]"
        "}");

    /* Duplicate key in task object. */
    assert_invalid_schedule(
        "{"
        "\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],"
        "\"tasks\":["
            "{\"id\":1,"
            "\"time\":\"2026-12-04T16:30:00Z\","
            "\"text\":\"First\",\"text\":\"Second\"}"
        "]"
        "}");

    puts("PASS: duplicate JSON keys");
}

static void test_embedded_nul(void)
{
    const char json[] =
        "{\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":[],\"tasks\":[]}"
        "\0hidden";

    schedule_t schedule = {0};

    schedule.schedule_version = 99;

    assert(sync_protocol_parse_schedule(
        json, sizeof(json) - 1, &schedule) != FD_OK);

    assert(schedule.schedule_version == 99);

    /* NUL immediately after a backslash. */
    const char escaped_nul[] =
        "{\"schedule_version\":1,"
        "\"date\":\"2026-12-04\","
        "\"goals\":["
            "{\"id\":1,"
            "\"title\":\"Python"
            "\\"
            "\0"
            "hidden\","
            "\"minutes\":60}"
        "],"
        "\"tasks\":[]}";

    assert(sync_protocol_parse_schedule(
        escaped_nul,
        sizeof(escaped_nul) - 1,
        &schedule) != FD_OK);

    assert(schedule.schedule_version == 99);

    puts("PASS: embedded NUL rejected");
}

/* ACK */

static void test_build_ack(void)
{
    char buffer[SYNC_MAX_ACK_JSON];

    assert(sync_protocol_build_ack(
        7, buffer, sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    cJSON *version = cJSON_GetObjectItemCaseSensitive(
        root, "schedule_version");

    assert(cJSON_IsNumber(version));
    assert(version->valuedouble == 7);

    cJSON_Delete(root);

    assert(!sync_protocol_build_ack(
        0, buffer, sizeof(buffer)));

    assert(!sync_protocol_build_ack(
        7, buffer, 5));

    puts("PASS: build ACK");
}

/* Status */

static void test_build_status(void)
{
    char buffer[SYNC_MAX_STATUS_JSON];

    assert(sync_protocol_build_status(
        true,
        "1.0.0",
        200000,
        7,
        buffer,
        sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    cJSON *state =
        cJSON_GetObjectItemCaseSensitive(root, "state");

    cJSON *fw =
        cJSON_GetObjectItemCaseSensitive(root, "fw");

    cJSON *heap =
        cJSON_GetObjectItemCaseSensitive(root, "heap");

    cJSON *version =
        cJSON_GetObjectItemCaseSensitive(
            root, "schedule_version");

    assert(cJSON_IsString(state));
    assert(strcmp(state->valuestring, "online") == 0);

    assert(cJSON_IsString(fw));
    assert(strcmp(fw->valuestring, "1.0.0") == 0);

    assert(cJSON_IsNumber(heap));
    assert(heap->valuedouble == 200000);

    assert(cJSON_IsNumber(version));
    assert(version->valuedouble == 7);

    cJSON_Delete(root);

    assert(sync_protocol_build_status(
        false,
        "1.0.0",
        200000,
        7,
        buffer,
        sizeof(buffer)));

    root = cJSON_Parse(buffer);

    assert(root != NULL);

    state = cJSON_GetObjectItemCaseSensitive(
        root, "state");

    assert(cJSON_IsString(state));
    assert(strcmp(state->valuestring, "offline") == 0);

    cJSON_Delete(root);

    puts("PASS: build status");
}

/* Events */

static void test_focus_done_event(void)
{
    event_t event = {0};

    event.type = EVT_FOCUS_DONE;
    event.id = 5;
    event.value = 60;

    strcpy(event.text, "Python");

    fd_unix_t utc;

    assert(sync_protocol_parse_utc(
        "2026-12-04T16:30:00Z", &utc));

    char buffer[SYNC_MAX_EVENT_JSON];

    assert(sync_protocol_build_event(
        &event,
        utc,
        120,
        buffer,
        sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    cJSON *type =
        cJSON_GetObjectItemCaseSensitive(root, "type");

    cJSON *goal_id =
        cJSON_GetObjectItemCaseSensitive(root, "goal_id");

    cJSON *title =
        cJSON_GetObjectItemCaseSensitive(root, "title");

    cJSON *minutes =
        cJSON_GetObjectItemCaseSensitive(root, "minutes");

    cJSON *paused =
        cJSON_GetObjectItemCaseSensitive(root, "paused_s");

    cJSON *ts =
        cJSON_GetObjectItemCaseSensitive(root, "ts");

    assert(cJSON_IsString(type));
    assert(strcmp(type->valuestring, "FOCUS_DONE") == 0);

    assert(cJSON_IsNumber(goal_id));
    assert(goal_id->valuedouble == 5);

    assert(cJSON_IsString(title));
    assert(strcmp(title->valuestring, "Python") == 0);

    assert(cJSON_IsNumber(minutes));
    assert(minutes->valuedouble == 60);

    assert(cJSON_IsNumber(paused));
    assert(paused->valuedouble == 120);

    assert(cJSON_IsString(ts));

    assert(strcmp(
        ts->valuestring,
        "2026-12-04T16:30:00Z") == 0);

    cJSON_Delete(root);

    puts("PASS: FOCUS_DONE event");
}

static void test_task_done_event(void)
{
    event_t event = {0};

    event.type = EVT_TASK_DONE;
    event.id = 11;

    strcpy(event.text, "Read book");

    char buffer[SYNC_MAX_EVENT_JSON];

    assert(sync_protocol_build_event(
        &event,
        0,
        0,
        buffer,
        sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    cJSON *type =
        cJSON_GetObjectItemCaseSensitive(root, "type");

    cJSON *task_id =
        cJSON_GetObjectItemCaseSensitive(root, "task_id");

    assert(cJSON_IsString(type));
    assert(strcmp(type->valuestring, "TASK_DONE") == 0);

    assert(cJSON_IsNumber(task_id));
    assert(task_id->valuedouble == 11);

    cJSON_Delete(root);

    puts("PASS: TASK_DONE event");
}

static void test_break_events(void)
{
    event_t event = {0};

    char buffer[SYNC_MAX_EVENT_JSON];

    event.type = EVT_BREAK_DUE;

    assert(sync_protocol_build_event(
        &event, 0, 0, buffer, sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    cJSON *type =
        cJSON_GetObjectItemCaseSensitive(root, "type");

    assert(cJSON_IsString(type));
    assert(strcmp(type->valuestring, "BREAK_DUE") == 0);

    cJSON_Delete(root);

    event.type = EVT_BREAK_DONE;

    assert(sync_protocol_build_event(
        &event, 0, 0, buffer, sizeof(buffer)));

    root = cJSON_Parse(buffer);

    assert(root != NULL);

    type = cJSON_GetObjectItemCaseSensitive(
        root, "type");

    assert(cJSON_IsString(type));
    assert(strcmp(type->valuestring, "BREAK_DONE") == 0);

    cJSON_Delete(root);

    puts("PASS: break events");
}

static void test_event_without_utc(void)
{
    event_t event = {0};

    event.type = EVT_TASK_DONE;
    event.id = 1;

    char buffer[SYNC_MAX_EVENT_JSON];

    assert(sync_protocol_build_event(
        &event, -1, 0, buffer, sizeof(buffer)));

    cJSON *root = cJSON_Parse(buffer);

    assert(root != NULL);

    assert(cJSON_GetObjectItemCaseSensitive(
        root, "ts") == NULL);

    cJSON_Delete(root);

    puts("PASS: event without synchronized UTC");
}

static void test_unsupported_event(void)
{
    event_t event = {0};

    event.type = EVT_TICK;

    char buffer[SYNC_MAX_EVENT_JSON];

    assert(!sync_protocol_build_event(
        &event, 0, 0, buffer, sizeof(buffer)));

    puts("PASS: unsupported event rejected");
}

/* Main */

int main(void)
{
    setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);
    tzset();

    test_parse_utc();
    test_format_utc();
    test_utc_roundtrip();

    test_valid_schedule();
    test_empty_schedule();
    test_ukrainian_text();
    test_invalid_json();
    test_invalid_version();
    test_invalid_goal();
    test_duplicate_goal_ids();
    test_duplicate_task_ids();
    test_schedule_limits();
    test_text_limits();

    test_duplicate_json_keys();
    test_embedded_nul();

    test_build_ack();
    test_build_status();

    test_focus_done_event();
    test_task_done_event();
    test_break_events();
    test_event_without_utc();
    test_unsupported_event();

    puts("All 22 sync protocol test groups passed.");

    return 0;
}