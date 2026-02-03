idf_component_register(
    SRCS "event_defs.c" "event_bus.c"
    INCLUDE_DIRS "./include"
    REQUIRES freertos common esp_timer log
)
