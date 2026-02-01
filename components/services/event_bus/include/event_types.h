/**
 * @file event_types.h
 * @brief Определения типов событий для централизованной шины событий
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Типы событий в системе
 */
typedef enum {
    // ========== Tag events ==========
    EVT_TAG_DETECTED        = 0x00,  ///< Метка обнаружена
    EVT_TAG_LOST            = 0x01,  ///< Метка потеряна (таймаут)
    EVT_CARD_INSERTED       = 0x02,  ///< Карта вставлена в считыватель
    EVT_CARD_REMOVED        = 0x03,  ///< Карта удалена из считывателя

    // ========== Sensor events ==========
    EVT_SENSOR_VOLTAGE      = 0x04,  ///< Изменение напряжения питания
    EVT_SENSOR_TEMPERATURE  = 0x05,  ///< Изменение температуры
    EVT_SENSOR_GENERIC      = 0x06,  ///< Универсальное событие сенсора

    // ========== Input events ==========
    EVT_INPUT_BUTTON_PRESS  = 0x07,  ///< Кнопка нажата
    EVT_INPUT_BUTTON_RELEASE= 0x08,  ///< Кнопка отпущена
    EVT_INPUT_BUTTON_LONG   = 0x09,  ///< Длинное нажатие кнопки

    // ========== System events ==========
    EVT_SYSTEM_ERROR        = 0x0A,  ///< Ошибка модуля
    EVT_SYSTEM_WARNING      = 0x0B,  ///< Предупреждение
    EVT_SYSTEM_RESTART_REQ  = 0x0C,  ///< Запрос перезагрузки
    EVT_FCT_COMPLETE        = 0x0D,  ///< Завершение самодиагностики
    EVT_OTA_UPDATE_REQ      = 0x0E,  ///< Запрос обновления ПО (OTA)
    // ========== Communication events ==========
    EVT_WIFI_AP_STARTED       = 0x0F,  ///< WiFi AP режим запущен
    EVT_WIFI_AP_STOPPED       = 0x10,  ///< WiFi AP режим остановлен
    EVT_WIFI_CLIENT_CONNECTED = 0x11,  ///< Клиент подключился к AP
    EVT_WIFI_CLIENT_DISCONNECTED = 0x12, ///< Клиент отключился от AP
    EVT_COMM_RS485_RX         = 0x13,  ///< Данные получены по RS485
    EVT_COMM_RS485_TX         = 0x14,  ///< Данные отправлены по RS485

    EVT_SETTINGS_UPDATED     = 0x15,  ///< Настройки изменены
    EVT_SETTINGS_AUTH_USER   = 0x16,  ///< Аутентификация пользователя успешна
    EVT_SETTINGS_AUTH_DEV    = 0x17,  ///< Аутентификация разработчика успешна
    EVT_SETTINGS_AUTH_FAIL   = 0x18,  ///< Аутентификация неудачна
    EVT_SETTINGS_AUTH_IDLE   = 0x19,  ///< Сброс статуса аутентификации

    EVT_TYPE_MAX            = 0x19
} event_type_t;

/**
 * @brief Паттерны LED индикации
 */
typedef enum {
    LED_PATTERN_OFF         = 0,
    LED_PATTERN_ON          = 1,
    LED_PATTERN_BLINK_SLOW  = 2,   ///< ~0.5 Hz
    LED_PATTERN_BLINK_FAST  = 3,   ///< ~2 Hz
    LED_PATTERN_BLINK_1X    = 4,   ///< Одиночная вспышка
    LED_PATTERN_BLINK_2X    = 5,   ///< Двойная вспышка
    LED_PATTERN_BLINK_3X    = 6,   ///< Тройная вспышка
    LED_PATTERN_PULSE       = 7,   ///< Плавное мигание
    LED_PATTERN_RAINBOW     = 8,   ///< Радуга (для RGB)
} led_pattern_t;

/**
 * @brief Идентификаторы модулей системы (для ошибок и статуса)
 */
typedef enum {
    MODULE_CORE         = 0,
    MODULE_MIFARE       = 1,
    MODULE_BLE          = 2,
    MODULE_EMMARINE     = 3,
    MODULE_WIFI         = 4,
    MODULE_WEBSERVER    = 5,
    MODULE_RS485        = 6,
    MODULE_LEDSTRIP     = 7,
    MODULE_BUZZER       = 8,
    MODULE_IO           = 9,
    MODULE_VIN          = 10,
    MODULE_ONEWIRE      = 11,
    MODULE_SETTINGS     = 12,
    MODULE_EVENT_BUS    = 13,
    MODULE_CONSOLE      = 14,
    MODULE_FACTORY      = 15,
    MODULE_MAX
} module_id_t;

// ============ Структуры данных событий ============

/**
 * @brief Данные события метки
 */
typedef struct {
    uint8_t tag;          ///< Полные данные метки
} event_tag_data_t;

/**
 * @brief Данные события напряжения
 */
typedef struct {
    uint32_t voltage_mv;        ///< Напряжение в милливольтах
} event_voltage_data_t;

/**
 * @brief Данные события температуры
 */
typedef struct {
    int8_t sensor_index;        ///< Индекс датчика (-1 = все)
    float celsius;              ///< Температура в Цельсиях
} event_temperature_data_t;

/**
 * @brief Данные события кнопки
 */
typedef struct {
    uint8_t button_index;       ///< Индекс кнопки
    char *name;                  ///< человекочитаемое имя кнопки
    //uint8_t gpio_num;           ///< Номер GPIO
    //uint32_t duration_ms;       ///< Длительность нажатия (для LONG_PRESS)
} event_button_data_t;

/**
 * @brief Данные команды LED
 */
typedef struct {
    //led_pattern_t pattern;      ///< Паттерн индикации
    uint32_t color;             ///< Цвет в формате 0xRRGGBB
    uint32_t duration_ms;       ///< Длительность (0 = бесконечно)
} event_led_data_t;

/**
 * @brief Данные команды реле
 */
typedef struct {
    uint8_t relay_index;        ///< Индекс реле
    bool state;                 ///< Состояние (true = вкл)
    uint32_t duration_ms;       ///< Длительность (0 = постоянно)
} event_relay_data_t;

/**
 * @brief Режим WiFi
 */
typedef enum {
    WIFI_MODE_NONE_EVT = 0,     ///< WiFi выключен
    WIFI_MODE_STA_EVT  = 1,     ///< Режим клиента (STA)
    WIFI_MODE_AP_EVT   = 2,     ///< Режим точки доступа (AP)
    WIFI_MODE_APSTA_EVT = 3,    ///< Смешанный режим
} wifi_mode_evt_t;

/**
 * @brief Данные события WiFi
 */
typedef struct {
    wifi_mode_evt_t mode;       ///< Текущий режим WiFi
    // uint8_t mac[6];             ///< MAC адрес (клиента AP или точки доступа)
    // uint8_t aid;                ///< Association ID (для AP клиентов)
    // uint32_t ip_addr;           ///< IP адрес (network byte order)
    // int8_t rssi;                ///< Уровень сигнала (для STA)
    // char ssid[33];              ///< SSID сети (NUL-terminated)
} event_wifi_data_t;

/**
 * @brief Данные системной ошибки
 */
typedef struct {
    int32_t error_code;         ///< Код ошибки (esp_err_t или свой)
    char message[32];           ///< Краткое сообщение
} event_error_data_t;

/**
 * @brief Данные запроса перезагрузки
 */
typedef struct {
    uint32_t delay_ms;          ///< Задержка перед перезагрузкой (мс)
} event_restart_data_t;

/**
 * @brief Данные модуля настроек
 */
typedef struct {
    // Пусто для будущего расширения
    bool wifi_modified;        ///< Флаг изменения WiFi настроек
    bool settings_modified;   ///< Флаг изменения основных настроек
    bool bletx_modified;   ///< Флаг изменения настроек BLE трансмиттера
    bool blescan_modified;   ///< Флаг изменения настроек BLE сканера

} event_settings_data_t;


/**
 * @brief Универсальная структура события
 */
typedef struct {
    event_type_t type;          ///< Тип события
    module_id_t source;         ///< Модуль-инициатор
    //uint32_t timestamp;         ///< Время события (мс с момента старта)
    
    union {
        event_tag_data_t        tag;
        event_voltage_data_t    voltage;
        event_temperature_data_t temperature;
        event_button_data_t     button;
        event_led_data_t        led;
        event_relay_data_t      relay;
        event_error_data_t      error;
        event_restart_data_t    restart;
        event_wifi_data_t       wifi;
        event_settings_data_t   settings;
        uint8_t                 raw[64];  ///< Сырые данные для расширения
    } data;
} app_event_t;

#ifdef __cplusplus
}
#endif
