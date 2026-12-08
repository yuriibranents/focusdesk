idf_component_register(
    SRCS "app_main.c" "app_tasks.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES
        esp_timer
        nvs_flash
        focusdesk_common
        event_bus
        event_generator
        sitting_monitor
        focus_session
        task_scheduler
        arbiter
        presence
        storage
        sync
        ui
        ui_lcd
        input
        buzzer
)