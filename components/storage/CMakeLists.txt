idf_component_register(SRCS "state_codec.c" "state_saver.c" "storage_nvs.c"
                       INCLUDE_DIRS "include"
                       REQUIRES focusdesk_common sitting_monitor focus_session
                                task_scheduler nvs_flash)
