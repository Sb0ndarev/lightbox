#include "settings.h"
#include "settings_defaults.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "string.h"
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// NVS helpers are implemented in settings_nvs.c
#include "settings_nvs.h"
// MAC access
#include "esp_system.h"
#include "esp_mac.h"

#include "cJSON.h"
#include <stdbool.h>
#include <inttypes.h>

#include "event_bus.h"

static const char *TAG = "SETTINGS";
#define EVENT_SOURCE MODULE_SETTINGS

// ===== Meta description structures =====
typedef struct meta_field {
    const char *key;        // field name (internal, fixed)
    const char *type;       // "string", "bool", "uint8", "uint16", "enum"
    bool editable;          // can be edited from UI
    bool hidden;            // do not show in UI
    bool hex;               // display as hex (0xABCD)
    int min;                // для чисел: мин. значение; для строк: мин. длина
    int max;                // для чисел: макс. значение (enum: кол-во вариантов - 1); для строк: макс. длина
    const char *enum_opts;  // enum options: "OPT1|OPT2|OPT3" (разделитель |), NULL если не enum
} meta_field_t;

// NVS namespace
#define NVS_NAMESPACE  "settings"

// NVS keys
#define NVS_KEY_SETTINGS  "settings"
#define NVS_KEY_WIFI      "wifi"
#define NVS_KEY_BT_TX     "bt_tx"
#define NVS_KEY_BT_SCAN   "bt_scan"
#define NVS_KEY_PSWD      "mst"

//developer password (sudo)
#define DEV_PASSWORD "12121212" 

// Mutex timeout (milliseconds)
//#define SETTINGS_MUTEX_TIMEOUT_MS  (100U)

// Private module data (not to be accessed directly from outside)
static settings_t _settings;
static wifi_settings_t _wifi_settings;
static pswd_settings_t _pswd;
static pswd_settings_t _pswd_backup;
static bletx_settings_t _bletx_settings;
static blescan_settings_t _blescan_settings;

static auth_status_t _auth_status = AUTH_STATUS_IDLE;
// Pointers to current meta tables (set based on auth level)
static const meta_field_t *settings_meta_current = NULL;
static const meta_field_t *wifi_meta_current = NULL;
static const meta_field_t *ble_tx_meta_current = NULL;
static const meta_field_t *ble_scan_meta_current = NULL;

static app_event_t evt = {0};

// enums for indexing meta tables
typedef enum {
    WIFI_AP_SSID = 0,
    WIFI_AP_PASSWORD,
    WIFI_STA_SSID,
    WIFI_STA_PASSWORD,
    WIFI_ATTEMPTS_TO_CONNECT,
    WIFI_AP_TIMEOUT_SEC,
    WIFI_AUTO_CONNECT,
    WIFI_META_COUNT
} wifi_meta_idx_t;

typedef enum {
    SETTINGS_VERSION = 0,
    SETTINGS_DEBUG_LOG_LEVEL,
    SETTINGS_MIFARE_ENABLED,
    SETTINGS_EMMARINE_ENABLED,
    SETTINGS_BLE_SCAN_ENABLED,
    SETTINGS_BLE_TX_ENABLED,
    SETTINGS_RS485_ENABLED,
    SETTINGS_LED_BRIGHTNESS,
    SETTINGS_BUZZER_VOL,
    SETTINGS_META_COUNT
} settings_meta_idx_t;

typedef enum {
    BT_TX_SET_ID = 0,
    BT_TX_SERVICES_ENABLED,
    BT_TX_ADV_SERVICEID,
    BT_TX_GROUPID,
    BT_TX_POWER,
    BT_TX_INTERVAL_MS,
    BT_TX_PHY_MODE,
    BT_TX_META_COUNT
} bletx_meta_idx_t;

typedef enum {
    BT_SCAN_SET_ID = 0,
    BT_SCAN_SERVICES_ENABLED,
    BT_SCAN_ADV_SERVICEID,
    BT_SCAN_GROUPID_LO,
    BT_SCAN_GROUPID_HI,
    BT_SCAN_RSSI,
    BT_SCAN_SCAN_ITVL,
    BT_SCAN_SCAN_WINDOW,
    BT_SCAN_META_COUNT
} blescan_meta_idx_t;

// wifi meta table //{key, type, editable, hidden, hex, min, max, enum_opts}
static const meta_field_t wifi_meta_dev[] = {
    { "ap_ssid",            "string", false, false, false, 0, (int)(sizeof(((wifi_settings_t*)0)->ap_ssid) - 1), NULL },
    { "ap_pass",            "string", true, false, false, (int)PASS_LEN_MIN, (int)(sizeof(((wifi_settings_t*)0)->ap_password) - 1), NULL },
    { "sta_ssid",           "string", true, false, false, 0, (int)(sizeof(((wifi_settings_t*)0)->sta_ssid) - 1), NULL },
    { "sta_pass",           "string", true, false, false, 0, (int)(sizeof(((wifi_settings_t*)0)->sta_password) - 1), NULL },
    { "attempts_to_conn",   "uint8", true, false, false, 0, 16, NULL },
    { "ap_timeout_sec",     "uint16", true, false, false, 0, 65535, NULL },
    { "auto_connect",       "bool", true, false, false, 0, 1, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

static const meta_field_t wifi_meta_user[] = {
    { "ap_ssid",            "string", false, false, false, 0, (int)(sizeof(((wifi_settings_t*)0)->ap_ssid) - 1), NULL },
    { "ap_pass",            "string", true, false, false, (int)PASS_LEN_MIN, (int)(sizeof(((wifi_settings_t*)0)->ap_password) - 1), NULL },
    { "sta_ssid",           "string", false, true, false, 0, (int)(sizeof(((wifi_settings_t*)0)->sta_ssid) - 1), NULL },
    { "sta_pass",           "string", false, true, false, 0, (int)(sizeof(((wifi_settings_t*)0)->sta_password) - 1), NULL },
    { "attempts_to_conn",   "uint8", false, true, false, 0, 16, NULL },
    { "ap_timeout_sec",     "uint16", true, false, false, 0, 65535, NULL },
    { "auto_connect",       "bool", false, true, false, 0, 1, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

// settings meta table //{key, type, editable, hidden, hex, min, max, enum_opts}
static const meta_field_t settings_meta_dev[] = {
    { "ver",            "uint8", false, false, false, 1, 1, NULL },
    { "log_lev",        "enum", true, false, false, 0, 5, "NONE|ERROR|WARN|INFO|DEBUG|VERBOSE" },
    { "mifare_en",      "bool", true, false, false, 0, 1, NULL },
    { "emmarine_en",    "bool", true, false, false, 0, 1, NULL },
    { "ble_scan_en",    "bool", true, false, false, 0, 1, NULL },
    { "ble_tx_en",      "bool", true, false, false, 0, 1, NULL },
    { "rs485_en",       "bool", true, false, false, 0, 1, NULL },
    { "led_brightness", "uint8", true, false, false, 5, 255, NULL },
    { "buzzer_vol",     "uint8", true, false, false, 0, 100, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

static const meta_field_t settings_meta_user[] = {
    { "ver",            "uint8", false, true, false, 1, 1, NULL },
    { "log_lev",        "enum", false, true, false, 0, 5, NULL },
    { "mifare_en",      "bool", true, false, false, 0, 1, NULL },
    { "emmarine_en",    "bool", true, false, false, 0, 1, NULL },
    { "ble_scan_en",    "bool", true, false, false, 0, 1, NULL },
    { "ble_tx_en",      "bool", true, false, false, 0, 1, NULL },
    { "rs485_en",       "bool", true, false, false, 0, 1, NULL },
    { "led_brightness", "uint8", true, false, false, 5, 255, NULL },
    { "buzzer_vol",     "uint8", true, false, false, 0, 100, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

static const meta_field_t ble_tx_meta_dev[] = {
    { "set_id",        "uint8",  true, false, false, 1, 15, NULL },
    { "services_en",   "uint8",  true, false, false, 0, 255, NULL },
    { "adv_serviceid", "uint16", true, false, true, 0, 65535, NULL },
    { "groupid",       "uint8",  true, false, false, 0, 255, NULL },
    { "pwr_dBm",       "enum",   true, false, false, 0, 6, "-12(MIN)|-6|0|6|12|18|20(MAX)" },
    { "interval_ms",   "uint16", true, false, false, 20, 10000, NULL },
    { "phy_mode",      "enum",   true, false, false, 1, 3, "1M|2M|CODED" },
    { NULL, NULL, false, false, false, 0, 0, NULL }
}; 

static const meta_field_t ble_tx_meta_user[] = {
    { "set_id",        "uint8",  false, true, false, 15, 15, NULL },
    { "services_en",   "uint8",  false, true, false, 0, 255, NULL },
    { "adv_serviceid", "uint16", false, true, true, 0, 65535, NULL },
    { "groupid",       "uint8",  true,  false, false, 0, 255, NULL },
    { "pwr_dBm",       "enum",   true,  false, false, 0, 6, "-12(MIN)|-6|0|6|12|18|20(MAX)" },
    { "interval_ms",   "uint16", true, false, false, 180, 5000, NULL },
    { "phy_mode",      "enum",   false, true, false, 1, 3, "1M|2M|CODED" },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

static const meta_field_t ble_scan_meta_dev[] = {
    { "set_id",           "uint8",  true, false, false, 1, 15, NULL },
    { "services_en",      "uint8",  true, false, false, 0, 255, NULL },
    { "adv_serviceid",    "uint16", true, false, true, 0, 65535, NULL },
    { "groupid_lo",       "uint8",  true, false, false, 0, 255, NULL },
    { "groupid_hi",       "uint8",  true, false, false, 0, 255, NULL },
    { "rssi",             "int8",   true, false, false, -127, 20, NULL },
    { "scan_itvl",        "uint16", true, false, false, 20, 10000, NULL },
    { "scan_window",      "uint16", true, false, false, 10, 10000, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

static const meta_field_t ble_scan_meta_user[] = {
    { "set_id",           "uint8",  false, true, false, 15, 15, NULL },
    { "services_en",      "uint8",  false, true, false, 0, 255, NULL },
    { "adv_serviceid",    "uint16", false, true, true, 0, 65535, NULL },
    { "groupid_lo",       "uint8",  true, false, false, 0, 255, NULL },
    { "groupid_hi",       "uint8",  true, false, false, 0, 255, NULL },
    { "rssi",             "int8",   true, false, false, -127, -40, NULL },
    { "scan_itvl",        "uint16", false, true, false, 20, 10000, NULL },
    { "scan_window",      "uint16", false, true, false, 10, 10000, NULL },
    { NULL, NULL, false, false, false, 0, 0, NULL }
};

// ============ WiFi Settings Functions ============
static esp_err_t wifi_load_from_nvs(void);
static esp_err_t wifi_save_to_nvs(void);
static esp_err_t wifi_load_defaults(void);

static esp_err_t wifi_load_from_nvs(void) {
    esp_err_t err = settings_nvs_load_key(NVS_KEY_WIFI, &_wifi_settings, sizeof(wifi_settings_t));
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "Loading default %s settings", NVS_KEY_WIFI);
        /* If key/namespace not found or read error — load defaults */
        wifi_load_defaults();
        wifi_save_to_nvs();
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t wifi_save_to_nvs(void) {
    return settings_nvs_save_key(NVS_KEY_WIFI, &_wifi_settings, sizeof(wifi_settings_t));
}

static esp_err_t wifi_load_defaults(void) {
    memcpy(&_wifi_settings, &WIFI_DEFAULTS, sizeof(wifi_settings_t));
    if (strlen(_wifi_settings.ap_ssid) + 4 < SSID_LEN_MAX) { //добавляем мак адрес в конец SSID AP чтобы избежать конфликтов
        uint8_t mac[6];
        char tail[5] = {0};
        if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
            snprintf(tail, sizeof(tail), "%02X%02X", mac[4], mac[5]);
            strncat(_wifi_settings.ap_ssid, tail, SSID_LEN_MAX - strlen(_wifi_settings.ap_ssid) - 1);
        }
    }
    return ESP_OK;
}

// ============ Main Settings Functions ============
static esp_err_t settings_load_from_nvs(void);
static esp_err_t settings_save_to_nvs(void);
static esp_err_t settings_load_defaults(void);
static esp_err_t settings_check_struct(settings_t *settings);

static esp_err_t settings_load_from_nvs(void) {
    esp_err_t err = settings_nvs_load_key(NVS_KEY_SETTINGS, &_settings, sizeof(settings_t));
    if ((err != ESP_OK) || (_settings.version != SETTINGS_STRUCTURE_VERSION)) {
        ESP_LOGI(TAG, "Loading default %s settings", NVS_KEY_SETTINGS);
        /* load defaults on any error or missing key */
        settings_load_defaults();
        settings_save_to_nvs();
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t settings_save_to_nvs(void) {
    return settings_nvs_save_key(NVS_KEY_SETTINGS, &_settings, sizeof(settings_t));
}

static esp_err_t settings_load_defaults(void){
    memcpy(&_settings, &SETTINGS_DEFAULTS, sizeof(settings_t));
    return ESP_OK;
}

// ============ BLE Tx Settings Functions ============

static esp_err_t bletx_load_from_nvs(void);
static esp_err_t bletx_save_to_nvs(void);
static esp_err_t bletx_load_defaults(void);
static esp_err_t bletx_check_struct(bletx_settings_t *settings);

static esp_err_t bletx_load_from_nvs(void) {
    esp_err_t err = settings_nvs_load_key(NVS_KEY_BT_TX, &_bletx_settings, sizeof(bletx_settings_t));
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "Loading default %s settings", NVS_KEY_BT_TX);
        /* If key/namespace not found or read error — load defaults */
        bletx_load_defaults();
        bletx_save_to_nvs();
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t bletx_save_to_nvs(void) {
    return settings_nvs_save_key(NVS_KEY_BT_TX, &_bletx_settings, sizeof(bletx_settings_t));
}

static esp_err_t bletx_load_defaults(void) {
    memcpy(&_bletx_settings, &BLE_TX_DEFAULTS, sizeof(bletx_settings_t));
    return ESP_OK;
}   

// ============ BLE Scan Settings Functions ============
static esp_err_t blescan_load_from_nvs(void);
static esp_err_t blescan_save_to_nvs(void);
static esp_err_t blescan_load_defaults(void);
static esp_err_t blescan_check_struct(blescan_settings_t *settings);

static esp_err_t blescan_load_from_nvs(void) {
    esp_err_t err = settings_nvs_load_key(NVS_KEY_BT_SCAN, &_blescan_settings, sizeof(blescan_settings_t));
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "Loading default %s settings", NVS_KEY_BT_SCAN);
        /* If key/namespace not found or read error — load defaults */
        blescan_load_defaults();
        blescan_save_to_nvs();
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t blescan_save_to_nvs(void) {
    return settings_nvs_save_key(NVS_KEY_BT_SCAN, &_blescan_settings, sizeof(blescan_settings_t));
}

static esp_err_t blescan_load_defaults(void) {
    memcpy(&_blescan_settings, &BLE_SCAN_DEFAULTS, sizeof(blescan_settings_t));
    return ESP_OK;
}

// ===== Универсальная валидация структур по meta =====

/**
 * @brief Дескриптор поля структуры для валидации
 */
typedef struct {
    size_t offset;  // смещение поля в структуре
    size_t size;    // размер поля в байтах
} field_desc_t;

/**
 * @brief Универсальная функция валидации структуры по meta-таблице
 * 
 * Проверяет все поля структуры на соответствие ограничениям из meta.
 * Поддерживает типы: bool, uint8, uint16, string
 * 
 * @param data       Указатель на структуру данных
 * @param meta       Meta-таблица с ограничениями
 * @param fields     Массив дескрипторов полей структуры
 * @param field_cnt  Количество полей
 * @param tag        Тег для логирования (имя структуры)
 * @return ESP_OK при успехе, ESP_ERR_INVALID_ARG при ошибке валидации
 */
static esp_err_t validate_struct_by_meta(
    const void *data,
    const meta_field_t *meta,
    const field_desc_t *fields,
    size_t field_cnt,
    const char *tag)
{
    if (!data || !meta || !fields) {
        return ESP_ERR_INVALID_ARG;
    }

    for (size_t i = 0; i < field_cnt && meta[i].key != NULL; i++) {
        const meta_field_t *m = &meta[i];
        const field_desc_t *f = &fields[i];
        const uint8_t *ptr = (const uint8_t *)data + f->offset;

        // Пропускаем нередактируемые поля — их значения не должны меняться извне
        if (m->editable) {
            if (strcmp(m->type, "bool") == 0 || strcmp(m->type, "uint8") == 0 || strcmp(m->type, "enum") == 0) {
                uint8_t val = *ptr;
                if (val < (uint8_t)m->min || val > (uint8_t)m->max) {
                    ESP_LOGW(TAG, "[%s] Field '%s' out of range: %u (min=%d, max=%d)",
                            tag, m->key, val, m->min, m->max);
                    return ESP_ERR_INVALID_ARG;
                }
            }
            else if (strcmp(m->type, "int8") == 0) {
                int8_t val = *(int8_t *)ptr;
                if (val < (int8_t)m->min || val > (int8_t)m->max) {
                    ESP_LOGW(TAG, "[%s] Field '%s' out of range: %d (min=%d, max=%d)",
                            tag, m->key, val, m->min, m->max);
                    return ESP_ERR_INVALID_ARG;
                }             
            }
            else if (strcmp(m->type, "uint16") == 0) {
                uint16_t val;
                memcpy(&val, ptr, sizeof(uint16_t));
                if (val < (uint16_t)m->min || val > (uint16_t)m->max) {
                    ESP_LOGW(TAG, "[%s] Field '%s' out of range: %u (min=%d, max=%d)",
                            tag, m->key, val, m->min, m->max);
                    return ESP_ERR_INVALID_ARG;
                }              
            }
            else if (strcmp(m->type, "string") == 0) {
                const char *str = (const char *)ptr;
                size_t len = strnlen(str, f->size);
                
                // Проверка min (минимальная длина для строк)
                if (m->min > 0 && len < (size_t)m->min) {
                    ESP_LOGW(TAG, "[%s] Field '%s' too short: %zu (min=%d)",
                            tag, m->key, len, m->min);
                    return ESP_ERR_INVALID_ARG;
                }
                // Проверка max (максимальная длина для строк)
                if (m->max > 0 && len > (size_t)m->max) {
                    ESP_LOGW(TAG, "[%s] Field '%s' too long: %zu (max=%d)",
                            tag, m->key, len, m->max);
                    return ESP_ERR_INVALID_ARG;
                }
            }
        }
    }

    return ESP_OK;
}

// Дескрипторы полей settings_t (порядок соответствует settings_meta_dev)
static const field_desc_t settings_fields[] = {
    { offsetof(settings_t, version),         sizeof(((settings_t*)0)->version) },
    { offsetof(settings_t, debug_log_level), sizeof(((settings_t*)0)->debug_log_level) },
    { offsetof(settings_t, mifare_enabled),  sizeof(((settings_t*)0)->mifare_enabled) },
    { offsetof(settings_t, emmarine_enabled),sizeof(((settings_t*)0)->emmarine_enabled) },
    { offsetof(settings_t, ble_scan_enabled),sizeof(((settings_t*)0)->ble_scan_enabled) },
    { offsetof(settings_t, ble_tx_enabled),  sizeof(((settings_t*)0)->ble_tx_enabled) },
    { offsetof(settings_t, rs485_enabled),   sizeof(((settings_t*)0)->rs485_enabled) },
    { offsetof(settings_t, led_brightness),  sizeof(((settings_t*)0)->led_brightness) },
    { offsetof(settings_t, buzzer_vol),      sizeof(((settings_t*)0)->buzzer_vol) },
};

// Дескрипторы полей wifi_settings_t (порядок соответствует wifi_meta_dev)
static const field_desc_t wifi_fields[] = {
    { offsetof(wifi_settings_t, ap_ssid),             sizeof(((wifi_settings_t*)0)->ap_ssid) },
    { offsetof(wifi_settings_t, ap_password),         sizeof(((wifi_settings_t*)0)->ap_password) },
    { offsetof(wifi_settings_t, sta_ssid),            sizeof(((wifi_settings_t*)0)->sta_ssid) },
    { offsetof(wifi_settings_t, sta_password),        sizeof(((wifi_settings_t*)0)->sta_password) },
    { offsetof(wifi_settings_t, attempts_to_connect), sizeof(((wifi_settings_t*)0)->attempts_to_connect) },
    { offsetof(wifi_settings_t, ap_timeout_sec),      sizeof(((wifi_settings_t*)0)->ap_timeout_sec) },
    { offsetof(wifi_settings_t, auto_connect),        sizeof(((wifi_settings_t*)0)->auto_connect) },
};

//Дескрипторы полей bletx_settings_t (порядок соответствует ble_tx_meta_dev)
static const field_desc_t bletx_fields[] = {
    { offsetof(bletx_settings_t, set_id),         sizeof(((bletx_settings_t*)0)->set_id) },
    { offsetof(bletx_settings_t, services_enabled), sizeof(((bletx_settings_t*)0)->services_enabled) },
    { offsetof(bletx_settings_t, adv_serviceid),   sizeof(((bletx_settings_t*)0)->adv_serviceid) },
    { offsetof(bletx_settings_t, groupid),         sizeof(((bletx_settings_t*)0)->groupid) },   
    { offsetof(bletx_settings_t, power),           sizeof(((bletx_settings_t*)0)->power) },
    { offsetof(bletx_settings_t, interval_ms),     sizeof(((bletx_settings_t*)0)->interval_ms) },
    { offsetof(bletx_settings_t, phy_mode),        sizeof(((bletx_settings_t*)0)->phy_mode) },
};

//Дескрипторы полей blescan_settings_t (порядок соответствует ble_scan_meta_dev)
static const field_desc_t blescan_fields[] = {
    { offsetof(blescan_settings_t, set_id),          sizeof(((blescan_settings_t*)0)->set_id) },
    { offsetof(blescan_settings_t, services_enabled),  sizeof(((blescan_settings_t*)0)->services_enabled) },
    { offsetof(blescan_settings_t, adv_serviceid),    sizeof(((blescan_settings_t*)0)->adv_serviceid) },
    { offsetof(blescan_settings_t, groupid_lo),        sizeof(((blescan_settings_t*)0)->groupid_lo) },
    { offsetof(blescan_settings_t, groupid_hi),        sizeof(((blescan_settings_t*)0)->groupid_hi) },
    { offsetof(blescan_settings_t, rssi),              sizeof(((blescan_settings_t*)0)->rssi) },
    { offsetof(blescan_settings_t, scan_itvl),       sizeof(((blescan_settings_t*)0)->scan_itvl) },
    { offsetof(blescan_settings_t, scan_window),     sizeof(((blescan_settings_t*)0)->scan_window) },
};

/**
 * @brief Проверка структуры settings_t по meta-таблице
 */
static esp_err_t settings_check_struct(settings_t *settings)
{
    return validate_struct_by_meta(
        settings,
        settings_meta_current,
        settings_fields,
        SETTINGS_META_COUNT,
        "settings");
}

/**
 * @brief Проверка структуры wifi_settings_t по meta-таблице
 */
static esp_err_t wifi_check_struct(wifi_settings_t *wifi)
{
    return validate_struct_by_meta(
        wifi,
        wifi_meta_current,
        wifi_fields,
        WIFI_META_COUNT,
        "wifi");
}

/**
 * @brief Проверка структуры bletx_settings_t по meta-таблице
 */
static esp_err_t bletx_check_struct(bletx_settings_t *bletx)
{
    return validate_struct_by_meta(
        bletx,
        ble_tx_meta_current,
        bletx_fields,
        BT_TX_META_COUNT,
        "ble_tx");
}

/**
 * @brief Проверка структуры blescan_settings_t по meta-таблице
 */
static esp_err_t blescan_check_struct(blescan_settings_t *blescan)
{
    return validate_struct_by_meta(
        blescan,
        ble_scan_meta_current,
        blescan_fields,
        BT_SCAN_META_COUNT,
        "ble_scan");
}

// ============ Master password Functions ============
static esp_err_t pswd_load_from_nvs(void);
static esp_err_t pswd_save_to_nvs(void);
static esp_err_t pswd_load_defaults(void);

static esp_err_t pswd_load_from_nvs(void) {
    esp_err_t err = settings_nvs_load_key(NVS_KEY_PSWD, &_pswd_backup, sizeof(pswd_settings_t));
    if (err != ESP_OK) {
        /* If key/namespace not found or read error — load defaults */
        ESP_LOGI(TAG, "Loading default %s settings", NVS_KEY_PSWD);
        pswd_load_defaults();
        pswd_save_to_nvs();
        return ESP_OK;
    }
    return ESP_OK;
}

static esp_err_t pswd_save_to_nvs(void) {
    return settings_nvs_save_key(NVS_KEY_PSWD, &_pswd_backup, sizeof(pswd_settings_t));
}

static esp_err_t pswd_load_defaults(void) {
    memcpy(&_pswd, &PSWD_DEFAULTS, sizeof(pswd_settings_t));
    return ESP_OK;
}

/**
 * @brief Генерация backup password из серийного номера
 * 
 * Алгоритм: XOR серийника с magic number, затем конвертация в hex-строку
 * Результат: 8-символьный пароль
 */
void generate_backup_password(uint32_t serial, char *out_password, size_t out_len)
{
    if (!out_password || out_len < 9) {
        return;
    }
    
    // Magic number для XOR (можно изменить на любой секретный)
    const uint32_t magic = 0xDEADBEEF;
    uint32_t hash = serial ^ magic;
    
    // Дополнительное перемешивание битов
    hash = ((hash >> 16) ^ hash) * 0x45d9f3b;
    hash = ((hash >> 16) ^ hash) * 0x45d9f3b;
    hash = (hash >> 16) ^ hash;
    
    snprintf(out_password, out_len, "%08" PRIX32, hash);
}

esp_err_t settings_reset_auth_status(void) {
    _auth_status = AUTH_STATUS_IDLE;
    settings_meta_current = NULL;
    wifi_meta_current = NULL;
    ble_tx_meta_current = NULL;
    ble_scan_meta_current = NULL;
    evt.type = EVT_SETTINGS_AUTH_IDLE;
    event_bus_post(&evt);
    return ESP_OK;
}

esp_err_t settings_reset_auth_to_user(void) {
    if(_auth_status != AUTH_STATUS_DEV) {
        return ESP_ERR_INVALID_STATE;
    }
    _auth_status = AUTH_STATUS_USER;
    settings_meta_current = settings_meta_user;
    wifi_meta_current = wifi_meta_user;
    ble_tx_meta_current = ble_tx_meta_user;
    ble_scan_meta_current = ble_scan_meta_user;
    evt.type = EVT_SETTINGS_AUTH_USER;
    event_bus_post(&evt);
    return ESP_OK;
}

esp_err_t settings_set_backup_pswd(uint32_t serial_number) {
    generate_backup_password(serial_number, (char*)_pswd_backup.pswd, sizeof(_pswd_backup.pswd));
    ESP_LOGD(TAG, "Reserve password generated from serial %lu: %s", (unsigned long)serial_number, _pswd_backup.pswd);
    esp_err_t err = pswd_save_to_nvs();
    if(err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to save backup password to NVS");
    }
    return err;
}

// Helper: convert meta table to cJSON object
static inline cJSON *meta_table_to_json(const meta_field_t *table)
{
    if (!table) return NULL;
    cJSON *obj = cJSON_CreateObject();
    if (!obj) return NULL;

    for (const meta_field_t *mf = table; mf && mf->key; ++mf) {
        cJSON *f = cJSON_CreateObject();
        if (!f) { cJSON_Delete(obj); return NULL; }
        cJSON_AddStringToObject(f, "type", mf->type);
        
        // Для enum добавляем массив опций
        if (strcmp(mf->type, "enum") == 0 && mf->enum_opts) {
            cJSON *opts = cJSON_CreateArray();
            if (opts) {
                // Парсим строку "OPT1|OPT2|OPT3"
                char *tmp = strdup(mf->enum_opts);
                if (tmp) {
                    char *saveptr = NULL;
                    char *token = strtok_r(tmp, "|", &saveptr);
                    while (token) {
                        cJSON_AddItemToArray(opts, cJSON_CreateString(token));
                        token = strtok_r(NULL, "|", &saveptr);
                    }
                    free(tmp);
                }
                cJSON_AddItemToObject(f, "options", opts);
            }
        }
        
        // Всегда добавляем min/max для числовых типов (включая отрицательные значения)
        if (strcmp(mf->type, "bool") != 0 && strcmp(mf->type, "string") != 0) {
            cJSON_AddNumberToObject(f, "min", mf->min);
            cJSON_AddNumberToObject(f, "max", mf->max);
        } else {
            // Для строк min/max - это длина, добавляем только если заданы
            if (mf->min != 0) cJSON_AddNumberToObject(f, "min", mf->min);
            if (mf->max > 0) cJSON_AddNumberToObject(f, "max", mf->max);
        }
        if (!mf->editable) cJSON_AddBoolToObject(f, "editable", 0);
        if (mf->hidden) cJSON_AddBoolToObject(f, "hidden", 1);
        if (mf->hex) cJSON_AddBoolToObject(f, "hex", 1);
        cJSON_AddItemToObject(obj, mf->key, f);
    }

    return obj;
}

// ============ Public API ============

esp_err_t settings_init(void) {

    evt.source = EVENT_SOURCE;
    wifi_load_from_nvs();
    settings_load_from_nvs();
    bletx_load_from_nvs();
    blescan_load_from_nvs();
    pswd_load_from_nvs(); //init _pswd_backup
    _pswd = _wifi_settings.ap_password; // используем пароль от AP в качестве базового пароля для user
    //#ifdef APP_RELEASE
    settings_pswd_authenticate((const char *)_pswd.pswd); //авторизация в статусе USER в релизе
    // #else
    // settings_pswd_authenticate((const char *)DEV_PASSWORD); 
    // #endif
    return ESP_OK;
}

/*
Используется только для межмождульного обмена, не требует авторизации и не может 
использоваться для выдачи настроек наружу (console, web и т.п.)
*/
settings_t settings_get(void) {
    return _settings;
}

/*
Используется только для межмождульного обмена, не требует авторизации и не может 
использоваться для выдачи настроек наружу (console, web и т.п.)
*/
wifi_settings_t settings_get_wifi(void) {
    return _wifi_settings;
}

bletx_settings_t settings_get_bletx(void) {
    return _bletx_settings;
}

blescan_settings_t settings_get_blescan(void) {
    return _blescan_settings;
}

/**
 * @brief Центральная функция атомарного сохранения всех настроек
 * 
 * Выполняет валидацию и сохранение нескольких структур настроек за одну операцию.
 * Если хотя бы одна структура невалидна или не удалось сохранить — откатывает все изменения.
 * NULL-структуры игнорируются.
 * 
 * @param new_settings  Указатель на новые main settings (или NULL)
 * @param new_wifi      Указатель на новые wifi settings (или NULL)
 * @param save_to_flash SAVE_TO_FLASH или DONT_SAVE_TO_FLASH
 * @return ESP_OK при успехе, ESP_ERR_NOT_ALLOWED при отсутствии авторизации,
 *         ESP_ERR_INVALID_ARG при ошибке валидации, иначе ошибка NVS
 */
esp_err_t settings_save_all(
    const settings_t *new_settings,
    const wifi_settings_t *new_wifi,
    const bletx_settings_t *new_bletx,
    const blescan_settings_t *new_blescan,
    uint8_t save_to_flash)
{

    bool settings_saved = false;
    bool wifi_saved = false;
    bool bletx_saved = false;
    bool blescan_saved = false;

    // Проверка авторизации
    if (_auth_status != AUTH_STATUS_USER && _auth_status != AUTH_STATUS_DEV) {
        return ESP_ERR_NOT_ALLOWED;
    }

    // Если все NULL — нечего делать
    if (!new_settings && !new_wifi && !new_bletx && !new_blescan) {
        return ESP_OK;
    }

    // Этап 1: Валидация всех структур перед любыми изменениями
    if (new_settings) {
        esp_err_t err = settings_check_struct((settings_t *)new_settings);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Settings validation failed");
            return ESP_ERR_INVALID_ARG;
        }
    }

    if (new_wifi) {
        esp_err_t err = wifi_check_struct((wifi_settings_t *)new_wifi);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "WiFi settings validation failed");
            return ESP_ERR_INVALID_ARG;
        }
    }

    if(new_bletx) {
        esp_err_t err = bletx_check_struct((bletx_settings_t *)new_bletx);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "BLE Tx settings validation failed");
            return ESP_ERR_INVALID_ARG;
        }
    }

    if(new_blescan) {
        esp_err_t err = blescan_check_struct((blescan_settings_t *)new_blescan);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "BLE Scan settings validation failed");
            return ESP_ERR_INVALID_ARG;
        }
    }

    // Этап 2: Создаём бэкап текущих настроек для отката
    settings_t backup_settings;
    wifi_settings_t backup_wifi;
    bletx_settings_t backup_bletx;
    blescan_settings_t backup_blescan;
    
    memcpy(&backup_settings, &_settings, sizeof(settings_t));
    memcpy(&backup_wifi, &_wifi_settings, sizeof(wifi_settings_t));
    memcpy(&backup_bletx, &_bletx_settings, sizeof(bletx_settings_t));
    memcpy(&backup_blescan, &_blescan_settings, sizeof(blescan_settings_t));

    // Этап 3: Применяем новые настройки в память
    if (new_settings) {
        memcpy(&_settings, new_settings, sizeof(settings_t));
    }
    if (new_wifi) {
        memcpy(&_wifi_settings, new_wifi, sizeof(wifi_settings_t));
    }
    if( new_bletx) {
        memcpy(&_bletx_settings, new_bletx, sizeof(bletx_settings_t));
    }
    if( new_blescan) {
        memcpy(&_blescan_settings, new_blescan, sizeof(blescan_settings_t));
    }

    // Этап 4: Сохраняем в NVS (если требуется)
    if (save_to_flash == SAVE_TO_FLASH) {
        esp_err_t err;

        // Сохраняем settings
        if (new_settings) {
            err = settings_save_to_nvs();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save settings to NVS: %s", esp_err_to_name(err));
                // Откат памяти
                memcpy(&_settings, &backup_settings, sizeof(settings_t));
                memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                memset(&evt.data, 0, sizeof(evt.data.settings));
                return err;
            }
            settings_saved = true;
        }

        // Сохраняем wifi
        if (new_wifi) {
            err = wifi_save_to_nvs();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save wifi to NVS: %s", esp_err_to_name(err));
                // Откат памяти
                memcpy(&_settings, &backup_settings, sizeof(settings_t));
                memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                // Откат NVS (если settings были сохранены)
                if (settings_saved) {
                    memcpy(&_settings, &backup_settings, sizeof(settings_t));
                    settings_save_to_nvs();
                }
                memset(&evt.data, 0, sizeof(evt.data.settings));
                return err;
            }
            _pswd = _wifi_settings.ap_password; //обновляем текущий пароль
            wifi_saved = true;
        }

        // Сохраняем bletx
        if (new_bletx) {
            err = bletx_save_to_nvs();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save BLE Tx to NVS: %s", esp_err_to_name(err));
                // Откат памяти
                memcpy(&_settings, &backup_settings, sizeof(settings_t));
                memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                memcpy(&_bletx_settings, &backup_bletx, sizeof(bletx_settings_t));
                // Откат NVS (если settings или wifi были сохранены)
                if (settings_saved) {
                    memcpy(&_settings, &backup_settings, sizeof(settings_t));
                    settings_save_to_nvs();
                }
                if (wifi_saved) {
                    memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                    wifi_save_to_nvs();
                }
                memset(&evt.data, 0, sizeof(evt.data.settings));
                return err;
            }
            bletx_saved = true;
        }

        // Сохраняем blescan
        if (new_blescan) {
            err = blescan_save_to_nvs();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to save BLE Scan to NVS: %s", esp_err_to_name(err));
                // Откат памяти
                memcpy(&_settings, &backup_settings, sizeof(settings_t));
                memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                memcpy(&_bletx_settings, &backup_bletx, sizeof(bletx_settings_t));
                memcpy(&_blescan_settings, &backup_blescan, sizeof(blescan_settings_t));
                // Откат NVS (если settings, wifi или bletx были сохранены)
                if (settings_saved) {
                    memcpy(&_settings, &backup_settings, sizeof(settings_t));
                    settings_save_to_nvs(); 
                }
                if( wifi_saved) {
                    memcpy(&_wifi_settings, &backup_wifi, sizeof(wifi_settings_t));
                    wifi_save_to_nvs();
                }
                if( bletx_saved) {
                    memcpy(&_bletx_settings, &backup_bletx, sizeof(bletx_settings_t));
                    bletx_save_to_nvs();
                }
                if( blescan_saved) {
                    memcpy(&_blescan_settings, &backup_blescan, sizeof(blescan_settings_t));
                    blescan_save_to_nvs();
                }
                memset(&evt.data, 0, sizeof(evt.data.settings));
                return err;
            }
            blescan_saved = true;
        }
    }
    evt.type = EVT_SETTINGS_UPDATED;
    evt.data.settings.settings_modified = settings_saved;
    evt.data.settings.wifi_modified = wifi_saved;
    evt.data.settings.bletx_modified = bletx_saved;
    evt.data.settings.blescan_modified = blescan_saved;
    event_bus_post(&evt);
    //после отправки ивента стираем data
    memset(&evt.data, 0, sizeof(evt.data.settings));

    return ESP_OK;
}

esp_err_t settings_pswd_authenticate(const char *password) {
    if (!password) {
        return ESP_ERR_INVALID_ARG;
    }
    //ESP_LOGI(TAG, "Authenticating with password: %s", password);
    // 1. Проверка user password (совпадает с AP password)
    if (strncmp((const char *)_pswd.pswd, password, sizeof(_pswd.pswd)) == 0) {
        _auth_status = AUTH_STATUS_USER;
        settings_meta_current = settings_meta_user;
        wifi_meta_current = wifi_meta_user;
        ble_tx_meta_current = ble_tx_meta_user;
        ble_scan_meta_current = ble_scan_meta_user;
        //ESP_LOGI(TAG, "Authenticated as USER (ap_password)");
        evt.type = EVT_SETTINGS_AUTH_USER;
        event_bus_post(&evt);
        return ESP_OK;
    }
    
    // 2. Проверка backup password (генерируется из серийного номера)
    if (strncmp((const char *)_pswd_backup.pswd, password, sizeof(_pswd_backup.pswd)) == 0) {
        _auth_status = AUTH_STATUS_USER;
        settings_meta_current = settings_meta_user;
        wifi_meta_current = wifi_meta_user;
        ble_tx_meta_current = ble_tx_meta_user;
        ble_scan_meta_current = ble_scan_meta_user;
        //ESP_LOGI(TAG, "Authenticated as USER (backup password)");
        evt.type = EVT_SETTINGS_AUTH_USER;
        event_bus_post(&evt);
        return ESP_OK;
    }

    // 3. Проверка dev password
    if (strncmp(DEV_PASSWORD, password, strlen(DEV_PASSWORD) + 1) == 0) {
        _auth_status = AUTH_STATUS_DEV;
        settings_meta_current = settings_meta_dev;
        wifi_meta_current = wifi_meta_dev;
        ble_tx_meta_current = ble_tx_meta_dev;
        ble_scan_meta_current = ble_scan_meta_dev;
        //ESP_LOGI(TAG, "Authenticated as DEV");
        evt.type = EVT_SETTINGS_AUTH_DEV;
        event_bus_post(&evt);
        return ESP_OK;
    }
    
    // Неудачная попытка
    _auth_status = AUTH_STATUS_FAIL;
    settings_meta_current = NULL;
    wifi_meta_current = NULL;
    ble_tx_meta_current = NULL;
    ble_scan_meta_current = NULL;
    //ESP_LOGW(TAG, "Authentication failed");
    evt.type = EVT_SETTINGS_AUTH_FAIL;
    event_bus_post(&evt);
    return ESP_FAIL;
}

/**
 * @brief Обновить резервный пароль юзера
 * 
 * @param password Текущий пароль
 * @param new_password Новый пароль
 * @return esp_err_t 
 */
esp_err_t settings_pswd_update(const char *password, const char *new_password) {
    if (!password || !new_password) {
        return ESP_ERR_INVALID_ARG;
    }
    
    // Аутентификация (без блокировки, т.к. authenticate сама её делает)
    if (settings_pswd_authenticate(password) != ESP_OK) {
        return ESP_FAIL;
    }
    
    // Обновляем backup password
    memset(_pswd_backup.pswd, 0, sizeof(_pswd_backup.pswd));
    strncpy((char *)_pswd_backup.pswd, new_password, sizeof(_pswd_backup.pswd) - 1);
    
    esp_err_t result = pswd_save_to_nvs();
    if (result == ESP_OK) {
        ESP_LOGI(TAG, "Backup password updated");
    }
    
    return result;
}

auth_status_t settings_get_auth_status(void) {
    return _auth_status;
}

// ============ JSON Export / Import ============
esp_err_t settings_export_json(char **out_json) {
    if (!out_json) return ESP_ERR_INVALID_ARG;

    if(_auth_status != AUTH_STATUS_USER && _auth_status != AUTH_STATUS_DEV) {
        return ESP_ERR_NOT_ALLOWED;
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;
    // settings object
    cJSON *js = cJSON_CreateObject();
    if (!js) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddNumberToObject(js, settings_meta_current[SETTINGS_VERSION].key,           _settings.version);
    cJSON_AddNumberToObject(js, settings_meta_current[SETTINGS_DEBUG_LOG_LEVEL].key,   _settings.debug_log_level);
    cJSON_AddBoolToObject(  js, settings_meta_current[SETTINGS_MIFARE_ENABLED].key,    _settings.mifare_enabled);
    cJSON_AddBoolToObject(  js, settings_meta_current[SETTINGS_EMMARINE_ENABLED].key,  _settings.emmarine_enabled);
    cJSON_AddBoolToObject(  js, settings_meta_current[SETTINGS_BLE_SCAN_ENABLED].key,  _settings.ble_scan_enabled);
    cJSON_AddBoolToObject(  js, settings_meta_current[SETTINGS_BLE_TX_ENABLED].key,    _settings.ble_tx_enabled);
    cJSON_AddBoolToObject(  js, settings_meta_current[SETTINGS_RS485_ENABLED].key,     _settings.rs485_enabled);
    cJSON_AddNumberToObject(js, settings_meta_current[SETTINGS_LED_BRIGHTNESS].key,    _settings.led_brightness);
    cJSON_AddNumberToObject(js, settings_meta_current[SETTINGS_BUZZER_VOL].key,        _settings.buzzer_vol);
    cJSON_AddItemToObject(root, "settings", js);

    // wifi object
    cJSON *jw = cJSON_CreateObject();
    if (!jw) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddStringToObject(jw, wifi_meta_current[WIFI_AP_SSID].key,             _wifi_settings.ap_ssid);
    cJSON_AddStringToObject(jw, wifi_meta_current[WIFI_AP_PASSWORD].key,         (const char *)_wifi_settings.ap_password.pswd);
    cJSON_AddStringToObject(jw, wifi_meta_current[WIFI_STA_SSID].key,            _wifi_settings.sta_ssid);
    cJSON_AddStringToObject(jw, wifi_meta_current[WIFI_STA_PASSWORD].key,        _wifi_settings.sta_password);
    cJSON_AddNumberToObject(jw, wifi_meta_current[WIFI_ATTEMPTS_TO_CONNECT].key, _wifi_settings.attempts_to_connect);
    cJSON_AddNumberToObject(jw, wifi_meta_current[WIFI_AP_TIMEOUT_SEC].key,      _wifi_settings.ap_timeout_sec);
    cJSON_AddBoolToObject(  jw, wifi_meta_current[WIFI_AUTO_CONNECT].key,        _wifi_settings.auto_connect);
    cJSON_AddItemToObject(root, "wifi", jw);

    //ble tx object
    cJSON *jbt = cJSON_CreateObject();
    if (!jbt) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_SET_ID].key,          _bletx_settings.set_id);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_ADV_SERVICEID].key,     _bletx_settings.adv_serviceid);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_SERVICES_ENABLED].key,   _bletx_settings.services_enabled);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_GROUPID].key,           _bletx_settings.groupid);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_POWER].key,             _bletx_settings.power);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_INTERVAL_MS].key,       _bletx_settings.interval_ms);
    cJSON_AddNumberToObject(jbt, ble_tx_meta_current[BT_TX_PHY_MODE].key,          _bletx_settings.phy_mode);
    cJSON_AddItemToObject(root, "advertiser", jbt);

    //ble scan object
    cJSON *jbs = cJSON_CreateObject();
    if (!jbs) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_SET_ID].key,         _blescan_settings.set_id);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_ADV_SERVICEID].key,      _blescan_settings.adv_serviceid);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_SERVICES_ENABLED].key,    _blescan_settings.services_enabled);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_GROUPID_LO].key,          _blescan_settings.groupid_lo);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_GROUPID_HI].key,          _blescan_settings.groupid_hi);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_RSSI].key,                _blescan_settings.rssi);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_SCAN_ITVL].key,         _blescan_settings.scan_itvl);
    cJSON_AddNumberToObject(jbs, ble_scan_meta_current[BT_SCAN_SCAN_WINDOW].key,       _blescan_settings.scan_window);
    cJSON_AddItemToObject(root, "scanner", jbs);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return ESP_ERR_NO_MEM;

    *out_json = s; // caller must free()
    return ESP_OK;
}

esp_err_t settings_export_meta_json(char **out_json) {
    if (!out_json) return ESP_ERR_INVALID_ARG;

    if(_auth_status != AUTH_STATUS_USER && _auth_status != AUTH_STATUS_DEV) {
        return ESP_ERR_NOT_ALLOWED;
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) return ESP_ERR_NO_MEM;
    // meta information: describe allowed types / lengths / ranges for UI
    cJSON *m_wifi = cJSON_CreateObject();
    if (!m_wifi) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }

    // build wifi meta from table
    cJSON *m = meta_table_to_json(wifi_meta_current);
    if (!m) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddItemToObject(root, "wifi", m);
//===================================================================
    cJSON *m_settings = cJSON_CreateObject();
    if (!m_settings) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    // build settings meta from table
    cJSON *ms = meta_table_to_json(settings_meta_current);
    if (!ms) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddItemToObject(root, "settings", ms);
//====================================================================
    cJSON *m_bletx = cJSON_CreateObject();
    if (!m_bletx) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    // build ble tx meta from table
    cJSON *mbt = meta_table_to_json(ble_tx_meta_current);
    if (!mbt) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddItemToObject(root, "advertiser", mbt);
//====================================================================
    cJSON *m_blescan = cJSON_CreateObject();
    if (!m_blescan) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    // build ble scan meta from table
    cJSON *mbs = meta_table_to_json(ble_scan_meta_current);
    if (!mbs) { cJSON_Delete(root); return ESP_ERR_NO_MEM; }
    cJSON_AddItemToObject(root, "scanner", mbs);

    char *s = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!s) return ESP_ERR_NO_MEM;

    *out_json = s; // caller must free()
    return ESP_OK;
}

/**
 * @brief Проверка числового значения по meta ДО приведения типа
 * 
 * Проверяет editable и диапазон значения до записи в структуру.
 * Это предотвращает проблемы с переполнением при приведении double -> uint8/int8.
 * 
 * @param meta  Указатель на meta-описание поля
 * @param value Значение из JSON (double)
 * @return true если значение можно записать (editable и в диапазоне)
 */
static bool check_json_value_by_meta(const meta_field_t *meta, double value)
{
    if (!meta || !meta->editable) {
        return false;
    }
    
    // Проверяем диапазон до приведения типа
    if (value < (double)meta->min || value > (double)meta->max) {
        ESP_LOGW(TAG, "Field '%s' out of range: %.0f (min=%d, max=%d)",
                 meta->key, value, meta->min, meta->max);
        return false;
    }
    
    return true;
}

/**
 * @brief Проверка строкового значения по meta
 * 
 * @param meta  Указатель на meta-описание поля
 * @param str   Строка из JSON
 * @param max_size Максимальный размер буфера (включая '\0')
 * @return true если значение можно записать
 */
static bool check_json_string_by_meta(const meta_field_t *meta, const char *str, size_t max_size)
{
    if (!meta || !meta->editable || !str) {
        return false;
    }
    
    size_t len = strnlen(str, max_size);
    
    if (meta->min > 0 && len < (size_t)meta->min) {
        ESP_LOGW(TAG, "Field '%s' too short: %zu (min=%d)", meta->key, len, meta->min);
        return false;
    }
    if (meta->max > 0 && len > (size_t)meta->max) {
        ESP_LOGW(TAG, "Field '%s' too long: %zu (max=%d)", meta->key, len, meta->max);
        return false;
    }
    
    return true;
}

/**
 * @brief Проверка булевого значения по meta (только editable)
 */
static bool check_json_bool_by_meta(const meta_field_t *meta)
{
    return (meta && meta->editable);
}

esp_err_t settings_import_json(const char *json, uint8_t save_to_flash) {
    if (!json) return ESP_ERR_NOT_FOUND;

    if(_auth_status != AUTH_STATUS_USER && _auth_status != AUTH_STATUS_DEV) {
        return ESP_ERR_NOT_ALLOWED;
    }

    cJSON *root = cJSON_Parse(json);
    if (!root) {
        printf("Error parsing JSON: %s END\n", json);
        return ESP_ERR_INVALID_ARG;
    }

    // Temporaries — копируем текущие настройки, нередактируемые поля останутся без изменений
    settings_t new_settings = _settings;
    wifi_settings_t new_wifi = _wifi_settings;
    bletx_settings_t new_bletx = _bletx_settings;
    blescan_settings_t new_blescan = _blescan_settings;

    const meta_field_t *m;
    cJSON *jv;

    cJSON *js = cJSON_GetObjectItemCaseSensitive(root, "settings");
    if (js && cJSON_IsObject(js)) {
        m = &settings_meta_current[SETTINGS_DEBUG_LOG_LEVEL];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_settings.debug_log_level = (uint8_t)jv->valuedouble;
        }

        m = &settings_meta_current[SETTINGS_MIFARE_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_settings.mifare_enabled = cJSON_IsTrue(jv);
        }

        m = &settings_meta_current[SETTINGS_EMMARINE_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_settings.emmarine_enabled = cJSON_IsTrue(jv);
        }

        m = &settings_meta_current[SETTINGS_BLE_SCAN_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_settings.ble_scan_enabled = cJSON_IsTrue(jv);
        }

        m = &settings_meta_current[SETTINGS_BLE_TX_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_settings.ble_tx_enabled = cJSON_IsTrue(jv);
        }

        m = &settings_meta_current[SETTINGS_RS485_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_settings.rs485_enabled = cJSON_IsTrue(jv);
        }

        m = &settings_meta_current[SETTINGS_LED_BRIGHTNESS];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_settings.led_brightness = (uint8_t)jv->valuedouble;
        }

        m = &settings_meta_current[SETTINGS_BUZZER_VOL];
        jv = cJSON_GetObjectItemCaseSensitive(js, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_settings.buzzer_vol = (uint8_t)jv->valuedouble;
        }
    }

    /* Parse wifi settings */
    cJSON *jw = cJSON_GetObjectItemCaseSensitive(root, "wifi");
    if (jw && cJSON_IsObject(jw)) {
        m = &wifi_meta_current[WIFI_AP_SSID];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsString(jv) && check_json_string_by_meta(m, jv->valuestring, sizeof(new_wifi.ap_ssid))) {
            strncpy(new_wifi.ap_ssid, jv->valuestring, sizeof(new_wifi.ap_ssid)-1);
        }

        m = &wifi_meta_current[WIFI_AP_PASSWORD];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsString(jv) && check_json_string_by_meta(m, jv->valuestring, sizeof(new_wifi.ap_password.pswd))) {
            strncpy((char *)new_wifi.ap_password.pswd, jv->valuestring, sizeof(new_wifi.ap_password.pswd)-1);
        }

        m = &wifi_meta_current[WIFI_STA_SSID];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsString(jv) && check_json_string_by_meta(m, jv->valuestring, sizeof(new_wifi.sta_ssid))) {
            strncpy(new_wifi.sta_ssid, jv->valuestring, sizeof(new_wifi.sta_ssid)-1);
        }

        m = &wifi_meta_current[WIFI_STA_PASSWORD];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsString(jv) && check_json_string_by_meta(m, jv->valuestring, sizeof(new_wifi.sta_password))) {
            strncpy(new_wifi.sta_password, jv->valuestring, sizeof(new_wifi.sta_password)-1);
        }

        m = &wifi_meta_current[WIFI_ATTEMPTS_TO_CONNECT];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_wifi.attempts_to_connect = (uint8_t)jv->valuedouble;
        }

        m = &wifi_meta_current[WIFI_AP_TIMEOUT_SEC];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_wifi.ap_timeout_sec = (uint16_t)jv->valuedouble;
        }

        m = &wifi_meta_current[WIFI_AUTO_CONNECT];
        jv = cJSON_GetObjectItemCaseSensitive(jw, m->key);
        if (cJSON_IsBool(jv) && check_json_bool_by_meta(m)) {
            new_wifi.auto_connect = cJSON_IsTrue(jv);
        }
    }

    /* Parse ble tx settings */
    cJSON *jbt = cJSON_GetObjectItemCaseSensitive(root, "advertiser");
    if (jbt && cJSON_IsObject(jbt)) {
        m = &ble_tx_meta_current[BT_TX_SET_ID];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.set_id = (uint8_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_ADV_SERVICEID];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.adv_serviceid = (uint16_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_SERVICES_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.services_enabled = (uint8_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_GROUPID];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.groupid = (uint8_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_POWER];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.power = (int8_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_INTERVAL_MS];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.interval_ms = (uint16_t)jv->valuedouble;
        }

        m = &ble_tx_meta_current[BT_TX_PHY_MODE];
        jv = cJSON_GetObjectItemCaseSensitive(jbt, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_bletx.phy_mode = (uint8_t)jv->valuedouble;
        }
    }

    /* Parse ble scan settings */
    cJSON *jbs = cJSON_GetObjectItemCaseSensitive(root, "scanner");
    if (jbs && cJSON_IsObject(jbs)) {
        m = &ble_scan_meta_current[BT_SCAN_SET_ID];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.set_id = (uint8_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_ADV_SERVICEID];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.adv_serviceid = (uint16_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_SERVICES_ENABLED];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.services_enabled = (uint8_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_GROUPID_LO];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.groupid_lo = (uint8_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_GROUPID_HI];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.groupid_hi = (uint8_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_RSSI];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.rssi = (int8_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_SCAN_ITVL];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.scan_itvl = (uint16_t)jv->valuedouble;
        }

        m = &ble_scan_meta_current[BT_SCAN_SCAN_WINDOW];
        jv = cJSON_GetObjectItemCaseSensitive(jbs, m->key);
        if (cJSON_IsNumber(jv) && check_json_value_by_meta(m, jv->valuedouble)) {
            new_blescan.scan_window = (uint16_t)jv->valuedouble;
        }
    }

    esp_err_t err = settings_save_all(&new_settings, &new_wifi, &new_bletx, &new_blescan, save_to_flash);

    cJSON_Delete(root);

    return err;
}

esp_err_t settings_factory_reset(uint8_t auth) {
    //esp_err_t err;

    // Проверка авторизации
    if(auth) {
        if (_auth_status != AUTH_STATUS_USER && _auth_status != AUTH_STATUS_DEV) {
            return ESP_ERR_NOT_ALLOWED;
        }
    }

    wifi_load_defaults();
    wifi_save_to_nvs();
    bletx_load_defaults();
    bletx_save_to_nvs();
    blescan_load_defaults();
    blescan_save_to_nvs();
    settings_load_defaults();
    settings_save_to_nvs();

    // evt.type = EVT_SETTINGS_FACTORY_RESET;
    // event_bus_post(&evt);

    return ESP_OK;
}