idf_component_register(
    SRCS "ui_hw_lcd.c"
    INCLUDE_DIRS "include"
    REQUIRES ui screens display focusdesk_common
    PRIV_REQUIRES log)
