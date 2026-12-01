#include "storage_nvs.h"

#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "storage";
#define NS "focusdesk"

static fd_err_t nvs_write(void *ctx, const char *key, const void *data, size_t len)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return FD_ERR_STORAGE;
    esp_err_t e = nvs_set_blob(h, key, data, len);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    if (e != ESP_OK) ESP_LOGW(TAG, "write '%s' failed: %s", key, esp_err_to_name(e));
    return e == ESP_OK ? FD_OK : FD_ERR_STORAGE;
}

static fd_err_t nvs_read(void *ctx, const char *key, void *buf, size_t cap,
                         size_t *out_len)
{
    (void)ctx;
    nvs_handle_t h;
    esp_err_t e = nvs_open(NS, NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_FOUND) return FD_ERR_NOT_FOUND;   /* простору імен ще нема */
    if (e != ESP_OK) return FD_ERR_STORAGE;
    size_t len = cap;
    e = nvs_get_blob(h, key, buf, &len);
    nvs_close(h);
    if (e == ESP_ERR_NVS_NOT_FOUND) return FD_ERR_NOT_FOUND;
    if (e != ESP_OK) return FD_ERR_STORAGE;                    /* зокрема замалий буфер */
    *out_len = len;
    return FD_OK;
}

fd_err_t storage_nvs_open(fd_kv_t *kv)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase (%s)", esp_err_to_name(e));
        if (nvs_flash_erase() != ESP_OK) return FD_ERR_STORAGE;
        e = nvs_flash_init();
    }
    if (e != ESP_OK) return FD_ERR_STORAGE;
    kv->ctx = NULL;
    kv->write = nvs_write;
    kv->read = nvs_read;
    return FD_OK;
}
