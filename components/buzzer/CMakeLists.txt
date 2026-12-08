idf_component_register(
    SRCS "buzzer_patterns.c" "buzzer.c"
    INCLUDE_DIRS "include"
    REQUIRES focusdesk_common board
    PRIV_REQUIRES driver esp_timer log)
