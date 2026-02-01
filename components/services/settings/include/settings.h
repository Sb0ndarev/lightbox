#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define SETTINGS_STRUCTURE_VERSION  (1U)

#define SAVE_TO_FLASH (1U)
#define DONT_SAVE_TO_FLASH (0U)

#define SSID_LEN_MAX    (20)
#define SSID_LEN_MIN    (5)
#define PASS_LEN_MAX    (16)
#define STA_PASS_LEN_MAX    (20)
#define PASS_LEN_MIN    (8)

/**
 * @brief Статус аутентификации пользователя
 */
typedef enum {
    AUTH_STATUS_IDLE = 0,       ///< Не аутентифицирован (начальное состояние)
    AUTH_STATUS_FAIL,           ///< Неудачная попытка аутентификации
    AUTH_STATUS_USER,           ///< Аутентифицирован как пользователь (user password или backup password)
    AUTH_STATUS_DEV,            ///< Аутентифицирован как разработчик (dev password)
} auth_status_t;

typedef struct __attribute__((packed)) {
    uint8_t pswd[PASS_LEN_MAX]; // пароль для доступа к настройкам (19 символов + null-terminator)
} pswd_settings_t;

// ============ WiFi Settings ============
typedef struct __attribute__((packed)) {
    char ap_ssid[SSID_LEN_MAX];
    pswd_settings_t ap_password;
    char sta_ssid[SSID_LEN_MAX];
    char sta_password[STA_PASS_LEN_MAX];
    uint8_t attempts_to_connect; // number of attempts to connect in STA mode
    uint16_t ap_timeout_sec; // time in seconds before AP mode shuts down
    uint8_t auto_connect; // automatically connect in STA mode on startup
    //uint8_t reserved[12]; // allign to 128bit word
} wifi_settings_t;

// ============ BLE Settings ============ 
typedef struct __attribute__((packed)) {
    uint8_t set_id; // protocol version
    uint16_t adv_serviceid; //не относится к понятия сервиса BLE, а служит только для идентификации типа устройства при сканировании (@TODO переименовать) (user hidden)
    uint8_t services_enabled; // маска используемых BLE сервисов (user hidden)
    uint8_t groupid; // идентификатор группы устройств для фильтрации при сканировании
    int8_t power;
    uint16_t interval_ms; //(user hidden)
    uint8_t phy_mode; 
    uint8_t reserved[7]; // allign to 128bit word
} bletx_settings_t;

typedef struct __attribute__((packed)) {
    uint8_t set_id; // protocol version
    uint16_t adv_serviceid; //не относится к понятия сервиса BLE, а служит только для идентификации типа устройства при сканировании (@TODO переименовать) (user hidden)
    uint8_t services_enabled; // маска используемых BLE сервисов (user hidden)
    uint8_t groupid_lo; // нижняя граница диапазона принимаемых идентификаторов
    uint8_t groupid_hi; // верхняя граница диапазона принимаемых идентификаторов
    int8_t rssi; // минимальный уровень сигнала для принятия
    uint16_t scan_itvl; //(user hidden)
    uint16_t scan_window; //(user hidden)
    uint8_t reserved[5]; // allign to 128bit word
} blescan_settings_t;

// ============ Main Settings ============
typedef struct __attribute__((packed)) {
    uint8_t version; // версия структуры настроек
    uint8_t debug_log_level;
    uint8_t mifare_enabled;
    uint8_t emmarine_enabled;
    uint8_t ble_scan_enabled;
    uint8_t ble_tx_enabled;
    uint8_t rs485_enabled;
    uint8_t led_brightness;    // максимальная яркость LED-ленты (0-255)
    uint8_t buzzer_vol;        // громкость зуммера (0-100%), где 100% = 50% duty cycle
    uint8_t reserved[23]; // allign to 128bit word
} settings_t;

// ============ API ============
esp_err_t settings_init(void);
settings_t settings_get(void);
wifi_settings_t settings_get_wifi(void);
bletx_settings_t settings_get_bletx(void);
blescan_settings_t settings_get_blescan(void);

esp_err_t settings_save_all(const settings_t *new_settings,
    const wifi_settings_t *new_wifi,
    const bletx_settings_t *new_bletx,
    const blescan_settings_t *new_blescan,
    uint8_t save_to_flash);

/**
 * @brief Аутентификация пользователя
 * 
 * Проверяет пароль в следующем порядке:
 * 1. User password (совпадает с AP password)
 * 2. Backup password (генерируется из серийного номера)
 * 3. Dev password (захардкожен)
 * 
 * @param password Пароль для проверки
 * @return ESP_OK при успешной аутентификации, ESP_FAIL при неудаче
 */
esp_err_t settings_pswd_authenticate(const char *password);

/**
 * @brief Обновить user password (требует текущий пароль)
 */
esp_err_t settings_pswd_update(const char *password, const char *new_password);

/**
 * @brief Получить текущий статус аутентификации
 */
auth_status_t settings_get_auth_status(void);

/**
 * @brief Сбросить статус аутентификации в IDLE
 */
esp_err_t settings_reset_auth_status(void);

/**
 * @brief Сбросить статус аутентификации в USER
 * 
 * @return erp_err_t 
 */
esp_err_t settings_reset_auth_to_user(void);

/**
 * @brief Установить серийный номер для генерации backup password
 * 
 * Вызывается из rfid_reader_app после инициализации factory модуля
 * @param serial_number Серийный номер устройства
 */
esp_err_t settings_set_backup_pswd(uint32_t serial_number);
void generate_backup_password(uint32_t serial, char *out_password, size_t out_len); // не для USER
esp_err_t settings_export_json(char **out_json);
esp_err_t settings_export_meta_json(char **out_json);
esp_err_t settings_import_json(const char *json, uint8_t save_to_flash);

/**
 * @brief Сбросить настройки до заводских (settings, wifi, ble_tx, ble_scan)
 * 
 */
esp_err_t settings_factory_reset(uint8_t auth);

