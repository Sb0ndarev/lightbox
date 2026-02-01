#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/**
 * @brief Результат самодиагностики
 */
typedef enum {
    FACTORY_TEST_PASS = 0,      ///< Тест пройден
    FACTORY_TEST_FAIL,          ///< Тест не пройден
    FACTORY_TEST_SKIP,          ///< Тест пропущен
    FACTORY_TEST_NOT_RUN        ///< Тест не выполнялся
} factory_test_result_t;

/**
 * @brief Инициализация модуля factory
 * 
 * @return ESP_OK при успехе
 */
esp_err_t factory_init(void);

/**
 * @brief Получение серийного номера устройства
 * 
 * @param[out] serial_number указатель для записи серийного номера
 * @return ESP_OK при успехе, ESP_ERR_NOT_FOUND если не записан
 */
esp_err_t factory_get_serial_number(uint32_t *serial_number);

/**
 * @brief Запись серийного номера в NVS (только после успешной диагностики)
 * 
 * @param serial_number серийный номер устройства
 * @return ESP_OK при успехе
 */
esp_err_t factory_set_serial_number(uint32_t serial_number);

/**
 * @brief Запись серийного номера в NVS принудительно
 * 
 * @param serial_number серийный номер устройства
 * @return ESP_OK при успехе
 */
esp_err_t factory_set_serial_number_DEBUG(uint32_t serial_number);

/**
 * @brief Запуск полной самодиагностики
 * 
 * Активирует режим тестирования и начинает регистрировать события:
 * - EVT_CARD_INSERTED (RFID карта EM и MIFARE)
 * - EVT_TAG_DETECTED (BLE метка)
 * - EVT_COMM_RS485_RX (приём RS485)
 * - EVT_COMM_RS485_TX (передача RS485)
 * 
 * @return FACTORY_TEST_PASS если все тесты пройдены
 */
factory_test_result_t factory_run_fct_tests(void);