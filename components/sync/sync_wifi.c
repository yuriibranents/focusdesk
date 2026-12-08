#include "sync_wifi.h"

#include <string.h>
#include <stdatomic.h>
#include <stdint.h>

#include "sdkconfig.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"

static const char *TAG = "sync_wifi";

static bool s_initialized = false;
static atomic_bool s_started = false;
static atomic_bool s_connected = false;
static atomic_bool s_connecting = false;

static int64_t s_last_attempt_ms = 0;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data)
{
    (void)arg;

    if (event_base == WIFI_EVENT) {

        switch (event_id) {

        case WIFI_EVENT_STA_START:
            atomic_store(&s_started, true);
            ESP_LOGI(TAG, "Wi-Fi station started");
            break;

        case WIFI_EVENT_STA_DISCONNECTED:
            atomic_store(&s_connected, false);
            atomic_store(&s_connecting, false);

            ESP_LOGW(TAG, "Wi-Fi disconnected");
            break;

        case WIFI_EVENT_STA_STOP:
            atomic_store(&s_started, false);
            atomic_store(&s_connected, false);
            atomic_store(&s_connecting, false);
            break;

        default:
            break;
        }
    }

    if (event_base == IP_EVENT &&
        event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t *event =
            (ip_event_got_ip_t *)event_data;

        atomic_store(&s_connected, true);
        atomic_store(&s_connecting, false);

        ESP_LOGI(
            TAG,
            "IP address: " IPSTR,
            IP2STR(&event->ip_info.ip)
        );
    }

    if (event_base == IP_EVENT &&
        event_id == IP_EVENT_STA_LOST_IP) {

        atomic_store(&s_connected, false);
        atomic_store(&s_connecting, false);

        ESP_LOGW(TAG, "IP address lost");

        esp_wifi_disconnect();
    }
}

esp_err_t sync_wifi_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    if (strlen(CONFIG_FD_WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "Wi-Fi SSID not configured");
        return ESP_ERR_INVALID_ARG;
    }

    wifi_config_t wifi_config = {0};

    size_t ssid_len = strlen(CONFIG_FD_WIFI_SSID);
    size_t password_len = strlen(CONFIG_FD_WIFI_PASSWORD);

    if (ssid_len > sizeof(wifi_config.sta.ssid) ||
        password_len > sizeof(wifi_config.sta.password)) {

        ESP_LOGE(TAG, "Invalid Wi-Fi credentials length");
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = nvs_flash_init();

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "NVS init failed: %s",
            esp_err_to_name(err)
        );
        return err;
    }

    err = esp_netif_init();

    if (err != ESP_OK &&
        err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    err = esp_event_loop_create_default();

    if (err != ESP_OK &&
        err != ESP_ERR_INVALID_STATE) {
        return err;
    }

    if (esp_netif_create_default_wifi_sta() == NULL) {
        return ESP_ERR_NO_MEM;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) return err;

    err = esp_event_handler_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) return err;

    err = esp_event_handler_register(
        IP_EVENT,
        ESP_EVENT_ANY_ID,
        wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) return err;

    memcpy(
        wifi_config.sta.ssid,
        CONFIG_FD_WIFI_SSID,
        ssid_len
    );

    memcpy(
        wifi_config.sta.password,
        CONFIG_FD_WIFI_PASSWORD,
        password_len
    );

    wifi_config.sta.threshold.authmode =
        password_len == 0
        ? WIFI_AUTH_OPEN
        : WIFI_AUTH_WPA2_PSK;

    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) return err;

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;

    err = esp_wifi_set_config(
        WIFI_IF_STA,
        &wifi_config
    );

    if (err != ESP_OK) return err;

    err = esp_wifi_start();
    if (err != ESP_OK) return err;

    s_last_attempt_ms = -CONFIG_FD_WIFI_RECONNECT_MS;
    s_initialized = true;

    ESP_LOGI(TAG, "Wi-Fi initialized");

    return ESP_OK;
}

void sync_wifi_poll(void)
{
    if (!s_initialized ||
        !atomic_load(&s_started) ||
        atomic_load(&s_connected)) {
        return;
    }

    int64_t now = now_ms();

    if (atomic_load(&s_connecting)) {

        if (now - s_last_attempt_ms >= 30000) {
            ESP_LOGW(TAG, "Connection attempt timeout");

            esp_wifi_disconnect();
            atomic_store(&s_connecting, false);
            s_last_attempt_ms = now;
        }

        return;
    }

    if (now - s_last_attempt_ms <
        CONFIG_FD_WIFI_RECONNECT_MS) {
        return;
    }

    s_last_attempt_ms = now;

    atomic_store(&s_connecting, true);

    esp_err_t err = esp_wifi_connect();

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Connecting to Wi-Fi...");
    } else {
        atomic_store(&s_connecting, false);

        ESP_LOGW(
            TAG,
            "Connection failed: %s",
            esp_err_to_name(err)
        );
    }
}

bool sync_wifi_is_connected(void)
{
    return atomic_load(&s_connected);
}