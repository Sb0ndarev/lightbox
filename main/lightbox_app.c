#include "lightbox_app.h"
#include "esp_log.h"
#include "webserver.h"
#include "settings.h"
#include <string.h>
#include "version.h"
#include "vin_measure.h"
#include "event_bus.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "factory.h"
#include "console.h"
#include "dfw_lib.h"
#include "esp_mac.h"

#include "wifi_manager.h"

static const char* TAG = "LIGHTBOX";

static settings_t settings = {0};
static uint32_t serial = 0;

/* AP auto-shutdown timer */
static esp_timer_handle_t s_ap_timeout_timer = NULL;

//static ibeacon_t rfid_adv_data = {0};

//void prepare_adv_init_data(ibeacon_t *adv_data);

static void restart_task(void *pv);
static void ap_timeout_start(void);
static void ap_timeout_stop(void);

/**
 * @brief Обработчик всех событий шины (центральная логика всей программы)
 */
static void app_event_handler(const app_event_t *event, void *ctx)
{
    (void)ctx;
    
    switch (event->type) { 
    case EVT_SYSTEM_RESTART_REQ:
        ESP_LOGW(TAG, "[EVT] System restart requested by %s, delay=%lu ms",
                 event_bus_module_to_str(event->source),
                 (unsigned long)event->data.restart.delay_ms);
        // Запускаем задачу отложенной перезагрузки
        xTaskCreate(restart_task, "sys_restart", 2048, 
                    (void *)(uintptr_t)event->data.restart.delay_ms, 2, NULL);
        break;

    case EVT_WIFI_AP_STARTED:
        ESP_LOGI(TAG, "[EVT] WiFi AP mode started");
        /* Запуск таймера автоотключения */
        ap_timeout_start();
        break;

    case EVT_WIFI_AP_STOPPED:
        ESP_LOGI(TAG, "[EVT] WiFi AP mode stopped");
        /* Остановка таймера при выключении AP */
        ap_timeout_stop();
        break;

    case EVT_WIFI_CLIENT_CONNECTED:
        ESP_LOGI(TAG, "[EVT] WiFi client connected to AP");
        /* Клиент подключен — останавливаем таймер */
        ap_timeout_stop();
        break;

    case EVT_WIFI_CLIENT_DISCONNECTED:
        ESP_LOGI(TAG, "[EVT] WiFi client disconnected from AP");
        /* Клиент отключился — перезапускаем таймер */
        ap_timeout_start();
        break;

    case EVT_SETTINGS_UPDATED:
        ESP_LOGI(TAG, "[EVT] Settings updated: %s,%s,%s,%s",
                 event->data.settings.settings_modified ? "main " : "",
                 event->data.settings.wifi_modified ? "wifi " : "",
                 event->data.settings.bletx_modified ? "ble_tx " : "",
                 event->data.settings.blescan_modified ? "ble_scan " : "");
        settings = settings_get();
        esp_log_level_set("*", settings.debug_log_level);
        /* TODO */
        break;

    case EVT_SETTINGS_AUTH_USER:
        ESP_LOGI(TAG, "[EVT] Authenticated as USER");
        break;

    case EVT_SETTINGS_AUTH_DEV:
        console_register_dev_commands();
        ESP_LOGI(TAG, "[EVT] Authenticated as DEV");
        break;
    
    case EVT_SETTINGS_AUTH_FAIL:
        console_unregister_dev_commands();
        ESP_LOGW(TAG, "[EVT] Authentication FAILED");
        break;  

    case EVT_SETTINGS_AUTH_IDLE:
        ESP_LOGI(TAG, "[EVT] Authentication IDLE");
        break;

    case EVT_OTA_UPDATE_REQ:
        ESP_LOGI(TAG, "[EVT] OTA update requested");
        /* Останавливаем BLE сканирование и advertising для освобождения радиоканала */
        //ble_stop_all();
        break;

    case EVT_SYSTEM_ERROR:
        ESP_LOGE(TAG, "[EVT] Error in %s: %ld - %s",
                 event_bus_module_to_str(event->source),
                 (long)event->data.error.error_code,
                 event->data.error.message);
        switch (event->source) {
            case MODULE_FACTORY:
                if(event->data.error.error_code == ESP_ERR_NOT_FOUND) {
                    factory_run_fct_tests();
                    #ifndef APP_RELEASE
                        uint32_t serial = 16777216; //смещение 0x01000000
                        uint8_t mac[6] = {0};
                        if (esp_read_mac(mac, ESP_MAC_BT) != ESP_OK) {
                            ESP_LOGE(TAG, "Failed to rd MAC");
                        }
                        serial += ((mac[4] << 8) | mac[5]);
                        factory_set_serial_number_DEBUG(serial);
                        settings_set_backup_pswd(serial);
                    #endif
                }
                break;
            case MODULE_WIFI:
                break;
            default:    
            break;
        }
        break;
        
    default:
        ESP_LOGD(TAG, "[EVT] %s (0x%02X)",
                 event_bus_type_to_str(event->type),
                 event->type);
        break;
    }
}

void lightbox_init(void) {

    crc_table_init();
    AesSetKey((uint8_t *)TAG);
    // Инициализация компонентов основного приложения
    // Инициализация шины событий (должна быть раньше других компонентов)
    esp_err_t err = event_bus_init();
    if (err == ESP_OK) {
        // Подписка на все события для отладки
        esp_err_t sub_err = event_bus_subscribe_all(app_event_handler, NULL);
        ESP_LOGI(TAG, "Event bus initialized, subscribe_all result: %d", sub_err);
    } else {
        ESP_LOGE(TAG, "Failed to init event bus: %d", err);
    }
    settings_init();
    settings = settings_get();
    factory_init();
    factory_get_serial_number(&serial);
    
    esp_log_level_set("*", settings.debug_log_level);

    wifi_init();
    webInterface_start();
    ESP_LOGI(TAG, "lightbox started v%d.%d.%d_%d", V_MAJOR, V_MINOR, V_PATCH, V_BUILD); 
}

/**
 * @brief Callback таймера автоотключения AP
 */
static void ap_timeout_callback(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "AP timeout expired, shutting down WiFi");
    wifi_manager_deinit();
}

/**
 * @brief Запустить таймер автоотключения AP
 */
static void ap_timeout_start(void)
{
    wifi_settings_t wifi_settings = settings_get_wifi();

    if (wifi_settings.ap_timeout_sec == 0) {
        ESP_LOGI(TAG, "AP timeout disabled (ap_timeout_sec=0)");
        return;
    }
    
    if (s_ap_timeout_timer == NULL) {
        const esp_timer_create_args_t timer_args = {
            .callback = ap_timeout_callback,
            .arg = NULL,
            .dispatch_method = ESP_TIMER_TASK,
            .name = "ap_timeout"
        };
        esp_err_t err = esp_timer_create(&timer_args, &s_ap_timeout_timer);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to create AP timeout timer: %s", esp_err_to_name(err));
            return;
        }
    }
    
    /* Остановить если уже запущен */
    esp_timer_stop(s_ap_timeout_timer);
    
    uint64_t timeout_us = (uint64_t)wifi_settings.ap_timeout_sec * 1000000ULL;
    esp_err_t err = esp_timer_start_once(s_ap_timeout_timer, timeout_us);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "AP timeout timer started: %u sec", wifi_settings.ap_timeout_sec);
    } else {
        ESP_LOGE(TAG, "Failed to start AP timeout timer: %s", esp_err_to_name(err));
    }
}

/**
 * @brief Остановить таймер автоотключения AP
 */
static void ap_timeout_stop(void)
{
    if (s_ap_timeout_timer != NULL) {
        esp_timer_stop(s_ap_timeout_timer);
        ESP_LOGI(TAG, "AP timeout timer stopped");
    }
}

/**
 * @brief Задача отложенной перезагрузки
 */
static void restart_task(void *pv)
{
    uint32_t delay_ms = (uint32_t)(uintptr_t)pv;
    ESP_LOGW(TAG, "System will restart in %lu ms", (unsigned long)delay_ms);
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
    esp_restart();
}