#pragma once
#include "esp_http_server.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Запускает DNS сервер для captive portal
 * Все DNS запросы будут перенаправляться на IP точки доступа
 */
void captive_portal_start_dns(void);

/**
 * @brief Останавливает DNS сервер
 */
void captive_portal_stop_dns(void);

/**
 * @brief Регистрирует HTTP обработчики для captive portal detection
 * @param server HTTP сервер
 */
void captive_portal_register_handlers(httpd_handle_t server);

/**
 * @brief Запускает HTTPS сервер для captive portal (порт 443)
 * Необходим для Android/Samsung которые используют HTTPS проверку
 */
void captive_portal_start_https(void);

/**
 * @brief Останавливает HTTPS сервер
 */
void captive_portal_stop_https(void);

#ifdef __cplusplus
}
#endif
