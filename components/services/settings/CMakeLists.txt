idf_component_register(
    SRCS "settings.c" "settings_nvs.c"
    INCLUDE_DIRS "./include"
    REQUIRES nvs_flash freertos json "event_bus" "dfw-creator-sw"
)
