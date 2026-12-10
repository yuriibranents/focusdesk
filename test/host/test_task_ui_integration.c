#include <stdio.h>
#include <string.h>

#include "arbiter.h"
#include "ui_core.h"
#include "task_scheduler.h"

int main(void)
{
    arbiter_t arb;
    ui_ctrl_t ui;
    task_scheduler_t ts;

    config_t cfg = fd_config_default();

    arb_init(&arb);
    ui_ctrl_init(&ui, NULL);
    ts_init(&ts, &cfg);

    schedule_t schedule = {0};

    schedule.schedule_version = 1;
    schedule.task_count = 2;

    schedule.tasks[0].id = 1;
    schedule.tasks[0].status = TASK_SEEN;
    strcpy(schedule.tasks[0].text, "Task 1");

    schedule.tasks[1].id = 2;
    schedule.tasks[1].status = TASK_DUE;
    strcpy(schedule.tasks[1].text, "Task 2");

    if (ts_restore(&ts, &schedule) != FD_OK) {
        printf("FAIL: schedule restore\n");
        return 1;
    }

    ui_cmd_t cmd;

    if (!arb_sync_tasks(&arb, schedule.tasks,
                        schedule.task_count, &cmd)) {
        printf("FAIL: arbiter synchronization\n");
        return 1;
    }

    ui_ctrl_command(&ui, &cmd);

    printf("Displayed task: %s\n", cmd.text);

    if (cmd.screen != SCREEN_TASK ||
        strcmp(cmd.text, "Task 2") != 0) {
        printf("FAIL: incorrect displayed task\n");
        return 1;
    }

    event_t input = {0};
    event_t output = {0};

    if (!ui_ctrl_input(&ui, UI_IN_LONG, &input)) {
        printf("FAIL: UI input\n");
        return 1;
    }

    printf("UI event ID: %u\n", (unsigned)input.id);

    if (!ts_handle_event(&ts, &input, &output)) {
        printf("FAIL: scheduler event\n");
        return 1;
    }

    printf("Completed task ID: %u\n",
           (unsigned)output.id);

    const task_t *t1 = ts_find(&ts, 1);
    const task_t *t2 = ts_find(&ts, 2);

    if (!t1 || !t2) {
        printf("FAIL: task not found\n");
        return 1;
    }

    printf("Task 1 status: %s\n",
           ts_status_name(t1->status));

    printf("Task 2 status: %s\n",
           ts_status_name(t2->status));

    if (output.id != 2 ||
        t1->status != TASK_SEEN ||
        t2->status != TASK_DONE) {
        printf("FAIL: wrong task completed\n");
        return 1;
    }

    printf("PASS: correct task completed\n");
    return 0;
}