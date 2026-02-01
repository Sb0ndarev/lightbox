/**
 * @file captive_portal.c
 * @brief Captive Portal для всех основных платформ
 *
 * Поддерживаемые платформы и их проверочные URL:
 * 
 * | Платформа        | URL                                              | Ожидаемый ответ (интернет есть)     |
 * |------------------|--------------------------------------------------|-------------------------------------|
 * | Android          | /generate_204                                    | HTTP 204 No Content                 |
 * | iOS / macOS      | /hotspot-detect.html                             | HTML с текстом "Success"            |
 * | Windows 10/11    | /connecttest.txt                                 | "Microsoft Connect Test"            |
 * | Windows (старые) | /ncsi.txt                                        | "Microsoft NCSI"                    |
 * | Linux (GNOME)    | /check_network_status.txt                        | "NetworkManager is online"          |
 * | Firefox          | /success.txt                                     | "success\n"                         |
 * | Chrome OS        | /generate_204                                    | HTTP 204 No Content                 |
 *
 * Логика работы:
 * - DNS сервер перенаправляет все запросы на IP ESP32
 * - При получении проверочного запроса возвращаем "неправильный" ответ (302 редирект)
 * - ОС определяет captive portal и открывает встроенный браузер
 * - Браузер получает редирект на главную страницу устройства
 */

#include "captive_portal.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include <string.h>

static const char *TAG = "CAPTIVE";

#define DNS_PORT 53
#define DNS_MAX_PACKET_SIZE 512
#define DNS_TASK_STACK_SIZE 4096
#define DNS_TASK_PRIORITY 5
#define DNS_SHUTDOWN_TIMEOUT_MS 1000
#define DNS_SHUTDOWN_POLL_MS 20

/* DNS packet header structure */
typedef struct __attribute__((packed)) {
    uint16_t id;
    uint16_t flags;
    uint16_t qcount;
    uint16_t ans;
    uint16_t auth;
    uint16_t add;
} dns_header_t;

static TaskHandle_t s_dns_task_handle = NULL;
static volatile int s_dns_sock = -1;
static volatile bool s_dns_running = false;

/* ─────────────────────────────────────────────────────────────────────────────
 *  DNS Server
 * ───────────────────────────────────────────────────────────────────────────── */

/**
 * @brief Создаёт и привязывает UDP сокет для DNS сервера
 * @return дескриптор сокета или -1 при ошибке
 */
static int dns_create_socket(void)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Failed to create DNS socket: errno %d", errno);
        return -1;
    }

    /* Разрешаем переиспользование адреса */
    int reuse = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    /* Устанавливаем таймаут на чтение для корректного завершения */
    struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY)
    };

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "Failed to bind DNS socket: errno %d", errno);
        close(sock);
        return -1;
    }

    return sock;
}

/**
 * @brief Формирует DNS ответ с указанным IP адресом
 * @param buf буфер с DNS запросом, туда же пишется ответ
 * @param query_len длина исходного запроса
 * @param ip_addr IP адрес для ответа (network byte order)
 * @return длина ответа
 */
static int dns_build_response(uint8_t *buf, int query_len, uint32_t ip_addr)
{
    dns_header_t *hdr = (dns_header_t *)buf;
    
    /* Устанавливаем флаги ответа: QR=1, AA=1, RD=1, RA=1 */
    hdr->flags = htons(0x8580);
    hdr->ans = htons(1);
    hdr->auth = htons(0);
    hdr->add = htons(0);

    /* Добавляем answer section после query */
    uint8_t *p = buf + query_len;
    
    /* Pointer to domain name (compression) */
    *p++ = 0xC0;
    *p++ = 0x0C;
    
    /* Type A */
    *p++ = 0x00;
    *p++ = 0x01;
    
    /* Class IN */
    *p++ = 0x00;
    *p++ = 0x01;
    
    /* TTL = 60 seconds */
    *p++ = 0x00;
    *p++ = 0x00;
    *p++ = 0x00;
    *p++ = 0x3C;
    
    /* RDLENGTH = 4 bytes (IPv4) */
    *p++ = 0x00;
    *p++ = 0x04;
    
    /* IP address */
    memcpy(p, &ip_addr, 4);
    p += 4;

    return (int)(p - buf);
}

/**
 * @brief Основная задача DNS сервера
 */
static void dns_server_task(void *pv)
{
    int sock = dns_create_socket();
    if (sock < 0) {
        s_dns_running = false;
        s_dns_task_handle = NULL;
        vTaskDelete(NULL);
        return;
    }

    s_dns_sock = sock;
    ESP_LOGI(TAG, "DNS server started on port %d", DNS_PORT);

    /* Получаем IP адрес точки доступа */
    esp_netif_ip_info_t ip_info;
    esp_netif_t *ap_netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    
    uint32_t ap_ip = 0;
    if (ap_netif && esp_netif_get_ip_info(ap_netif, &ip_info) == ESP_OK) {
        ap_ip = ip_info.ip.addr;
        ESP_LOGI(TAG, "AP IP: " IPSTR, IP2STR(&ip_info.ip));
    } else {
        /* Fallback: 192.168.4.1 */
        ap_ip = htonl(0xC0A80401);
        ESP_LOGW(TAG, "Using default AP IP: 192.168.4.1");
    }

    uint8_t buf[DNS_MAX_PACKET_SIZE];
    struct sockaddr_in client_addr;
    socklen_t client_len;

    while (s_dns_running) {
        client_len = sizeof(client_addr);
        
        int recv_len = recvfrom(sock, buf, sizeof(buf), 0,
                                (struct sockaddr *)&client_addr, &client_len);
        
        if (recv_len < (int)sizeof(dns_header_t)) {
            /* Таймаут или ошибка - проверяем флаг и продолжаем */
            continue;
        }

        /* Формируем и отправляем ответ */
        int resp_len = dns_build_response(buf, recv_len, ap_ip);
        sendto(sock, buf, resp_len, 0, 
               (struct sockaddr *)&client_addr, client_len);
    }

    /* Очистка */
    close(sock);
    s_dns_sock = -1;
    s_dns_task_handle = NULL;
    ESP_LOGI(TAG, "DNS server stopped");
    vTaskDelete(NULL);
}

void captive_portal_start_dns(void)
{
    if (s_dns_running) {
        return;
    }

    s_dns_running = true;
    BaseType_t rc = xTaskCreate(dns_server_task, "dns_srv", 
                                DNS_TASK_STACK_SIZE, NULL, 
                                DNS_TASK_PRIORITY, &s_dns_task_handle);
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "Failed to create DNS task");
        s_dns_running = false;
    }
}

void captive_portal_stop_dns(void)
{
    if (!s_dns_running) {
        return;
    }

    s_dns_running = false;

    /* Ожидаем завершения задачи */
    int wait_count = DNS_SHUTDOWN_TIMEOUT_MS / DNS_SHUTDOWN_POLL_MS;
    for (int i = 0; i < wait_count && s_dns_task_handle != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(DNS_SHUTDOWN_POLL_MS));
    }

    if (s_dns_task_handle != NULL) {
        ESP_LOGW(TAG, "DNS task did not exit gracefully, forcing delete");
        if (s_dns_sock >= 0) {
            close(s_dns_sock);
            s_dns_sock = -1;
        }
        vTaskDelete(s_dns_task_handle);
        s_dns_task_handle = NULL;
    }
}

/* ─────────────────────────────────────────────────────────────────────────────
 *  HTTP Handlers для Captive Portal Detection
 * ───────────────────────────────────────────────────────────────────────────── */

static esp_err_t handle_captive_redirect(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Captive check: %s (method=%d)", req->uri, req->method);

    /* If client issues HEAD - reply with 204 No Content (no body).
     * For other methods (GET) return 302 redirect to root so captive
     * portal browser will open the device UI. */
    if (req->method == HTTP_HEAD) {
        httpd_resp_set_status(req, "204 No Content");
        httpd_resp_send(req, NULL, 0);
        ESP_LOGI(TAG, "HEAD %s -> 204 No Content", req->uri);
        return ESP_OK;
    }
    else if( req->method == HTTP_GET ) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "/");
        httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");
        httpd_resp_set_hdr(req, "Pragma", "no-cache");
        httpd_resp_send(req, NULL, 0);
        ESP_LOGI(TAG, "GET %s -> 302 Found -> /", req->uri);
    }

    return ESP_OK;
}

/* Captive portal URI handlers — GET и HEAD для каждого captive-check URL */
static const httpd_uri_t s_captive_handlers[] = {
    /* Apple iOS / macOS */
    { .uri = "/hotspot-detect.html",       .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/hotspot-detect.html",       .method = HTTP_HEAD, .handler = handle_captive_redirect },
    /* Android / Chrome OS */
    { .uri = "/generate_204",              .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/generate_204",              .method = HTTP_HEAD, .handler = handle_captive_redirect },
    { .uri = "/gen_204",                   .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/gen_204",                   .method = HTTP_HEAD, .handler = handle_captive_redirect },
    /* Windows */
    { .uri = "/connecttest.txt",           .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/ncsi.txt",                  .method = HTTP_GET,  .handler = handle_captive_redirect },
    /* Linux NetworkManager */
    { .uri = "/check_network_status.txt",  .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/static/hotspot.txt",        .method = HTTP_GET,  .handler = handle_captive_redirect },
    { .uri = "/canonical.html",            .method = HTTP_GET,  .handler = handle_captive_redirect },
    /* Firefox */
    { .uri = "/success.txt",               .method = HTTP_GET,  .handler = handle_captive_redirect },
    /* Generic */
    { .uri = "/redirect",                  .method = HTTP_GET,  .handler = handle_captive_redirect },
};

#define CAPTIVE_HANDLERS_COUNT (sizeof(s_captive_handlers) / sizeof(s_captive_handlers[0]))

void captive_portal_register_handlers(httpd_handle_t server)
{
    static bool registered = false;
    
    if (registered || server == NULL) {
        return;
    }

    for (size_t i = 0; i < CAPTIVE_HANDLERS_COUNT; i++) {
        esp_err_t err = httpd_register_uri_handler(server, &s_captive_handlers[i]);
        if (err != ESP_OK && err != ESP_ERR_HTTPD_HANDLER_EXISTS) {
            ESP_LOGW(TAG, "Failed to register handler for %s: %s", 
                     s_captive_handlers[i].uri, esp_err_to_name(err));
        }
    }

    registered = true;
    ESP_LOGI(TAG, "Captive portal handlers registered (%d handlers)", 
             (int)CAPTIVE_HANDLERS_COUNT);
}