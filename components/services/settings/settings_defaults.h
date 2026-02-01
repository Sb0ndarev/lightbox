#pragma once

#include "settings.h"
#include "esp_log.h"

// ============ WiFi Defaults ============
/* дефайны здесь на тот случай, если захочется вынести дефолтные настройки в kconfig*/
#define WIFI_DEFAULTS_AP_SSID           "RFID_ReaderAP_"
#define WIFI_DEFAULTS_AP_PASSWORD       "12345678"
#define WIFI_DEFAULTS_STA_SSID          ""
#define WIFI_DEFAULTS_STA_PASSWORD      ""
#define WIFI_DEFAULTS_ATTEMPTS          3
#define WIFI_DEFAULTS_AP_TIMEOUT_SEC    120
#define WIFI_DEFAULTS_AUTO_CONNECT      1

static const wifi_settings_t WIFI_DEFAULTS = {
    .ap_ssid = WIFI_DEFAULTS_AP_SSID,
    .ap_password = { .pswd = WIFI_DEFAULTS_AP_PASSWORD },
    .sta_ssid = WIFI_DEFAULTS_STA_SSID,
    .sta_password = WIFI_DEFAULTS_STA_PASSWORD,
    .attempts_to_connect = WIFI_DEFAULTS_ATTEMPTS,
    .ap_timeout_sec = WIFI_DEFAULTS_AP_TIMEOUT_SEC,
    .auto_connect = WIFI_DEFAULTS_AUTO_CONNECT,
    //.reserved = {0},
};

// ============ BLE Tx Defaults ============
#define BLE_TX_SET_ID                    15
#define BLE_TX_DEFAULTS_ADV_SERVICEID    0x1815  // custom service ID for identification during scanning
#define BLE_TX_DEFAULTS_SERVICES_ENABLED 0x00    
#define BLE_TX_DEFAULTS_GROUPID          1
#define BLE_TX_DEFAULTS_POWER            6
#define BLE_TX_DEFAULTS_INTERVAL_MS      890
#define BLE_TX_DEFAULTS_PHY_MODE         0

static const bletx_settings_t BLE_TX_DEFAULTS = {
    .set_id = BLE_TX_SET_ID,
    .adv_serviceid = BLE_TX_DEFAULTS_ADV_SERVICEID, // custom service ID for identification during scanning
    .services_enabled = BLE_TX_DEFAULTS_SERVICES_ENABLED,
    .groupid = BLE_TX_DEFAULTS_GROUPID,
    .power = BLE_TX_DEFAULTS_POWER,
    .interval_ms = BLE_TX_DEFAULTS_INTERVAL_MS,
    .phy_mode = BLE_TX_DEFAULTS_PHY_MODE,
    .reserved = {0},
};

// ============ BLE Scan Defaults ============
#define BLE_SCAN_SET_ID                    BLE_TX_SET_ID
#define BLE_SCAN_DEFAULTS_ADV_SERVICEID    BLE_TX_DEFAULTS_ADV_SERVICEID  // custom service ID for identification during scanning
#define BLE_SCAN_DEFAULTS_SERVICES_ENABLED 0x00    
#define BLE_SCAN_DEFAULTS_GROUPID_LO       1
#define BLE_SCAN_DEFAULTS_GROUPID_HI       255
#define BLE_SCAN_DEFAULTS_RSSI             -127
#define BLE_SCAN_DEFAULTS_SCAN_ITVL        400
#define BLE_SCAN_DEFAULTS_SCAN_WINDOW      90  

static const blescan_settings_t BLE_SCAN_DEFAULTS = {
    .set_id = BLE_SCAN_SET_ID,
    .adv_serviceid = BLE_SCAN_DEFAULTS_ADV_SERVICEID, // custom service ID for identification during scanning
    .services_enabled = BLE_SCAN_DEFAULTS_SERVICES_ENABLED,
    .groupid_lo = BLE_SCAN_DEFAULTS_GROUPID_LO,
    .groupid_hi = BLE_SCAN_DEFAULTS_GROUPID_HI,
    .rssi = BLE_SCAN_DEFAULTS_RSSI,
    .scan_itvl = BLE_SCAN_DEFAULTS_SCAN_ITVL,
    .scan_window = BLE_SCAN_DEFAULTS_SCAN_WINDOW,
    .reserved = {0},
};

// ============ Main Settings Defaults ============
// Log levels: ESP_LOG_NONE(0), ESP_LOG_ERROR(1), ESP_LOG_WARN(2), 
//             ESP_LOG_INFO(3), ESP_LOG_DEBUG(4), ESP_LOG_VERBOSE(5)
#define SETTINGS_DEFAULTS_DEBUG_LOG_LEVEL       ESP_LOG_INFO
#define SETTINGS_DEFAULTS_MASTER_PASSWORD       "12345678"
#define SETTINGS_DEFAULTS_MIFARE_ENABLED        1
#define SETTINGS_DEFAULTS_EMMARINE_ENABLED      1
#define SETTINGS_DEFAULTS_BLE_SCAN_ENABLED      1
#define SETTINGS_DEFAULTS_BLE_TX_ENABLED        1
#define SETTINGS_DEFAULTS_RS485_ENABLED         1
#define SETTINGS_DEFAULTS_LED_BRIGHTNESS        50
#define SETTINGS_DEFAULTS_BUZZER_VOL            2

static const settings_t SETTINGS_DEFAULTS = {
    .version = SETTINGS_STRUCTURE_VERSION,
    .debug_log_level = SETTINGS_DEFAULTS_DEBUG_LOG_LEVEL,
    .mifare_enabled = SETTINGS_DEFAULTS_MIFARE_ENABLED,
    .emmarine_enabled = SETTINGS_DEFAULTS_EMMARINE_ENABLED,
    .ble_scan_enabled = SETTINGS_DEFAULTS_BLE_SCAN_ENABLED,
    .ble_tx_enabled = SETTINGS_DEFAULTS_BLE_TX_ENABLED,
    .rs485_enabled = SETTINGS_DEFAULTS_RS485_ENABLED,
    .led_brightness = SETTINGS_DEFAULTS_LED_BRIGHTNESS,
    .buzzer_vol = SETTINGS_DEFAULTS_BUZZER_VOL,
    .reserved = {0},
};

static const pswd_settings_t PSWD_DEFAULTS = {
    .pswd = WIFI_DEFAULTS_AP_PASSWORD, // 15 characters + null-terminator
};

