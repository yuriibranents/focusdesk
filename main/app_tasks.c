#include "app_tasks.h"

#include <string.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "event_bus.h"
#include "fd_heartbeat.h"
#include "sitting_monitor.h"
#include "focus_session.h"
#include "task_scheduler.h"
#include "arbiter.h"
#include "ld2410_parser.h"
#include "presence_filter.h"
#include "presence_hw.h"
#include "state_saver.h"
#include "storage_nvs.h"
#include "event_generator.h"
#include "sync_wifi.h"
#include "sync_time.h"
#include "sync_mqtt.h"
#include "ui_core.h"
#include "ui_hw_lcd.h"
#include "input.h"
#include "buzzer.h"

static const char *TAG = "app";

/* FD_SIM_PRESENCE: 1 = вигадана присутність замість радара.
 * FD_SIM_DEMO: 1 = вигаданий UTC, демо-розклад і кнопки. */
#ifndef FD_SIM_PRESENCE
#define FD_SIM_PRESENCE 0
#endif

#ifndef FD_SIM_DEMO
#define FD_SIM_DEMO 0
#endif

/* FD_SIM_AUTOBTN: 1 = у демо кнопки «бачу»/«готово» натискаються самі (100-а й 110-а с).
 * 0 (за замовчуванням) = демо лише дає розклад, кнопки справжні (енкодер). */
#ifndef FD_SIM_AUTOBTN
#define FD_SIM_AUTOBTN 0
#endif

#define FD_SIM_UTC_BASE 1800000000LL

static fd_hb_t          s_hb;
static config_t         s_cfg;
static task_scheduler_t s_ts;
static arbiter_t        s_arb;
static fd_saver_t       s_saver;
static atomic_bool s_logic_ready = false;
/* TEMP_DIAG: Logic Task statistics */
static struct {
    uint32_t count;
    int64_t latency_min;
    int64_t latency_max;
    int64_t latency_sum;
    int64_t processing_max;
    int64_t storage_max;
} s_diag;

/* C5: знімок списку цілей для UI Task. Цілі живуть у s_ts (власність Logic Task),
 * тому UI читає копію під м'ютексом; ver росте при кожному оновленні. */
static struct {
    SemaphoreHandle_t mtx;
    goal_t   goals[FD_MAX_GOALS];
    uint8_t  count;
    uint32_t ver;
} s_goalsnap;
static QueueHandle_t s_q_btn;       /* кнопки -> UI Task (uint8_t = ui_input_t) */

#define UI_STACK_BYTES 4096

/* Logic Task також зберігає стан у NVS. */
#define LOGIC_STACK_BYTES 6144

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* TEMP_DIAG: collect event statistics */
static void diag_record_event(
    int64_t latency_us,
    int64_t processing_us
)
{
    if (latency_us < 0) return;

    if (s_diag.count == 0 ||
        latency_us < s_diag.latency_min) {
        s_diag.latency_min = latency_us;
    }

    if (latency_us > s_diag.latency_max) {
        s_diag.latency_max = latency_us;
    }

    if (processing_us > s_diag.processing_max) {
        s_diag.processing_max = processing_us;
    }

    s_diag.latency_sum += latency_us;
    s_diag.count++;
}

/* TEMP_DIAG: periodic statistics output */
static void diag_report(void)
{
    int64_t avg = s_diag.count
        ? s_diag.latency_sum / s_diag.count
        : 0;

    ESP_LOGI(TAG,
        "DIAG QUEUE: current=%u/%u peak=%u/%u dropped=%u",
        (unsigned)event_bus_events_depth(),
        (unsigned)FD_Q_EVENTS_LEN,
        (unsigned)event_bus_events_peak(),
        (unsigned)FD_Q_EVENTS_LEN,
        (unsigned)event_bus_dropped_events());

    ESP_LOGI(TAG,
        "DIAG LATENCY: count=%u min=%lld avg=%lld max=%lld us",
        (unsigned)s_diag.count,
        (long long)s_diag.latency_min,
        (long long)avg,
        (long long)s_diag.latency_max);

    ESP_LOGI(TAG,
        "DIAG PROCESSING: max=%lld us",
        (long long)s_diag.processing_max);

    ESP_LOGI(TAG,
        "DIAG STORAGE: max=%lld us",
        (long long)s_diag.storage_max);

    memset(&s_diag, 0, sizeof(s_diag));
}

/* Unix-час UTC від SNTP або -1 до першої синхронізації.
 * У демонстраційному режимі використовується вигаданий UTC. */
static fd_unix_t utc_now(void)
{
#if FD_SIM_DEMO
    return FD_SIM_UTC_BASE +
           (fd_unix_t)(esp_timer_get_time() / 1000000);
#else
    return sync_time_now();
#endif
}

void app_heartbeat(uint32_t bits)
{
    fd_hb_beat(&s_hb, bits, now_ms());
}

static void post_simple(event_type_t type, int32_t value)
{
    event_t e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    e.value = value;

    (void)event_bus_post(&e, 0);
}

/* ------------------------------------------------------------------ */
/* Logic Task                                                         */
/* ------------------------------------------------------------------ */

/* Збереження останньої команди UI при переповненні черги. */
static ui_cmd_t s_pending_ui;
static bool s_ui_pending;

static void flush_ui_cmd(void)
{
    if (!s_ui_pending) return;
    if (event_bus_post_ui(&s_pending_ui, 0) == FD_OK) {
        s_ui_pending = false;
    }
}

static void post_ui_cmd(const ui_cmd_t *cmd)
{
    sound_t sound = cmd->sound;
    if (s_ui_pending && sound == SOUND_NONE &&
        s_pending_ui.screen == cmd->screen &&
        strcmp(s_pending_ui.text, cmd->text) == 0) {
        sound = s_pending_ui.sound;
    }
    s_pending_ui = *cmd;
    s_pending_ui.sound = sound;
    s_ui_pending = true;
    flush_ui_cmd();
}

/* Logic Task: покласти актуальні цілі в знімок для UI. */
static void publish_goals(void)
{
    const schedule_t *cur = ts_schedule(&s_ts);

    if (!s_goalsnap.mtx ||
        xSemaphoreTake(s_goalsnap.mtx, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    s_goalsnap.count = cur->goal_count;
    memcpy(s_goalsnap.goals, cur->goals, sizeof s_goalsnap.goals);
    s_goalsnap.ver++;
    xSemaphoreGive(s_goalsnap.mtx);
}

/* Вихідна подія автомата: лог і команда для UI від арбітра. */
static void emit(const event_t *out)
{
    ui_cmd_t cmd;

    ESP_LOGI(
        TAG,
        "logic out: type=%d id=%d value=%d",
        (int)out->type,
        (int)out->id,
        (int)out->value
    );

    if (arb_handle_event(&s_arb, out, &cmd)) {
        post_ui_cmd(&cmd);
    }
}

/* Єдина точка застосування розкладу в Logic Task.
 * MQTT передає розклад через міжзадачну чергу.
 * Після застосування арбітр синхронізує список DUE-задач. */
static fd_err_t apply_schedule(const schedule_t *s)
{
    event_t ev;

    fd_err_t err = ts_set_schedule(
        &s_ts,
        s,
        esp_timer_get_time(),
        &ev
    );

    if (err == FD_OK) {
        ui_cmd_t cmd;

        const schedule_t *cur =
            ts_schedule(&s_ts);

        if (arb_sync_tasks(
                &s_arb,
                cur->tasks,
                cur->task_count,
                &cmd
            )) {
            post_ui_cmd(&cmd);
        }

        publish_goals();
        emit(&ev);
    }

    return err;
}

/* C7: отримання розкладів із MQTT-черги.
 * Новий розклад застосовується лише в Logic Task. */
static void process_mqtt_schedules(void)
{
    static schedule_t incoming;

    for (int i = 0;
         i < SYNC_MQTT_SCHEDULE_QUEUE_LEN;
         i++) {

        if (!sync_mqtt_receive_schedule(&incoming)) {
            break;
        }

        uint32_t current =
            ts_schedule_version(&s_ts);

        uint32_t received =
            incoming.schedule_version;

        if (received < current) {
            ESP_LOGW(
                TAG,
                "Old schedule ignored: %lu < %lu",
                (unsigned long)received,
                (unsigned long)current
            );

            continue;
        }

        if (received > current) {
            fd_err_t err = apply_schedule(&incoming);

            if (err != FD_OK) {
                ESP_LOGW(
                    TAG,
                    "Schedule apply failed: %d",
                    (int)err
                );

                continue;
            }

            ESP_LOGI(
                TAG,
                "Schedule applied: version=%lu",
                (unsigned long)received
            );
        } else {
            ESP_LOGI(
                TAG,
                "Duplicate schedule: version=%lu",
                (unsigned long)received
            );
        }

        sync_mqtt_set_schedule_version(received);

        fd_err_t ack_err =
            sync_mqtt_queue_ack(received);

        if (ack_err != FD_OK) {
            ESP_LOGW(
                TAG,
                "Cannot queue ACK: %d",
                (int)ack_err
            );
        }
    }
}

/* C7: передавання вихідних подій у MQTT-чергу.
 * Logic Task не виконує мережевих операцій напряму. */
static void publish_logic_event(
    const event_t *event,
    const focus_session_t *fs
)
{
    uint32_t paused_s = 0;

    switch (event->type) {

    case EVT_FOCUS_DONE:
        paused_s = fs_paused_seconds(fs);
        break;

    case EVT_TASK_DONE:
    case EVT_BREAK_DUE:
    case EVT_BREAK_DONE:
        break;

    default:
        return;
    }

    fd_err_t err = sync_mqtt_queue_event(
        event,
        utc_now(),
        paused_s
    );

    if (err != FD_OK) {
        ESP_LOGW(
            TAG,
            "Cannot queue MQTT event: type=%d err=%d",
            (int)event->type,
            (int)err
        );
    }
}

/* UI просить старт цілі за id (EVT_FOCUS_START.id != 0). Повертає true, якщо
 * подію можна передавати в fs_handle_event. Кожна причина відмови має
 * власне повідомлення в лозі. */
static bool prepare_goal_start(focus_session_t *fs, const event_t *in)
{
    const schedule_t *cur = ts_schedule(&s_ts);
    const goal_t *g = NULL;

    for (uint8_t i = 0; i < cur->goal_count; i++) {
        if (cur->goals[i].id == in->id) {
            g = &cur->goals[i];
            break;
        }
    }

    if (!g) {
        ESP_LOGW(TAG, "focus start refused: goal id=%u is not in schedule "
                 "(version=%lu, goals=%u)", (unsigned)in->id,
                 (unsigned long)ts_schedule_version(&s_ts),
                 (unsigned)cur->goal_count);
        return false;
    }
    if (g->minutes == 0) {
        ESP_LOGW(TAG, "focus start refused: goal id=%u has duration 0 min",
                 (unsigned)g->id);
        return false;
    }

    fs_state_t st = fs_state(fs);

    if (st == FS_RUNNING || st == FS_PAUSED || st == FS_SUSPENDED) {
        const goal_t *cur_goal = fs_goal(fs);

        if (cur_goal && cur_goal->id == g->id) {
            ESP_LOGI(TAG, "focus start: goal id=%u is already %s, "
                     "button acts as pause/resume", (unsigned)g->id,
                     fs_state_name(st));
            return true;
        }
        ESP_LOGW(TAG, "focus start refused: another session is %s "
                 "(goal id=%u, %us left), requested goal id=%u",
                 fs_state_name(st), (unsigned)(cur_goal ? cur_goal->id : 0),
                 (unsigned)fs_remaining_seconds(fs), (unsigned)g->id);
        return false;
    }

    if (!fs_select_goal(fs, g)) {
        ESP_LOGW(TAG, "focus start refused: fs_select_goal failed "
                 "(goal id=%u, session state=%s)", (unsigned)g->id,
                 fs_state_name(st));
        return false;
    }
    return true;
}

/* Синхронізація арбітра з актуальним станом focus_session,
 * зокрема після відновлення сесії з NVS. */
static void sync_arbiter_session(const focus_session_t *fs)
{
    arb_focus_t state = ARB_FOCUS_NONE;
    switch (fs_state(fs)) {
    case FS_RUNNING:   state = ARB_FOCUS_RUNNING; break;
    case FS_PAUSED:    state = ARB_FOCUS_PAUSED; break;
    case FS_SUSPENDED: state = ARB_FOCUS_SUSPENDED; break;
    default: break;
    }
    const goal_t *g = fs_goal(fs);
    ui_cmd_t cmd;
    if (arb_sync_focus(&s_arb, state, g ? g->id : 0,
                       g ? g->title : NULL, fs->total_s,
                       fs_remaining_seconds(fs), &cmd)) {
        post_ui_cmd(&cmd);
    }
}

static void handle_input(
    const event_t *in,
    sitting_monitor_t *sm,
    focus_session_t *fs
)
{
    event_t out;

    ESP_LOGI(
        TAG,
        "logic in: type=%d id=%d value=%d",
        (int)in->type,
        (int)in->id,
        (int)in->value
    );

    /* Старт цілі за id: якщо його відхилено, подію далі не передаємо.
     * Інакше вона спрацювала б як пауза/продовження ЧУЖОЇ сесії. */
    if (in->type == EVT_FOCUS_START && in->id != 0 &&
        !prepare_goal_start(fs, in)) {
        sync_arbiter_session(fs);
        ui_cmd_t current;
        if (arb_current(&s_arb, &current)) {
            post_ui_cmd(&current);
        }
        return;
    }

    sm_handle_event(sm, in);

    if (fs_handle_event(fs, in, &out)) {
        emit(&out);
        publish_logic_event(&out, fs);
    }

    if (ts_handle_event(&s_ts, in, &out)) {
        emit(&out);
        publish_logic_event(&out, fs);
    }

    /* Подія повернення людини передається арбітру напряму. */
    if (in->type == EVT_PRESENCE_BACK) {
        ui_cmd_t cmd;

        if (arb_handle_event(&s_arb, in, &cmd)) {
            post_ui_cmd(&cmd);
        }
    }
    sync_arbiter_session(fs);
}

static void handle_tick(
    uint32_t dt_s,
    sitting_monitor_t *sm,
    focus_session_t *fs
)
{
    event_t out;
    fd_time_us_t now_us = esp_timer_get_time();

    if (sm_tick(sm, dt_s, now_us, &out)) {
        emit(&out);
        publish_logic_event(&out, fs);
    }

    if (fs_tick(fs, dt_s, now_us, &out)) {
        emit(&out);
        publish_logic_event(&out, fs);
    }

    if (ts_tick(
            &s_ts,
            dt_s,
            utc_now(),
            now_us,
            &out
        )) {
        emit(&out);
        publish_logic_event(&out, fs);
    }

    ui_cmd_t cmd;

    sync_arbiter_session(fs);
    if (arb_tick(&s_arb, dt_s, &cmd)) {
        post_ui_cmd(&cmd);
    }

    /* B8: збереження стану в NVS. */
    // TEMP_DIAG: storage processing time
    int64_t storage_start_us = esp_timer_get_time();

    uint32_t saved = fd_saver_tick(
        &s_saver,
        dt_s,
        sm,
        fs,
        &s_ts
    );

    int64_t storage_us = esp_timer_get_time() - storage_start_us;

    if (storage_us > s_diag.storage_max) {
        s_diag.storage_max = storage_us;
    }

    if (saved & FD_SAVE_RT) {
        ESP_LOGI(
            TAG,
            "storage: runtime saved (#%u)",
            (unsigned)s_saver.writes_rt
        );
    }

    if (saved & FD_SAVE_SCHED) {
        ESP_LOGI(
            TAG,
            "storage: schedule saved (#%u)",
            (unsigned)s_saver.writes_sched
        );
    }

    if (saved & FD_SAVE_ERR) {
        ESP_LOGW(
            TAG,
            "storage: write failed (errors=%u)",
            (unsigned)s_saver.write_errors
        );
    }
}

static void logic_task(void *arg)
{
    (void)arg;

    sitting_monitor_t sm;
    focus_session_t fs;

    sm_init(&sm, &s_cfg);
    fs_init(&fs, &s_cfg);
    ts_init(&s_ts, &s_cfg);
    arb_init(&s_arb);

    /* B8: відновлення стану після перезапуску. */
    fd_kv_t kv;

    if (storage_nvs_open(&kv) == FD_OK) {
        fd_saver_init(&s_saver, &kv, &s_cfg);

        uint32_t r = fd_saver_restore(
            &s_saver,
            &sm,
            &fs,
            &s_ts
        );

        ESP_LOGI(
            TAG,
            "storage: restore=0x%x "
            "(1=schedule 2=runtime 4=corrupt) "
            "sm=%s sit=%us fs=%s rem=%us sched_v=%u",
            (unsigned)r,
            sm_state_name(sm_state(&sm)),
            (unsigned)sm_sit_seconds(&sm),
            fs_state_name(fs_state(&fs)),
            (unsigned)fs_remaining_seconds(&fs),
            (unsigned)ts_schedule_version(&s_ts)
        );

        if (r & FD_REST_SCHED) {
            ui_cmd_t cmd;

            const schedule_t *cur =
                ts_schedule(&s_ts);

            if (arb_sync_tasks(
                    &s_arb,
                    cur->tasks,
                    cur->task_count,
                    &cmd
                )) {
                post_ui_cmd(&cmd);
            }

            publish_goals();
        }

        sync_arbiter_session(&fs);
        const goal_t *g = fs_goal(&fs);
        fs_state_t st = fs_state(&fs);
        if (g && (st == FS_RUNNING || st == FS_PAUSED || st == FS_SUSPENDED)) {
            ESP_LOGI(TAG, "storage: session goal id=%u %s, %us left",
                     (unsigned)g->id, fs_state_name(st),
                     (unsigned)fs_remaining_seconds(&fs));
        }
    } else {
        ESP_LOGE(
            TAG,
            "storage: NVS unavailable, "
            "running without persistence"
        );

        fd_saver_init(
            &s_saver,
            &(fd_kv_t){0},
            &s_cfg
        );
    }

#if FD_SIM_DEMO
    /* Демо-розклад: задача через 30 с після старту.
     * Лише якщо після відновлення розкладу ще нема. */
    if (ts_schedule_version(&s_ts) < 2) {
        static schedule_t demo;

        memset(&demo, 0, sizeof(demo));

        demo.schedule_version = 2;
        demo.goal_count = 2;
        demo.goals[0].id = 1;
        strncpy(demo.goals[0].title, "Demo focus", FD_TEXT_MAX - 1);
        demo.goals[0].minutes = 2;
        demo.goals[1].id = 2;
        strncpy(demo.goals[1].title, "Second goal", FD_TEXT_MAX - 1);
        demo.goals[1].minutes = 25;
        demo.task_count = 1;
        demo.tasks[0].id = 2;
        demo.tasks[0].time_utc = FD_SIM_UTC_BASE + 30;

        strncpy(
            demo.tasks[0].text,
            "Demo task",
            FD_TEXT_MAX - 1
        );

        (void)apply_schedule(&demo);
    }
#endif

    /* C7: передаємо MQTT поточну версію розкладу,
     * зокрема відновлену з NVS. */
    sync_mqtt_set_schedule_version(
        ts_schedule_version(&s_ts)
    );

    atomic_store(&s_logic_ready, true);

    uint32_t last_tick_ms = now_ms();
    uint32_t last_diag_ms = last_tick_ms;

    for (;;) {

        flush_ui_cmd();

        /* C7: обробка отриманих MQTT-розкладів. */
        process_mqtt_schedules();

        uint32_t elapsed =
            now_ms() - last_tick_ms;

        uint32_t wait_ms =
            (elapsed >= 1000u)
            ? 0u
            : (1000u - elapsed);

        if (wait_ms > 0u && wait_ms < 10u) {
            wait_ms = 10u;
        }

        event_t in;

        if (event_bus_receive(&in, wait_ms) == FD_OK) {
            // TEMP_DIAG: event delivery latency
            int64_t start_us = esp_timer_get_time();
            int64_t latency_us = start_us - in.ts_us;

            handle_input(&in, &sm, &fs);

            int64_t processing_us =
                esp_timer_get_time() - start_us;

            diag_record_event(latency_us, processing_us);
        }

        elapsed = now_ms() - last_tick_ms;

        if (elapsed >= 1000u) {
            uint32_t dt_s = elapsed / 1000u;

            last_tick_ms += dt_s * 1000u;

            handle_tick(dt_s, &sm, &fs);
        }

        flush_ui_cmd();

        app_heartbeat(FD_HB_LOGIC);
        /* TEMP_DIAG: report every 10 seconds */
        if ((uint32_t)(now_ms() - last_diag_ms) >= 10000u) {
            last_diag_ms = now_ms();
            diag_report();
        }

        static uint32_t last_wm_ms;

        if ((uint32_t)(now_ms() - last_wm_ms) >= 60000u) {
            last_wm_ms = now_ms();

            ESP_LOGI(
                TAG,
                "logic stack free min: %u bytes",
                (unsigned)uxTaskGetStackHighWaterMark(NULL)
            );
        }
    }
}

/* ------------------------------------------------------------------ */
/* Presence Task: радар LD2410C -> парсер -> фільтр -> події            */
/* ------------------------------------------------------------------ */

#define RADAR_SENSOR_TIMEOUT_MS 3000u
#define RADAR_SWAP_AFTER_MS     5000u

static ld2410_parser_t s_parser;
static presence_filter_t s_pf;

static void post_event(const event_t *e)
{
    (void)event_bus_post(e, 0);
}

#if FD_SIM_PRESENCE

/* Присутність без радара: сценарій повторюється кожні 40 с. */
static const evg_step_t k_sim_presence[] = {
    { 3, EVG_BACK, 0 },
    { 23, EVG_LOST, 0 },
};

static void presence_task(void *arg)
{
    (void)arg;

    ESP_LOGW(TAG, "presence: SIMULATED (no radar)");

    evg_t gen;

    (void)evg_init(
        &gen,
        k_sim_presence,
        sizeof k_sim_presence / sizeof k_sim_presence[0],
        40
    );

    for (uint32_t sec = 0;; sec++) {
        app_heartbeat(FD_HB_PRESENCE);

        evg_step_t step;

        while (evg_poll(&gen, sec, &step)) {
            event_t ev;

            if (evg_to_event(
                    &step,
                    esp_timer_get_time(),
                    &ev
                )) {
                post_event(&ev);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

#else

static void presence_task(void *arg)
{
    (void)arg;

    int rx = PRESENCE_PIN_RX;
    int tx = PRESENCE_PIN_TX;

    ld2410_init(&s_parser);

    pf_init(
        &s_pf,
        &s_cfg,
        RADAR_SENSOR_TIMEOUT_MS,
        now_ms()
    );

    if (presence_hw_init(rx, tx) != FD_OK) {
        ESP_LOGE(TAG, "presence: UART init failed");

        event_t e = {
            .type = EVT_SYSTEM_ERROR,
            .value = (int32_t)FD_ERR_SENSOR
        };

        post_event(&e);

        for (;;) {
            app_heartbeat(FD_HB_PRESENCE);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }

    ESP_LOGI(
        TAG,
        "presence: radar driver started "
        "(RX=GPIO%d TX=GPIO%d)",
        rx,
        tx
    );

    uint8_t buf[64];
    ld2410_frame_t fr = {0};

    uint32_t last_log_ms = now_ms();
    uint32_t last_swap_ms = now_ms();

    for (;;) {
        int n = presence_hw_read(
            buf,
            sizeof buf,
            100
        );

        uint32_t t = now_ms();

        event_t ev;

        for (int i = 0; i < n; i++) {
            if (ld2410_feed(
                    &s_parser,
                    buf[i],
                    &fr
                )) {

                if (pf_sample(
                        &s_pf,
                        ld2410_present_within(
                            &fr,
                            PRESENCE_MAX_DIST_CM
                        ),
                        t,
                        &ev
                    )) {

                    ESP_LOGI(
                        TAG,
                        "presence: %s",
                        ev.type == EVT_PRESENCE_BACK
                            ? "BACK"
                            : "LOST"
                    );

                    post_event(&ev);
                }
            }
        }

        if (pf_tick(&s_pf, t, &ev)) {
            ESP_LOGW(
                TAG,
                "presence: radar silent for %u ms",
                RADAR_SENSOR_TIMEOUT_MS
            );

            post_event(&ev);
        }

        /* Якщо немає коректних кадрів,
         * перевіряємо варіант із переставленими RX/TX. */
        if (s_parser.frames_ok == 0 &&
            (uint32_t)(t - last_swap_ms) >=
                RADAR_SWAP_AFTER_MS) {

            int tmp = rx;
            rx = tx;
            tx = tmp;

            ESP_LOGW(
                TAG,
                "presence: no frames, swapping pins "
                "-> RX=GPIO%d TX=GPIO%d",
                rx,
                tx
            );

            (void)presence_hw_init(rx, tx);

            ld2410_init(&s_parser);

            last_swap_ms = t;
        }

        if ((uint32_t)(t - last_log_ms) >= 1000u) {
            last_log_ms = t;

            ESP_LOGI(
                TAG,
                "radar: frames=%u bad=%u skipped=%u "
                "raw=%d state=%d det=%ucm "
                "mov=%ucm/%u still=%ucm/%u "
                "| stable=%s sensor=%s",
                (unsigned)s_parser.frames_ok,
                (unsigned)s_parser.frames_bad,
                (unsigned)s_parser.bytes_skipped,
                (int)ld2410_present_within(
                    &fr,
                    PRESENCE_MAX_DIST_CM
                ),
                (int)fr.target_state,
                (unsigned)fr.detect_cm,
                (unsigned)fr.moving_cm,
                (unsigned)fr.moving_energy,
                (unsigned)fr.still_cm,
                (unsigned)fr.still_energy,
                pf_present(&s_pf)
                    ? "PRESENT"
                    : "ABSENT",
                pf_sensor_ok(&s_pf)
                    ? "ok"
                    : "SILENT"
            );
        }

        app_heartbeat(FD_HB_PRESENCE);
    }
}

#endif

#if FD_SIM_DEMO

/* Демо кнопок: «бачу» на 100-й с,
 * «виконано» на 110-й с. */
static const evg_step_t k_sim_buttons[] = {
    { 100, EVG_SEEN, 0 },
    { 110, EVG_DONE, 0 },
};

static void demo_task(void *arg)
{
    (void)arg;

    evg_t gen;

    (void)evg_init(
        &gen,
        k_sim_buttons,
#if FD_SIM_AUTOBTN
        sizeof k_sim_buttons / sizeof k_sim_buttons[0],
#else
        0,
#endif
        0
    );

    for (uint32_t sec = 0;; sec++) {
        evg_step_t step;

        while (evg_poll(&gen, sec, &step)) {
            event_t ev;

            if (evg_to_event(
                    &step,
                    esp_timer_get_time(),
                    &ev
                )) {
                post_event(&ev);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

#endif

/* ------------------------------------------------------------------ */
/* UI Task                                                            */
/* ------------------------------------------------------------------ */

/* Поки немає драйверів A (дисплей C1, кільце C3, звук C4), «залізо» — лог:
 * екран малюється рамкою в консолі. Заміна на справжнє: заповнити ui_hw_t
 * своїми display/ring/sound і передати в ui_ctrl_init замість ui_hw_log_init. */
static const char *TAG_UI = "ui";
static ui_hw_t     s_ui_hw;
static ui_hw_log_t s_ui_hwlog;
static ui_ctrl_t   s_ui;

static void ui_log_sink(void *ctx, const char *line)
{
    (void)ctx;
    ESP_LOGI(TAG_UI, "%s", line);
}

/* Для драйвера кнопок (C4): input = ui_input_t (1 NEXT, 2 SELECT, 3 LONG).
 * Можна викликати з будь-якої задачі. */
fd_err_t app_ui_input(uint8_t input)
{
    if (!s_q_btn) return FD_ERR_STATE;
    return xQueueSend(s_q_btn, &input, 0) == pdTRUE ? FD_OK : FD_ERR_QUEUE_FULL;
}

static int16_t clock_minutes(void)
{
    fd_unix_t u = utc_now();

    /* TODO: місцевий час = UTC + tz_offset з розкладу; поки показуємо UTC. */
    return u < 0 ? (int16_t)-1 : (int16_t)((u / 60) % 1440);
}

/* Звук: лог-рядок (як раніше) + справжній зумер. */
static void (*s_ui_hw_log_sound)(void *ctx, sound_t s);
static void ui_sound(void *ctx, sound_t snd)
{
    if (s_ui_hw_log_sound) s_ui_hw_log_sound(ctx, snd);
    buzzer_play(snd);
}

/* Кнопки/енкодер -> черга UI Task (код збігається з ui_input_t). */
static void on_input(uint8_t code)
{
    (void)app_ui_input(code);
}

static void ui_task(void *arg)
{
    (void)arg;
    ui_hw_log_init(&s_ui_hw, &s_ui_hwlog, ui_log_sink, NULL);   /* кільце, звук і запасний екран */
    if (ui_hw_lcd_init(&s_ui_hw)) {
        ESP_LOGI(TAG_UI, "screen: ST7789 display");
    } else {
        ESP_LOGW(TAG_UI, "screen: no display, frames go to the log");
    }
    if (buzzer_init() == ESP_OK) {
        s_ui_hw_log_sound = s_ui_hw.sound;
        s_ui_hw.sound = ui_sound;
    } else {
        ESP_LOGW(TAG_UI, "buzzer init failed: sounds go to the log only");
    }
    ui_ctrl_init(&s_ui, &s_ui_hw);
    if (input_init(on_input) != ESP_OK) {
        ESP_LOGW(TAG_UI, "input init failed: no encoder/buttons");
    }

    uint32_t goals_ver = 0;
    uint32_t last_tick_ms = now_ms();

    for (;;) {
        ui_cmd_t cmd;

        if (event_bus_receive_ui(&cmd, 100) == FD_OK) {
            ESP_LOGI(TAG_UI, "cmd: screen=%d ring=%d sound=%d value=%d",
                     (int)cmd.screen, (int)cmd.ring_mode,
                     (int)cmd.sound, (int)cmd.value);
            ui_ctrl_command(&s_ui, &cmd);
        }

        uint8_t b;

        while (s_q_btn && xQueueReceive(s_q_btn, &b, 0) == pdTRUE) {
            event_t ev;

            if (ui_ctrl_input(&s_ui, (ui_input_t)b, &ev)) {
                ESP_LOGI(TAG_UI, "button -> event type=%d id=%u",
                         (int)ev.type, (unsigned)ev.id);
                post_event(&ev);
            }
        }

        if (s_goalsnap.mtx && xSemaphoreTake(s_goalsnap.mtx, 0) == pdTRUE) {
            if (s_goalsnap.ver != goals_ver) {
                goals_ver = s_goalsnap.ver;
                ui_ctrl_set_goals(&s_ui, s_goalsnap.goals, s_goalsnap.count);
            }
            xSemaphoreGive(s_goalsnap.mtx);
        }

        uint32_t elapsed = now_ms() - last_tick_ms;

        if (elapsed >= 1000u) {
            uint32_t dt_s = elapsed / 1000u;

            last_tick_ms += dt_s * 1000u;
            ui_ctrl_tick(&s_ui, dt_s, clock_minutes());
        }

        ui_ctrl_render(&s_ui);
        app_heartbeat(FD_HB_UI);
    }
}

/* ------------------------------------------------------------------ */
/* Sync Task: Wi-Fi, SNTP та MQTT (C6/C7)                              */
/* ------------------------------------------------------------------ */

static void sync_task(void *arg)
{
    (void)arg;

    while (!atomic_load(&s_logic_ready)) {
        app_heartbeat(FD_HB_SYNC);

        vTaskDelay(pdMS_TO_TICKS(100));
    }

    app_heartbeat(FD_HB_SYNC);

    esp_err_t wifi_err = sync_wifi_init();

    if (wifi_err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "Wi-Fi unavailable: %s",
            esp_err_to_name(wifi_err)
        );
    }

    esp_err_t time_err = sync_time_init();

    if (time_err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "Time init failed: %s",
            esp_err_to_name(time_err)
        );
    }

    esp_err_t mqtt_err = sync_mqtt_init();

    if (mqtt_err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "MQTT init failed: %s",
            esp_err_to_name(mqtt_err)
        );
    }

    for (;;) {
        sync_wifi_poll();
        sync_time_poll();
        sync_mqtt_poll();

        app_heartbeat(FD_HB_SYNC);

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

/* ------------------------------------------------------------------ */
/* Monitor Task: heartbeat і перезавантаження при зависанні            */
/* ------------------------------------------------------------------ */

static void monitor_task(void *arg)
{
    (void)arg;

    fd_wd_t wd;

    fd_wd_init(&wd, FD_WD_GRACE_MS);

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));

        uint32_t now = now_ms();

        uint32_t stale =
            fd_hb_stale(&s_hb, now);

        switch (fd_wd_step(&wd, stale, now)) {

        case FD_WD_STALE_NEW:

            ESP_LOGE(
                TAG,
                "watchdog: tasks silent, mask=0x%x "
                "(1=presence 2=logic 4=ui 8=sync)",
                (unsigned)stale
            );

            post_simple(
                EVT_SYSTEM_ERROR,
                (int32_t)stale
            );

            break;

        case FD_WD_RESTART:

            ESP_LOGE(
                TAG,
                "watchdog: still silent, mask=0x%x, restarting",
                (unsigned)stale
            );

            vTaskDelay(pdMS_TO_TICKS(100));

            esp_restart();

            break;

        case FD_WD_STALE_WAIT:
        case FD_WD_OK:
        default:
            break;
        }
    }
}

/* ------------------------------------------------------------------ */

static bool spawn(
    TaskFunction_t fn,
    const char *name,
    uint32_t stack_bytes,
    UBaseType_t prio,
    BaseType_t core
)
{
    if (xTaskCreatePinnedToCore(
            fn,
            name,
            stack_bytes,
            NULL,
            prio,
            NULL,
            core
        ) != pdPASS) {

        ESP_LOGE(
            TAG,
            "cannot create task %s",
            name
        );

        return false;
    }

    return true;
}

fd_err_t app_tasks_start(void)
{
    fd_err_t err = event_bus_init();

    if (err != FD_OK) {
        return err;
    }

    s_goalsnap.mtx = xSemaphoreCreateMutex();
    s_q_btn = xQueueCreate(8, sizeof(uint8_t));
    if (!s_goalsnap.mtx || !s_q_btn) {
        return FD_ERR_NO_MEM;
    }

    s_cfg = fd_config_default();
    /* Повернення до столу: відлік продовжується, лише коли людина
     * безперервно присутня 10 с (типово 2 с: занадто швидко). */
    s_cfg.presence_back_debounce_s = 10;

    fd_hb_init(
        &s_hb,
        FD_HB_TIMEOUT_MS,
        now_ms()
    );

    bool ok =
        spawn(
            logic_task,
            "logic",
            LOGIC_STACK_BYTES,
            FD_PRIO_LOGIC,
            FD_CORE_APP
        ) &&
        spawn(
            ui_task,
            "ui",
            UI_STACK_BYTES,
            FD_PRIO_UI,
            FD_CORE_APP
        ) &&
        spawn(
            presence_task,
            "presence",
            4096,
            FD_PRIO_PRESENCE,
            FD_CORE_APP
        ) &&
        spawn(
            sync_task,
            "sync",
            FD_STACK_SYNC,
            FD_PRIO_SYNC,
            FD_CORE_SYNC
        ) &&
        spawn(
            monitor_task,
            "monitor",
            FD_STACK_MONITOR,
            FD_PRIO_MONITOR,
            tskNO_AFFINITY
        );

#if FD_SIM_DEMO
    if (ok) {
        ok = spawn(
            demo_task,
            "demo",
            2048,
            2,
            FD_CORE_APP
        );
    }
#endif

    return ok ? FD_OK : FD_ERR_NO_MEM;
}