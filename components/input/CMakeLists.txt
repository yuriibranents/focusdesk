idf_component_register(
    SRCS "input_decode.c" "input.c"
    INCLUDE_DIRS "include"
    REQUIRES board
    PRIV_REQUIRES driver esp_timer log)
