idf_component_register(
    SRCS
        "sync_wifi.c"
        "sync_time.c"
        "sync_mqtt.c"
        "sync_protocol.c"

    INCLUDE_DIRS
        "include"

    REQUIRES
        focusdesk_common
        esp_wifi
        esp_event
        esp_netif
        nvs_flash
        lwip
        esp_timer
        mqtt
        json
        esp_app_format
)