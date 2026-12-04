#include "sync_mqtt.h"
#include "sync_protocol.h"
#include "sync_wifi.h"
#include "sync_time.h"

#include <stdio.h>
#include <string.h>
#include <stdatomic.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "mqtt_client.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define MQTT_SUBSCRIBE_RETRY_MS 5000
#define MQTT_STATUS_INTERVAL_MS 30000

static const char *TAG = "sync_mqtt";

typedef struct {
    event_t event;
    fd_unix_t utc;
    uint32_t paused_s;
} mqtt_event_t;

static esp_mqtt_client_handle_t s_client = NULL;

static QueueHandle_t s_schedule_queue = NULL;
static QueueHandle_t s_ack_queue = NULL;
static QueueHandle_t s_event_queue = NULL;

static atomic_bool s_ready = false;
static atomic_bool s_connected = false;

static atomic_uint_least32_t s_schedule_version = 0;
static atomic_uint_least32_t s_connection_generation = 0;

static bool s_started = false;

static char s_client_id[96];
static char s_topic_schedule[128];
static char s_topic_ack[128];
static char s_topic_event[128];
static char s_topic_status[128];

static char s_rx_buffer[SYNC_MAX_PAYLOAD + 1];
static size_t s_rx_expected = 0;
static size_t s_rx_received = 0;
static bool s_rx_active = false;

static void reset_rx(void)
{
    s_rx_expected = 0;
    s_rx_received = 0;
    s_rx_active = false;
}

static void delete_queues(void)
{
    if (s_schedule_queue) {
        vQueueDelete(s_schedule_queue);
        s_schedule_queue = NULL;
    }

    if (s_ack_queue) {
        vQueueDelete(s_ack_queue);
        s_ack_queue = NULL;
    }

    if (s_event_queue) {
        vQueueDelete(s_event_queue);
        s_event_queue = NULL;
    }
}

static esp_err_t create_queues(void)
{
    s_schedule_queue = xQueueCreate(
        SYNC_MQTT_SCHEDULE_QUEUE_LEN,
        sizeof(schedule_t)
    );

    s_ack_queue = xQueueCreate(
        SYNC_MQTT_ACK_QUEUE_LEN,
        sizeof(uint32_t)
    );

    s_event_queue = xQueueCreate(
        SYNC_MQTT_EVENT_QUEUE_LEN,
        sizeof(mqtt_event_t)
    );

    if (!s_schedule_queue ||
        !s_ack_queue ||
        !s_event_queue) {

        delete_queues();

        ESP_LOGE(TAG, "Cannot create MQTT queues");

        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

bool sync_mqtt_is_connected(void)
{
    return atomic_load(&s_connected);
}

void sync_mqtt_set_schedule_version(
    uint32_t version
)
{
    atomic_store(&s_schedule_version, version);
}

bool sync_mqtt_receive_schedule(
    schedule_t *out
)
{
    if (!out || !atomic_load(&s_ready)) {
        return false;
    }

    return xQueueReceive(
        s_schedule_queue,
        out,
        0
    ) == pdTRUE;
}

fd_err_t sync_mqtt_queue_ack(
    uint32_t version
)
{
    if (version == 0) {
        return FD_ERR_INVALID_ARG;
    }

    if (!atomic_load(&s_ready)) {
        return FD_ERR_STATE;
    }

    if (xQueueSend(
            s_ack_queue,
            &version,
            0
        ) != pdTRUE) {

        ESP_LOGW(TAG, "ACK queue full");

        return FD_ERR_QUEUE_FULL;
    }

    return FD_OK;
}

fd_err_t sync_mqtt_queue_event(
    const event_t *event,
    fd_unix_t utc,
    uint32_t paused_s
)
{
    if (!event) {
        return FD_ERR_INVALID_ARG;
    }

    if (!atomic_load(&s_ready)) {
        return FD_ERR_STATE;
    }

    switch (event->type) {
    case EVT_FOCUS_DONE:
    case EVT_TASK_DONE:
    case EVT_BREAK_DUE:
    case EVT_BREAK_DONE:
        break;

    default:
        return FD_ERR_INVALID_ARG;
    }

    mqtt_event_t item = {
        .event = *event,
        .utc = utc,
        .paused_s = paused_s
    };

    if (xQueueSend(
            s_event_queue,
            &item,
            0
        ) != pdTRUE) {

        ESP_LOGW(TAG, "MQTT event queue full");

        return FD_ERR_QUEUE_FULL;
    }

    return FD_OK;
}

static void handle_schedule_data(
    esp_mqtt_event_handle_t event
)
{
    if (!event ||
        event->total_data_len <= 0 ||
        event->total_data_len > SYNC_MAX_PAYLOAD ||
        event->current_data_offset < 0 ||
        event->data_len < 0) {

        reset_rx();
        return;
    }

    size_t total = (size_t)event->total_data_len;
    size_t offset = (size_t)event->current_data_offset;
    size_t length = (size_t)event->data_len;

    if (offset == 0) {
        reset_rx();

        size_t topic_len = strlen(s_topic_schedule);

        if (!event->topic ||
            event->topic_len != (int)topic_len ||
            memcmp(
                event->topic,
                s_topic_schedule,
                topic_len
            ) != 0) {
            return;
        }

        s_rx_expected = total;
        s_rx_active = true;
    }

    if (!s_rx_active ||
        total != s_rx_expected ||
        offset != s_rx_received ||
        offset > total ||
        length > total - offset ||
        (length > 0 && !event->data)) {

        ESP_LOGW(TAG, "Invalid MQTT fragment");

        reset_rx();
        return;
    }

    if (length > 0) {
        memcpy(
            s_rx_buffer + offset,
            event->data,
            length
        );
    }

    s_rx_received += length;

    if (s_rx_received != s_rx_expected) {
        return;
    }

    s_rx_buffer[s_rx_received] = '\0';

    schedule_t schedule;

    fd_err_t result = sync_protocol_parse_schedule(
        s_rx_buffer,
        s_rx_received,
        &schedule
    );

    reset_rx();

    if (result != FD_OK) {
        ESP_LOGW(TAG, "Invalid schedule rejected");
        return;
    }

    if (xQueueSend(
            s_schedule_queue,
            &schedule,
            0
        ) != pdTRUE) {

        ESP_LOGW(TAG, "Schedule queue full");
        return;
    }

    ESP_LOGI(
        TAG,
        "Schedule received: version=%lu, goals=%u, tasks=%u",
        (unsigned long)schedule.schedule_version,
        (unsigned)schedule.goal_count,
        (unsigned)schedule.task_count
    );
}

static void mqtt_event_handler(
    void *handler_args,
    esp_event_base_t base,
    int32_t event_id,
    void *event_data
)
{
    (void)handler_args;
    (void)base;

    esp_mqtt_event_handle_t event = event_data;

    if (!event) {
        return;
    }

    switch ((esp_mqtt_event_id_t)event_id) {

    case MQTT_EVENT_CONNECTED:

        reset_rx();

        atomic_fetch_add(
            &s_connection_generation,
            1
        );

        atomic_store(&s_connected, true);

        ESP_LOGI(TAG, "MQTT connected");

        break;

    case MQTT_EVENT_DISCONNECTED:

        atomic_store(&s_connected, false);

        reset_rx();

        ESP_LOGW(TAG, "MQTT disconnected");

        break;

    case MQTT_EVENT_SUBSCRIBED:

        ESP_LOGI(
            TAG,
            "MQTT SUBACK received: msg_id=%d",
            event->msg_id
        );

        break;

    case MQTT_EVENT_DATA:

        handle_schedule_data(event);

        break;

    case MQTT_EVENT_PUBLISHED:

        ESP_LOGD(
            TAG,
            "MQTT PUBACK: msg_id=%d",
            event->msg_id
        );

        break;

    case MQTT_EVENT_ERROR:

        ESP_LOGE(TAG, "MQTT error");

        if (event->error_handle) {
            ESP_LOGE(
                TAG,
                "Error type: %d",
                (int)event->error_handle->error_type
            );
        }

        break;

    default:
        break;
    }
}

static bool valid_device_id(const char *id)
{
    if (!id || !id[0] || strlen(id) > 64) {
        return false;
    }

    for (const char *p = id; *p; p++) {
        char c = *p;

        if (!((c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') ||
              c == '-' || c == '_')) {
            return false;
        }
    }

    return true;
}

esp_err_t sync_mqtt_init(void)
{
    if (atomic_load(&s_ready)) {
        return ESP_OK;
    }

    const char *device_id = CONFIG_FD_MQTT_DEVICE_ID;
    const char *uri = CONFIG_FD_MQTT_URI;
    const char *username = CONFIG_FD_MQTT_USERNAME;
    const char *password = CONFIG_FD_MQTT_PASSWORD;

    if (!valid_device_id(device_id)) {
        ESP_LOGE(TAG, "Invalid MQTT device ID");
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = create_queues();

    if (err != ESP_OK) {
        return err;
    }

    snprintf(
        s_client_id,
        sizeof(s_client_id),
        "focusdesk-%s",
        device_id
    );

    snprintf(
        s_topic_schedule,
        sizeof(s_topic_schedule),
        "focusdesk/%s/schedule",
        device_id
    );

    snprintf(
        s_topic_ack,
        sizeof(s_topic_ack),
        "focusdesk/%s/ack",
        device_id
    );

    snprintf(
        s_topic_event,
        sizeof(s_topic_event),
        "focusdesk/%s/event",
        device_id
    );

    snprintf(
        s_topic_status,
        sizeof(s_topic_status),
        "focusdesk/%s/status",
        device_id
    );

    if (uri[0] == '\0') {
        ESP_LOGW(
            TAG,
            "MQTT URI is empty; offline mode"
        );

        atomic_store(&s_ready, true);
        return ESP_OK;
    }

    if ((username[0] == '\0') !=
        (password[0] == '\0')) {

        ESP_LOGE(
            TAG,
            "Incomplete MQTT credentials"
        );

        delete_queues();
        return ESP_ERR_INVALID_ARG;
    }

    static const char offline_message[] =
        "{\"state\":\"offline\"}";

    esp_mqtt_client_config_t config = {
        .broker.address.uri = uri,

        .credentials.client_id = s_client_id,

        .credentials.username =
            username[0] ? username : NULL,

        .credentials.authentication.password =
            password[0] ? password : NULL,

        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,

        .session.keepalive =
            CONFIG_FD_MQTT_KEEPALIVE_S,

        .session.disable_clean_session = false,

        .session.last_will.topic = s_topic_status,

        .session.last_will.msg = offline_message,

        .session.last_will.msg_len =
            sizeof(offline_message) - 1,

        .session.last_will.qos = 1,

        .session.last_will.retain = true,

        .network.disable_auto_reconnect = false,

        .network.reconnect_timeout_ms =
            CONFIG_FD_MQTT_RECONNECT_MS,

        .network.timeout_ms = 5000,

        .task.stack_size = 8192,

        .buffer.size = 2048,

        .buffer.out_size = 1024,

        .outbox.limit = 16384
    };

    s_client = esp_mqtt_client_init(&config);

    if (!s_client) {
        delete_queues();

        ESP_LOGE(
            TAG,
            "MQTT client initialization failed"
        );

        return ESP_FAIL;
    }

    err = esp_mqtt_client_register_event(
        s_client,
        MQTT_EVENT_ANY,
        mqtt_event_handler,
        NULL
    );

    if (err != ESP_OK) {
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;

        delete_queues();

        return err;
    }

    atomic_store(&s_ready, true);

    ESP_LOGI(
        TAG,
        "MQTT initialized: device=%s",
        device_id
    );

    return ESP_OK;
}

/* Request subscription from Sync Task. */
static bool subscribe_schedule(void)
{
    if (!s_client ||
        !sync_mqtt_is_connected()) {
        return false;
    }

    int msg_id = esp_mqtt_client_subscribe(
        s_client,
        s_topic_schedule,
        1
    );

    if (msg_id < 0) {
        ESP_LOGW(
            TAG,
            "Schedule subscription failed; will retry"
        );

        return false;
    }

    ESP_LOGI(
        TAG,
        "Subscription requested: %s, msg_id=%d",
        s_topic_schedule,
        msg_id
    );

    return true;
}

static bool publish_json(
    const char *topic,
    const char *json,
    bool retain
)
{
    if (!s_client ||
        !sync_mqtt_is_connected()) {
        return false;
    }

    int msg_id = esp_mqtt_client_enqueue(
        s_client,
        topic,
        json,
        0,
        1,
        retain ? 1 : 0,
        true
    );

    return msg_id >= 0;
}

static bool publish_status(void)
{
    char json[SYNC_MAX_STATUS_JSON];

    const esp_app_desc_t *app =
        esp_app_get_description();

    uint32_t version =
        atomic_load(&s_schedule_version);

    if (!sync_protocol_build_status(
            true,
            app->version,
            esp_get_free_heap_size(),
            version,
            json,
            sizeof(json)
        )) {
        return false;
    }

    return publish_json(
        s_topic_status,
        json,
        true
    );
}

static void process_ack_queue(void)
{
    uint32_t version;
    char json[SYNC_MAX_ACK_JSON];

    for (int i = 0; i < 8; i++) {

        if (xQueuePeek(
                s_ack_queue,
                &version,
                0
            ) != pdTRUE) {
            break;
        }

        if (!sync_protocol_build_ack(
                version,
                json,
                sizeof(json)
            )) {

            xQueueReceive(
                s_ack_queue,
                &version,
                0
            );

            ESP_LOGW(TAG, "Invalid ACK dropped");
            continue;
        }

        if (!publish_json(
                s_topic_ack,
                json,
                false
            )) {
            break;
        }

        xQueueReceive(
            s_ack_queue,
            &version,
            0
        );

        ESP_LOGI(
            TAG,
            "ACK queued: version=%lu",
            (unsigned long)version
        );
    }
}

static void process_event_queue(void)
{
    mqtt_event_t item;
    char json[SYNC_MAX_EVENT_JSON];

    for (int i = 0; i < 8; i++) {

        if (xQueuePeek(
                s_event_queue,
                &item,
                0
            ) != pdTRUE) {
            break;
        }

        if (!sync_protocol_build_event(
                &item.event,
                item.utc,
                item.paused_s,
                json,
                sizeof(json)
            )) {

            xQueueReceive(
                s_event_queue,
                &item,
                0
            );

            ESP_LOGW(TAG, "Invalid event dropped");
            continue;
        }

        if (!publish_json(
                s_topic_event,
                json,
                false
            )) {
            break;
        }

        xQueueReceive(
            s_event_queue,
            &item,
            0
        );

        ESP_LOGI(
            TAG,
            "Event queued: type=%d, id=%u",
            (int)item.event.type,
            (unsigned)item.event.id
        );
    }
}

void sync_mqtt_poll(void)
{
    static uint32_t observed_generation = 0;
    static uint32_t published_version = 0;

    static bool subscription_requested = false;
    static bool subscription_attempted = false;
    static bool status_published = false;

    static TickType_t last_subscribe_tick = 0;
    static TickType_t last_status_tick = 0;

    if (!atomic_load(&s_ready) || !s_client) {
        return;
    }

    if (!s_started) {

        if (!sync_wifi_is_connected()) {
            return;
        }

        esp_err_t err =
            esp_mqtt_client_start(s_client);

        if (err != ESP_OK) {
            ESP_LOGW(
                TAG,
                "MQTT start failed: %s",
                esp_err_to_name(err)
            );

            return;
        }

        s_started = true;

        ESP_LOGI(TAG, "MQTT client started");
    }

    if (!sync_mqtt_is_connected()) {
        return;
    }

    uint32_t generation =
        atomic_load(&s_connection_generation);

    TickType_t now = xTaskGetTickCount();

    /* Detect every new MQTT connection. */
    if (generation != observed_generation) {

        observed_generation = generation;

        subscription_requested = false;
        subscription_attempted = false;
        status_published = false;

        ESP_LOGI(
            TAG,
            "MQTT connection generation=%lu",
            (unsigned long)generation
        );
    }

    /* Retry failed subscription requests. */
    if (!subscription_requested &&
        (!subscription_attempted ||
         now - last_subscribe_tick >=
             pdMS_TO_TICKS(MQTT_SUBSCRIBE_RETRY_MS))) {

        subscription_attempted = true;
        last_subscribe_tick = now;

        subscription_requested =
            subscribe_schedule();
    }

    /* Publish online status after each connection,
     * after schedule updates and periodically. */
    uint32_t version =
        atomic_load(&s_schedule_version);

    if (!status_published ||
        version != published_version ||
        now - last_status_tick >=
            pdMS_TO_TICKS(MQTT_STATUS_INTERVAL_MS)) {

        if (publish_status()) {
            status_published = true;
            published_version = version;
            last_status_tick = now;
        }
    }

    process_ack_queue();
    process_event_queue();
}