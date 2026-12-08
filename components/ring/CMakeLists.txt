idf_component_register(SRCS "ring.c"
                       INCLUDE_DIRS "include"
                       REQUIRES board
                       PRIV_REQUIRES freertos esp_timer)
