#include "webserver.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_ota_ops.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "cJSON.h"
#include "mdns.h"

// Captive portal enable/disable
#define CAPTIVE_PORTAL_EN  1

#if CAPTIVE_PORTAL_EN
#include "captive_portal.h"
#endif
#include "webserver.h"
#include "settings.h"
#include "ota_handler.h"
#include "version.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_mac.h"
#include "event_bus.h"
#include "factory.h"

static const char* TAG = "AP_HTTP";
static httpd_handle_t g_server_handle = NULL;

#define EVENT_SOURCE MODULE_WEBSERVER
#define WEBSERVER_RESTART_DELAY_MS 1000

#define WEBSERVER_MAX_URI_HANDLERS 32

// ---------------- EMBED FILES ----------------
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[]   asm("_binary_index_html_end");

extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[]   asm("_binary_style_css_end");

extern const uint8_t logo_png_start[] asm("_binary_logo_png_start");
extern const uint8_t logo_png_end[]   asm("_binary_logo_png_end");

extern const uint8_t favicon_ico_start[] asm("_binary_favicon_ico_start");
extern const uint8_t favicon_ico_end[]   asm("_binary_favicon_ico_end");

extern const uint8_t version_json_start[] asm("_binary_version_json_start");
extern const uint8_t version_json_end[]   asm("_binary_version_json_end");


// ---------------- Static HTML ----------------
static esp_err_t page_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s (index.html) (%d bytes)", req->uri, (int)(index_html_end - index_html_start));
    size_t len = index_html_end - index_html_start;
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, (const char*)index_html_start, len);
}

// ---------------- CSS ----------------
static esp_err_t css_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s (style.css) (%d bytes)", req->uri, (int)(style_css_end - style_css_start));
    size_t len = style_css_end - style_css_start;
    httpd_resp_set_type(req, "text/css");
    return httpd_resp_send(req, (const char*)style_css_start, len);
}
// ---------------- LOGO ----------------
static esp_err_t logo_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s (logo.png) (%d bytes)", req->uri, (int)(logo_png_end - logo_png_start));
    size_t len = logo_png_end - logo_png_start;
    httpd_resp_set_type(req, "image/png");
    return httpd_resp_send(req, (const char*)logo_png_start, len);
}
// ---------------- favicon ----------------
static esp_err_t favicon_get_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s (favicon.ico)", req->uri);
    httpd_resp_set_type(req, "image/x-icon");
    return httpd_resp_send(req, (const char *)favicon_ico_start, favicon_ico_end - favicon_ico_start);
}

// static esp_err_t ws_handler(httpd_req_t *req)
// {
//     if (req->method == HTTP_GET)
//         return ESP_OK; // handshake

//     httpd_ws_frame_t frame = {0};
//     frame.type = HTTPD_WS_TYPE_TEXT;

//     esp_err_t ret = httpd_ws_recv_frame(req, &frame, 0);
//     if (ret != ESP_OK) return ret;

//     frame.payload = malloc(frame.len + 1);
//     if (!frame.payload) return ESP_ERR_NO_MEM;

//     ret = httpd_ws_recv_frame(req, &frame, frame.len);
//     if (ret == ESP_OK) {
//         ESP_LOGI(TAG, "WS recv: %.*s", frame.len, (char *)frame.payload);
//     }
//     free(frame.payload);
//     return ESP_OK;
// }

// ---------------- API JSON ----------------
static esp_err_t cors_options_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "OPTIONS %s", req->uri);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Max-Age", "86400");
    httpd_resp_send(req, NULL, 0); // Empty body
    ESP_LOGD(TAG, "OPTIONS %s -> 200 OK", req->uri);
    return ESP_OK;
}

static esp_err_t api_get_settings_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s", req->uri);
    char *json = NULL;
    esp_err_t err = settings_export_json(&json);
    if (err != ESP_OK || json == NULL) {
        ESP_LOGW(TAG, "GET %s -> 500 (export failed)", req->uri);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to export settings"); // ошибка не выводится (??) TODO: проверить
        return ESP_FAIL;
    }
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    ESP_LOGI(TAG, "GET %s -> 200 (%d bytes)", req->uri, strlen(json));
    free(json);
    return ESP_OK;
}

static esp_err_t api_get_meta_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s", req->uri);
    char *json = NULL;
    esp_err_t err = settings_export_meta_json(&json);
    if (err != ESP_OK || json == NULL) {
        ESP_LOGW(TAG, "GET %s -> 500 (export failed)", req->uri);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to export settings"); // ошибка не выводится (??) TODO: проверить
        return ESP_FAIL;
    }
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    ESP_LOGI(TAG, "GET %s -> 200 (%d bytes)", req->uri, strlen(json));
    free(json);
    return ESP_OK;
}

static esp_err_t api_get_table_handler(httpd_req_t *req) {
    ESP_LOGD(TAG, "GET %s", req->uri);
    // char *json = NULL;
    // esp_err_t err = sensorTableExportJson(&json);
    // if (err != ESP_OK || json == NULL) {
    //     ESP_LOGW(TAG, "GET %s -> 500 (export failed: %d)", req->uri, err);
    //     httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    //     httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to export table");
    //     return ESP_FAIL;
    // }
    // httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    // httpd_resp_set_type(req, "application/json");
    // httpd_resp_send(req, json, strlen(json));
    // ESP_LOGD(TAG, "GET %s -> 200 (%d bytes)", req->uri, strlen(json));
    // free(json);
    return ESP_OK;
}

static esp_err_t api_get_status_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s", req->uri);
    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_BT) != ESP_OK) {
        ESP_LOGW(TAG, "GET %s -> 500 (MAC read failed)", req->uri);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to read MAC");
        return ESP_FAIL;
    }
    char mac_str[18];
    snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    // build version string from macros
    char ver[64];
    snprintf(ver, sizeof(ver), "%d.%d.%d+%d", V_MAJOR, V_MINOR, V_PATCH, V_BUILD);

    uint64_t us = esp_timer_get_time();
    uint32_t uptime_s = (uint32_t)(us / 1000000ULL);
    uint32_t serial = 0;
    factory_get_serial_number(&serial);

    // TODO: hook real error counter if available
    int errors = 0;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "mac", mac_str);
    cJSON_AddNumberToObject(root, "serial", serial);
    cJSON_AddStringToObject(root, "version", ver);
    // Attach firmware uptime
    cJSON_AddNumberToObject(root, "uptime", uptime_s);
    // Parse embedded frontend version.json (if present) and include UI version
    size_t vlen = (size_t)(version_json_end - version_json_start);
    if (vlen > 0) {
        char *vbuf = malloc(vlen + 1);
        if (vbuf) {
            memcpy(vbuf, version_json_start, vlen);
            vbuf[vlen] = '\0';
            cJSON *vj = cJSON_Parse(vbuf);
            if (vj) {
                const cJSON *vver = cJSON_GetObjectItemCaseSensitive(vj, "version");
                const cJSON *vbuild = cJSON_GetObjectItemCaseSensitive(vj, "build");
                if (cJSON_IsString(vver) && (vver->valuestring != NULL)) {
                    if (cJSON_IsString(vbuild) && (vbuild->valuestring != NULL)) {
                        char ui_ver[128];
                        snprintf(ui_ver, sizeof(ui_ver), "%s+%s", vver->valuestring, vbuild->valuestring);
                        cJSON_AddStringToObject(root, "ui_version", ui_ver);
                    } else {
                        cJSON_AddStringToObject(root, "ui_version", vver->valuestring);
                    }
                }
                cJSON_Delete(vj);
            }
            free(vbuf);
        }
    }
    cJSON_AddNumberToObject(root, "errors", errors);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Alloc failed");
        return ESP_FAIL;
    }

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    ESP_LOGI(TAG, "GET %s -> 200 (%d bytes)", req->uri, strlen(json));
    free(json);
    return ESP_OK;
}

static esp_err_t api_post_reboot_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "POST %s", req->uri);

    // accept and ignore body if present
    int remaining = req->content_len;
    if (remaining > 0) {
        char discard[128];
        while (remaining > 0) {
            int r = httpd_req_recv(req, discard, sizeof(discard));
            if (r <= 0) break;
            remaining -= r;
        }
    }

    // reply first so the client gets confirmation
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"restarting\"}");
    ESP_LOGI(TAG, "POST %s -> 200 {status:restarting}", req->uri);

    // Request restart via event bus
    app_event_t evt = {
        .type = EVT_SYSTEM_RESTART_REQ,
        .source = EVENT_SOURCE,
        .data.restart = {
            .delay_ms = WEBSERVER_RESTART_DELAY_MS,
        }
    };
    event_bus_post(&evt);

    return ESP_OK;
}

// получить текущий статус авторизации
static esp_err_t api_get_auth_status_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "GET %s", req->uri);

    auth_status_t status = settings_get_auth_status();
    const char *status_str;
    
    switch (status) {
        case AUTH_STATUS_USER:
            status_str = "user";
            break;
        case AUTH_STATUS_DEV:
            status_str = "dev";
            break;
        case AUTH_STATUS_FAIL:
            status_str = "fail";
            break;
        case AUTH_STATUS_IDLE:
        default:
            status_str = "idle";
            break;
    }

    cJSON *root = cJSON_CreateObject();
    if (!root) {
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Alloc failed");
        return ESP_FAIL;
    }

    cJSON_AddStringToObject(root, "status", status_str);

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) {
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Alloc failed");
        return ESP_FAIL;
    }

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, json, strlen(json));
    ESP_LOGI(TAG, "GET %s -> 200 {status:%s}", req->uri, status_str);
    free(json);

    return ESP_OK;
}

// команда аутентификации ( принять пароль и вызвать функуцию settings_pswd_authenticate(); и передать в нее введенный пароль, вернуть ответ ok/fail)
static esp_err_t api_post_auth_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "POST %s (%d bytes)", req->uri, req->content_len);

    int len = req->content_len;
    if (len <= 0) {
        ESP_LOGW(TAG, "POST %s -> 400 (empty body)", req->uri);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }

    // Ограничение размера тела запроса
    if (len > 256) {
        ESP_LOGW(TAG, "POST %s -> 413 (body too large)", req->uri);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "Body too large");
        return ESP_FAIL;
    }

    char *buf = malloc(len + 1);
    if (!buf) {
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Alloc failed");
        return ESP_ERR_NO_MEM;
    }

    int rec = httpd_req_recv(req, buf, len);
    if (rec <= 0) {
        free(buf);
        ESP_LOGW(TAG, "POST %s -> 500 (recv failed)", req->uri);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Recv failed");
        return ESP_FAIL;
    }
    buf[rec] = '\0';

    // Парсинг JSON для извлечения пароля
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGW(TAG, "POST %s -> 400 (invalid JSON)", req->uri);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    const cJSON *password_item = cJSON_GetObjectItemCaseSensitive(root, "password");
    if (!cJSON_IsString(password_item) || (password_item->valuestring == NULL)) {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "POST %s -> 400 (missing password)", req->uri);
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing password field");
        return ESP_FAIL;
    }

    // Вызов функции аутентификации
    esp_err_t auth_result = settings_pswd_authenticate(password_item->valuestring);
    cJSON_Delete(root);

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");

    if (auth_result == ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
        ESP_LOGI(TAG, "POST %s -> 200 {status:ok}", req->uri);
    } else {
        httpd_resp_sendstr(req, "{\"status\":\"fail\"}");
        ESP_LOGI(TAG, "POST %s -> 200 {status:fail}", req->uri);
    }

    return ESP_OK;
}

static esp_err_t api_post_factory_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "POST %s", req->uri);

    int remaining = req->content_len;
    if (remaining > 0) {
        char discard[128];
        while (remaining > 0) {
            int r = httpd_req_recv(req, discard, sizeof(discard));
            if (r <= 0) break;
            remaining -= r;
        }
    }

    // reply first
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");

    if(settings_factory_reset(1) != ESP_OK) {
        ESP_LOGW(TAG, "POST %s -> 200 (factory reset failed)", req->uri);
        httpd_resp_sendstr(req, "{\"status\":\"factory reset failed\"}");
        return ESP_FAIL;
    }
    else {
        ESP_LOGI(TAG, "POST %s -> 200 {status:ok}", req->uri);
        httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    }

    // Request restart via event bus
    app_event_t evt = {
        .type = EVT_SYSTEM_RESTART_REQ,
        .source = EVENT_SOURCE,
        .data.restart = {
            .delay_ms = WEBSERVER_RESTART_DELAY_MS,
        }
    };
    event_bus_post(&evt);

    return ESP_OK;
}


static esp_err_t api_post_handler(httpd_req_t *req) {
    ESP_LOGI(TAG, "POST %s (%d bytes)", req->uri, req->content_len);

    int len = req->content_len;
    if (len <= 0) {
        ESP_LOGW(TAG, "POST %s -> 400 (empty body)", req->uri);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }

    // Limit to reasonable size to avoid OOM; adjust if needed
    if (len > 8192) {
        ESP_LOGW(TAG, "POST %s -> 413 (body too large)", req->uri);
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "Body too large");
        return ESP_FAIL;
    }

    char *buf = malloc(len + 1);
    if (!buf) return ESP_ERR_NO_MEM;

    int rec = httpd_req_recv(req, buf, len);
    if (rec <= 0) {
        free(buf);
        ESP_LOGW(TAG, "POST %s -> 500 (recv failed)", req->uri);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Recv failed");
        return ESP_FAIL;
    }
    buf[rec] = '\0';

    ESP_LOGD(TAG, "RAW POST BODY: %s", buf);

    esp_err_t res = settings_import_json(buf, SAVE_TO_FLASH);
    free(buf);

    if (res != ESP_OK) {
        ESP_LOGW(TAG, "POST %s -> 400 (invalid JSON)", req->uri);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid settings JSON");
        return ESP_FAIL;
    }

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    ESP_LOGI(TAG, "POST %s -> 200 {status:ok}", req->uri);
    // Request restart via event bus
    app_event_t evt = {
        .type = EVT_SYSTEM_RESTART_REQ,
        .source = EVENT_SOURCE,
        .data.restart = {
            .delay_ms = WEBSERVER_RESTART_DELAY_MS,
        }
    };
    event_bus_post(&evt);

    return ESP_OK;
}

// Error handler для логирования критических ошибок HTTP сервера
static esp_err_t http_error_handler(httpd_req_t *req, httpd_err_code_t error)
{
    if (error == HTTPD_500_INTERNAL_SERVER_ERROR) {
        ESP_LOGE(TAG, "HTTP 500 Internal Server Error (возможно закончились сокеты)");
    }
    // Возвращаем ESP_FAIL чтобы сервер отправил стандартный ответ об ошибке
    return ESP_FAIL;
}

// ---------------- Server ----------------
httpd_handle_t start_webserver(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    // Allow more URI handlers (captive portal + app endpoints)
    config.max_uri_handlers = WEBSERVER_MAX_URI_HANDLERS;
    // Increase allowed request header length to accommodate Android captive portal headers
    config.max_req_hdr_len = 4096; // bytes
    config.uri_match_fn = httpd_uri_match_wildcard;

    // Оптимизация для режима AP: закрытие старых соединений при нехватке сокетов
    config.lru_purge_enable = true;
    // Увеличиваем количество открытых сокетов для AP режима
    config.max_open_sockets = 10;
    // Уменьшаем таймаут ожидания для более быстрого освобождения ресурсов
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 5;

    if(httpd_start(&server,&config)!=ESP_OK) return NULL;

    // Регистрируем обработчик ошибок для логирования проблем с сокетами
    httpd_register_err_handler(server, HTTPD_500_INTERNAL_SERVER_ERROR, http_error_handler);

    httpd_uri_t cors_options = { 
        .uri="/*", 
        .method=HTTP_OPTIONS, 
        .handler=cors_options_handler 
    };
    httpd_register_uri_handler(server,&cors_options);

    httpd_uri_t page = { 
        .uri="/", 
        .method=HTTP_GET, 
        .handler=page_get_handler 
    };
    httpd_register_uri_handler(server,&page);

    httpd_uri_t logo = { 
        .uri="/logo.png", 
        .method=HTTP_GET, 
        .handler=logo_get_handler 
    };
    httpd_register_uri_handler(server,&logo);

    /* CSS */
    httpd_uri_t uri_css = { 
        .uri = "/style.css", 
        .method = HTTP_GET, 
        .handler = css_get_handler 
    };
    httpd_register_uri_handler(server, &uri_css);

    /* Favicon */
    httpd_uri_t uri_favicon = { 
        .uri = "/favicon.ico", 
        .method = HTTP_GET, 
        .handler = favicon_get_handler 
    };
    httpd_register_uri_handler(server, &uri_favicon);

    httpd_uri_t ota_uri = {
        .uri       = "/api/update",
        .method    = HTTP_POST,
        .handler   = ota_update_handler,
        .user_ctx  = NULL
    };
    httpd_register_uri_handler(server, &ota_uri);

    httpd_uri_t api_set_settings = { 
        .uri="/api/settings", 
        .method=HTTP_POST, 
        .handler=api_post_handler 
    };
    httpd_register_uri_handler(server,&api_set_settings);

    httpd_uri_t api_post_reboot = {
        .uri       = "/api/reboot",
        .method    = HTTP_POST,
        .handler   = api_post_reboot_handler,
    };
    httpd_register_uri_handler(server,&api_post_reboot);

    httpd_uri_t api_post_auth = {
        .uri       = "/api/auth",
        .method    = HTTP_POST,
        .handler   = api_post_auth_handler,
    };
    httpd_register_uri_handler(server, &api_post_auth);

    httpd_uri_t api_get_auth_status = {
        .uri       = "/api/auth_status",
        .method    = HTTP_GET,
        .handler   = api_get_auth_status_handler,
    };
    httpd_register_uri_handler(server, &api_get_auth_status);

    httpd_uri_t api_post_factory = {
        .uri       = "/api/factory",
        .method    = HTTP_POST,
        .handler   = api_post_factory_handler,
    };
    httpd_register_uri_handler(server,&api_post_factory);

    httpd_uri_t api_get_settings = {
        .uri       = "/api/settings_json",
        .method    = HTTP_GET,
        .handler   = api_get_settings_handler
    };
    httpd_register_uri_handler(server,&api_get_settings);

    httpd_uri_t api_get_status = {
        .uri       = "/api/status",
        .method    = HTTP_GET,
        .handler   = api_get_status_handler,
    };
    httpd_register_uri_handler(server,&api_get_status);

    httpd_uri_t api_get_meta = {
        .uri       = "/api/meta_json",
        .method    = HTTP_GET,
        .handler   = api_get_meta_handler
    };
    httpd_register_uri_handler(server,&api_get_meta);

    httpd_uri_t api_get_table = {
        .uri       = "/api/table",
        .method    = HTTP_GET,
        .handler   = api_get_table_handler
    };
    httpd_register_uri_handler(server, &api_get_table);

    return server;
}

void mdns_start_service(void)
{
    ESP_ERROR_CHECK(mdns_init());

    // Имя устройства: http://reader.local/ по умолчанию.
    // Добавляем суффикс из 4 hex-символов BT MAC только если устройство работает в режиме STA.
    char mdns_name[32];
    uint8_t bt_mac[6];
    wifi_mode_t mode;
    if (esp_wifi_get_mode(&mode) == ESP_OK && mode == WIFI_MODE_STA) {
        if (esp_read_mac(bt_mac, ESP_MAC_BT) == ESP_OK) {
            snprintf(mdns_name, sizeof(mdns_name), "reader%02x%02x", bt_mac[4], bt_mac[5]);
        } else {
            snprintf(mdns_name, sizeof(mdns_name), "reader");
        }
    } else {
        snprintf(mdns_name, sizeof(mdns_name), "reader");
    }
    ESP_ERROR_CHECK(mdns_hostname_set(mdns_name));
    ESP_ERROR_CHECK(mdns_instance_name_set("RFID Reader"));

    // Сервис HTTP
    mdns_service_add(
        "WebServer",   // 이름
        "_http",       // Protocol
        "_tcp",        // Type
        80,            // Port
        NULL, 0
    );

    ESP_LOGI(TAG, "mDNS started: http://%s.local/", mdns_name);
}

#if CAPTIVE_PORTAL_EN
static void wifi_ap_start_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    (void)arg; (void)event_base; (void)event_id; (void)event_data;
    captive_portal_start_dns();
    if (g_server_handle) {
        captive_portal_register_handlers(g_server_handle);
    }
}

static void wifi_ap_stop_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    (void)arg; (void)event_base; (void)event_id; (void)event_data;
    captive_portal_stop_dns();
}
#endif

void webInterface_start(void) {
    mdns_start_service();

#if CAPTIVE_PORTAL_EN
    // Register Wi-Fi event handler so we can start/stop captive portal when AP state changes
    esp_err_t er = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_START, wifi_ap_start_handler, NULL);
    if (er != ESP_OK) {
        ESP_LOGW(TAG, "Failed to register AP_START handler");
    }
    er = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_AP_STOP, wifi_ap_stop_handler, NULL);
    if (er != ESP_OK) {
        ESP_LOGW(TAG, "Failed to register AP_STOP handler");
    }

    // Start captive portal immediately if we're already in AP mode
    wifi_mode_t mode;
    esp_err_t em = esp_wifi_get_mode(&mode);
    int captive_started = 0;

    if (em == ESP_OK && (mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA)) {
        captive_portal_start_dns();
        captive_started = 1;
    } else {
        ESP_LOGI(TAG, "Captive portal skipped");
    }
#endif

    // Запускаем веб-сервер
    httpd_handle_t server = start_webserver();
    // store server handle for event handlers to use
    static httpd_handle_t g_server_handle = NULL;
    g_server_handle = server;
    if (!server) {
        ESP_LOGW(TAG, "Failed to start web server");
        goto done;
    }

#if CAPTIVE_PORTAL_EN
    // Register captive portal handlers only if captive portal is active
    if (captive_started) {
        captive_portal_register_handlers(server);
    }
#endif

    // If AP starts after server is up, event handler should register captive handlers
    // The wifi_ap_start_handler will call captive_portal_start_dns(); register handlers if needed
    if (g_server_handle != NULL) {
        // ensure that if AP already started later, handlers get registered when dns starts via event
        // nothing to do here — wifi_ap_start_handler will call captive_portal_register_handlers when invoked
    }

done:
    return;
}