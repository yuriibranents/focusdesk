idf_component_register(SRCS "display.c" "font_data.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board
                       PRIV_REQUIRES driver esp_lcd freertos esp_timer)
