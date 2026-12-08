#include "sync_time.h"
#include "sync_wifi.h"

#include <time.h>
#include <stdlib.h>
#include <stdatomic.h>

#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "sync_time";

static bool s_initialized = false;
static bool s_sntp_started = false;

static atomic_bool s_time_valid = false;

static void time_sync_callback(struct timeval *tv)
{
    (void)tv;

    atomic_store(&s_time_valid, true);

    ESP_LOGI(TAG, "UTC time synchronized");
}

esp_err_t sync_time_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    // Часовий пояс України з переходом
    // між зимовим та літнім часом.
    if (setenv(
        "TZ",
        "EET-2EEST,M3.5.0/3,M10.5.0/4",
        1
    ) != 0) {
        return ESP_FAIL;
    }

    tzset();

    s_initialized = true;

    ESP_LOGI(TAG, "Time module initialized");

    return ESP_OK;
}

void sync_time_poll(void)
{
    if (!s_initialized) {
        return;
    }

    if (!sync_wifi_is_connected()) {
        return;
    }

    if (s_sntp_started) {
        return;
    }

    esp_sntp_config_t config =
        ESP_NETIF_SNTP_DEFAULT_CONFIG(
            CONFIG_FD_SNTP_SERVER
        );

    config.sync_cb = time_sync_callback;

    esp_err_t err = esp_netif_sntp_init(&config);

    if (err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "SNTP init failed: %s",
            esp_err_to_name(err)
        );

        return;
    }

    s_sntp_started = true;

    ESP_LOGI(TAG, "Waiting for SNTP synchronization");
}

bool sync_time_is_valid(void)
{
    return atomic_load(&s_time_valid);
}

fd_unix_t sync_time_now(void)
{
    if (!sync_time_is_valid()) {
        return -1;
    }

    return (fd_unix_t)time(NULL);
}