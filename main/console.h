#pragma once

#include "esp_err.h"

/**
 * @brief Инициализация консоли
 * @return ESP_OK при успехе
 */
esp_err_t console_init(void);

/**
 * @brief Запуск задачи консоли (REPL)
 */
void console_start(void);

/**
 * @brief регистрация консольных команд разработчика
 */
void console_register_dev_commands(void);

/**
 * @brief Отмена регистрации консольных команд разработчика
 * 
 */
void console_unregister_dev_commands(void);

