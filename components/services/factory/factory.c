#include "factory.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "event_bus.h"
#include <string.h>

static const char *TAG = "FACTORY";

#define FACTORY_NVS_NAMESPACE   "factory"
#define FACTORY_NVS_KEY_SERIAL  "serial"
#define MODULE MODULE_FACTORY

static bool _initialized = false;
static uint32_t _serial_number = 0;
static factory_test_result_t _fct_result = FACTORY_TEST_NOT_RUN;

/* ─────────────────────────────────────────────────────────────────────────────
 *  Factory Test State - битовая маска пройденных тестов
 * ───────────────────────────────────────────────────────────────────────────── */
#define GROUP_FOR_TEST          (0xFA)    ///< Группа BLE меток для теста
#define FCT_BIT_MIFARE_OK   (1 << 0)  ///< Бит 0: RFID карта обнаружена
#define FCT_BIT_EMMARINE_OK   (1 << 1)  ///< Бит 1: EM Marine карта обнаружена
#define FCT_BIT_TAG_DETECTED    (1 << 2)  ///< Бит 2: BLE метка обнаружена
// #define FCT_BIT_RS485_RX        (1 << 3)  ///< Бит 3: RS485 приём работает
// #define FCT_BIT_RS485_TX        (1 << 4)  ///< Бит 4: RS485 передача работает
#define FCT_ALL_TESTS_MASK      (FCT_BIT_MIFARE_OK | FCT_BIT_EMMARINE_OK | FCT_BIT_TAG_DETECTED)    ///< Маска активных тестов (биты 0-4)

static uint8_t _test_state = 0;
static bool _test_mode_active = false;

/**
 * @brief Обработчик событий для фабричных тестов
 */
static void factory_event_handler(const app_event_t *event, void *ctx)
{
    // (void)ctx;
    
    // if (!_test_mode_active) {
    //     return;
    // }
    
    // switch (event->type) {
    //     case EVT_CARD_INSERTED:
    //         if(event->data.tag.tag.family == SENSOR_FAMILY_MIFARE) {
    //             if (!(_test_state & FCT_BIT_MIFARE_OK)) {
    //                 _test_state |= FCT_BIT_MIFARE_OK;
    //                 //ESP_LOGI(TAG, "FCT: MIFARE card detected [0x%02X]", _test_state);
    //             }
    //         } else if(event->data.tag.tag.family == SENSOR_FAMILY_EM) {
    //             if (!(_test_state & FCT_BIT_EMMARINE_OK)) {
    //                 _test_state |= FCT_BIT_EMMARINE_OK;
    //                 //ESP_LOGI(TAG, "FCT: EM Marine card detected [0x%02X]", _test_state);
    //             }
    //         }
    //         break;
            
    //     case EVT_TAG_DETECTED:
    //         if (!(_test_state & FCT_BIT_TAG_DETECTED)) {
    //             if((event->data.tag.tag.data.ble.rssi < -70) && (event->data.tag.tag.data.ble.groupid == GROUP_FOR_TEST)) {
    //                  _test_state |= FCT_BIT_TAG_DETECTED;
    //                 //ESP_LOGI(TAG, "FCT: BLE tag detected [0x%02X]", _test_state);
    //                 // Игнорируем слабый сигнал
    //                 break;
    //             }
    //         }
    //         break;
            
    //     // case EVT_COMM_RS485_RX:
    //     //     if (!(_test_state & FCT_BIT_RS485_RX)) {
    //     //         _test_state |= FCT_BIT_RS485_RX;
    //     //         //ESP_LOGI(TAG, "FCT: RS485 RX ok [0x%02X]", _test_state);
    //     //     }
    //     //     break;
            
    //     // case EVT_COMM_RS485_TX:
    //     //     if (!(_test_state & FCT_BIT_RS485_TX)) {
    //     //         _test_state |= FCT_BIT_RS485_TX;
    //     //         //ESP_LOGI(TAG, "FCT: RS485 TX ok [0x%02X]", _test_state);
    //     //     }
    //     //     break;
            
    //     default:
    //         break;
    // }
    
    // /* Проверка: все тесты пройдены (все биты = 1) */
    // if (_test_state == FCT_ALL_TESTS_MASK) {
    //     _test_mode_active = false;
    //     _fct_result = FACTORY_TEST_PASS;
        
    //     app_event_t evt = {
    //         .type = EVT_FCT_COMPLETE,
    //         .source = MODULE_FACTORY,
    //     };
    //     event_bus_post(&evt);
    // }
}

/**
 * @brief Подписка на события для фабричных тестов
 */
static esp_err_t factory_subscribe_events(void)
{
    static const event_type_t fct_events[] = {
        EVT_CARD_INSERTED,
        EVT_TAG_DETECTED,
        EVT_COMM_RS485_RX,
        EVT_COMM_RS485_TX
    };
    
    esp_err_t err = event_bus_subscribe_multiple(
        fct_events, 
        sizeof(fct_events) / sizeof(fct_events[0]),
        factory_event_handler, 
        NULL
    );
    
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to subscribe to FCT events: %s", esp_err_to_name(err));
    }
    
    return err;
}

esp_err_t factory_init(void)
{
    if (_initialized) {
        return ESP_OK;
    }
    
    if(ESP_OK != factory_get_serial_number(&_serial_number)) {
        //ESP_LOGE(TAG, "Device not provisioned (no serial number)");
        app_event_t evt = {
            .type = EVT_SYSTEM_ERROR,
            .source = MODULE_FACTORY,
            .data.error = {
                .error_code = ESP_ERR_NOT_FOUND,
            }
        };
        strncpy(evt.data.error.message, "Factory SN not set", sizeof(evt.data.error.message) - 1);
        evt.data.error.message[sizeof(evt.data.error.message) - 1] = '\0';
        event_bus_post(&evt);
    } else {
        ESP_LOGI(TAG, "Factory SN: %lu", (unsigned long)_serial_number);
        _fct_result = FACTORY_TEST_PASS;
    }
    //ESP_LOGI(TAG, "Factory module initialized");
    _initialized = true;
    
    return ESP_OK;
}

esp_err_t factory_get_serial_number(uint32_t *serial_number)
{
    esp_err_t err;
    nvs_handle_t handle;

    if(_serial_number != 0) {
        *serial_number = _serial_number;
        return ESP_OK;
    }

    if (serial_number == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    
    err = nvs_open(FACTORY_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "NVS namespace not found: %s", esp_err_to_name(err));
        return ESP_ERR_NOT_FOUND;
    }
    
    err = nvs_get_u32(handle, FACTORY_NVS_KEY_SERIAL, serial_number);
    nvs_close(handle);
    
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "Serial number not found: %s", esp_err_to_name(err));
        return ESP_ERR_NOT_FOUND;
    }
    
    return ESP_OK;
}

esp_err_t factory_set_serial_number(uint32_t serial_number)
{
    esp_err_t err;
    nvs_handle_t handle;
    
    if(_serial_number != 0) {
        ESP_LOGE(TAG, "Serial number already set: %lu", (unsigned long)_serial_number);
        return ESP_ERR_INVALID_STATE;
    }

    if(FACTORY_TEST_PASS != _fct_result) {
        ESP_LOGE(TAG, "Factory tests failed, cannot set serial number");
        return ESP_ERR_INVALID_STATE;
    }

    if (serial_number == 0) {
        ESP_LOGE(TAG, "Invalid serial number: 0");
        return ESP_ERR_INVALID_ARG;
    }
    
    err = nvs_open(FACTORY_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return err;
    }
    
    err = nvs_set_u32(handle, FACTORY_NVS_KEY_SERIAL, serial_number);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write serial: %s", esp_err_to_name(err));
        nvs_close(handle);
        return err;
    }
    _serial_number = serial_number;
    err = nvs_commit(handle);
    nvs_close(handle);
    
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Serial number set: %lu", (unsigned long)serial_number);
    }
    
    return err;
}

esp_err_t factory_set_serial_number_DEBUG(uint32_t serial_number)
{
    esp_err_t err;
    nvs_handle_t handle;

    if (serial_number == 0) {
        ESP_LOGE(TAG, "Invalid serial number: 0");
        return ESP_ERR_INVALID_ARG;
    }
    
    err = nvs_open(FACTORY_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return err;
    }
    
    err = nvs_set_u32(handle, FACTORY_NVS_KEY_SERIAL, serial_number);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to write serial: %s", esp_err_to_name(err));
        nvs_close(handle);
        return err;
    }
    _serial_number = serial_number;
    err = nvs_commit(handle);
    nvs_close(handle);
    
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Serial number set: %lu", (unsigned long)serial_number);
    }
    
    return err;
}

/**
 * @brief Задача запуска фабричных тестов (выполняется асинхронно)
 */
static void factory_fct_task(void *arg)
{
    (void)arg;
    
    ESP_LOGI(TAG, "Running factory diagnostics...");
    
    /* Сброс состояния тестов */
    _test_state = 0;
    
    /* Подписка на события для фабричных тестов */
    factory_subscribe_events();
    
    /* Активация режима тестирования - обработчик начнёт регистрировать события */
    _test_mode_active = true;
    
    vTaskDelete(NULL);
}

factory_test_result_t factory_run_fct_tests(void)
{
    /* Запуск тестов в отдельной задаче, чтобы не блокировать event_bus диспетчер */
    xTaskCreate(factory_fct_task, "fct_start", 2048, NULL, 5, NULL);
    
    return _fct_result;
}
