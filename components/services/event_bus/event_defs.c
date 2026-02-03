/**
 * @file event_defs.c
 * @brief Строковые представления типов событий и модулей
 * 
 * Этот файл содержит таблицы имён для отладки и логирования.
 * Выделен отдельно для синхронизации с enum'ами в event_types.h
 */

#include "event_types.h"
#include <stddef.h>

// ============ Строковые представления типов событий ============

static const char* const s_event_type_names[] = {
    // Tag events
    [EVT_TAG_DETECTED]            = "TAG_DETECTED",
    [EVT_TAG_LOST]                = "TAG_LOST",
    [EVT_CARD_INSERTED]           = "CARD_INSERTED",
    [EVT_CARD_REMOVED]            = "CARD_REMOVED",
    
    // Sensor events
    [EVT_SENSOR_VOLTAGE]          = "SENSOR_VOLTAGE",
    [EVT_SENSOR_TEMPERATURE]      = "SENSOR_TEMPERATURE",
    [EVT_SENSOR_GENERIC]          = "SENSOR_GENERIC",
    
    // Input events
    [EVT_INPUT_BUTTON_PRESS]      = "BUTTON_PRESS",
    [EVT_INPUT_BUTTON_RELEASE]    = "BUTTON_RELEASE",
    [EVT_INPUT_BUTTON_LONG]       = "BUTTON_LONG",
    
    // System events
    [EVT_SYSTEM_ERROR]            = "SYSTEM_ERROR",
    [EVT_SYSTEM_WARNING]          = "SYSTEM_WARNING",
    [EVT_SYSTEM_RESTART_REQ]      = "RESTART_REQ",
    [EVT_FCT_COMPLETE]            = "FCT_COMPLETE",
    [EVT_OTA_UPDATE_REQ]          = "OTA_UPDATE_REQ",
    
    // Communication events
    [EVT_WIFI_AP_STARTED]         = "WIFI_AP_STARTED",
    [EVT_WIFI_AP_STOPPED]         = "WIFI_AP_STOPPED",
    [EVT_WIFI_CLIENT_CONNECTED]   = "WIFI_CLIENT_CONNECTED",
    [EVT_WIFI_CLIENT_DISCONNECTED]= "WIFI_CLIENT_DISCONNECTED",
    [EVT_COMM_RS485_RX]           = "RS485_RX",
    [EVT_COMM_RS485_TX]           = "RS485_TX",
    
    // Settings events
    [EVT_SETTINGS_UPDATED]        = "SETTINGS_UPDATED",
    [EVT_SETTINGS_AUTH_USER]      = "SETTINGS_AUTH_USER",
    [EVT_SETTINGS_AUTH_DEV]       = "SETTINGS_AUTH_DEV",
    [EVT_SETTINGS_AUTH_FAIL]      = "SETTINGS_AUTH_FAIL",
    [EVT_SETTINGS_AUTH_IDLE]      = "SETTINGS_AUTH_IDLE",
};

// ============ Строковые представления модулей ============

static const char* const s_module_names[] = {
    [MODULE_CORE]         = "CORE",
    [MODULE_MIFARE]       = "MIFARE",
    [MODULE_BLE]          = "BLE",
    [MODULE_EMMARINE]     = "EMMARINE",
    [MODULE_WIFI]         = "WIFI",
    [MODULE_WEBSERVER]    = "WEBSERVER",
    [MODULE_RS485]        = "RS485",
    [MODULE_LEDSTRIP]     = "LEDSTRIP",
    [MODULE_BUZZER]       = "BUZZER",
    [MODULE_IO]           = "IO",
    [MODULE_VIN]          = "VIN",
    [MODULE_ONEWIRE]      = "ONEWIRE",
    [MODULE_SETTINGS]     = "SETTINGS",
    [MODULE_EVENT_BUS]    = "EVENT_BUS",
    [MODULE_CONSOLE]      = "CONSOLE",
    [MODULE_FACTORY]      = "FACTORY",
};

// ============ Публичные функции ============

const char* event_bus_type_to_str(event_type_t type)
{
    if (type < sizeof(s_event_type_names) / sizeof(s_event_type_names[0]) 
        && s_event_type_names[type] != NULL) {
        return s_event_type_names[type];
    }
    return "UNKNOWN";
}

const char* event_bus_module_to_str(module_id_t module)
{
    if (module < MODULE_MAX && s_module_names[module] != NULL) {
        return s_module_names[module];
    }
    return "UNKNOWN";
}
