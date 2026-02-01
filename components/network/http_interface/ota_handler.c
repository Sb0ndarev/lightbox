#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <sys/param.h>

#include "ota_handler.h"
#include "event_bus.h" 

#define EVENT_SOURCE MODULE_WEBSERVER

#ifndef MIN
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#endif

#define BUFFSIZE 1024
static bool header_skipped = false;

static const char *TAG = "ota_handler";

#define OTA_RESTART_DELAY_MS 1000

esp_err_t ota_update_handler(httpd_req_t *req)
{
    /* Синхронно отправляем событие запроса OTA обновления для освобождения радиоканала.
     * Используем event_bus_post_sync() чтобы дождаться остановки BLE перед началом приёма данных */
    app_event_t ota_req_evt = {
        .type = EVT_OTA_UPDATE_REQ,
        .source = EVENT_SOURCE,
    };
    event_bus_post_sync(&ota_req_evt);

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    esp_ota_handle_t ota_handle = 0;
    const esp_partition_t *ota_partition = NULL;
    esp_err_t err = ESP_OK;
    esp_err_t result = ESP_OK; // final function return
    int http_code = 200;        // for error reporting
    const char *http_err_msg = NULL;

    char buf[BUFFSIZE];
    int received = 0;

    bool image_header_was_checked = false;
    int total_len = req->content_len;
    int cur_len = 0;

    ESP_LOGI(TAG, "OTA update request, size: %d bytes", total_len);

    ota_partition = esp_ota_get_next_update_partition(NULL);
    if (!ota_partition) {
        ESP_LOGE(TAG, "No OTA partition found");
        http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
        http_err_msg = "No OTA partition";
        result = ESP_FAIL;
        goto done;
    }

    ESP_LOGI(TAG, "Writing to partition subtype %d at offset 0x%lx",
             ota_partition->subtype, ota_partition->address);

    err = esp_ota_begin(ota_partition, OTA_SIZE_UNKNOWN, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed (%s)", esp_err_to_name(err));
        http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
        http_err_msg = "OTA begin failed";
        result = ESP_FAIL;
        goto done;
    }

    while (cur_len < total_len) {

        received = httpd_req_recv(req, buf, MIN(total_len - cur_len, BUFFSIZE));

        if (received <= 0) {
            if (received == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            ESP_LOGE(TAG, "Error: httpd_req_recv failed");
            http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
            http_err_msg = "Recv error";
            result = ESP_FAIL;
            goto done_end;
        }

        int offset = 0;
        if (!header_skipped) {
            for (int i = 0; i < received - 3; i++) {
                if (buf[i]=='\r' && buf[i+1]=='\n' &&
                    buf[i+2]=='\r' && buf[i+3]=='\n') {
                    offset = i + 4;
                    header_skipped = true;
                    total_len -= offset;
                    break;
                }
            }
            if (!header_skipped) {
                // пока не весь заголовок — не пишем вообще
                continue;
            }
        }
        int write_len = received - offset;

        //ESP_LOG_BUFFER_HEXDUMP(TAG, buf, received, ESP_LOG_INFO);
        err = esp_ota_write(ota_handle, buf + offset, write_len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write error (%s)", esp_err_to_name(err));
            http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
            http_err_msg = "OTA write error";
            result = ESP_FAIL;
            goto done_end;
        }

        cur_len += write_len;
        ESP_LOGI(TAG, "Written %d / %d", cur_len, total_len);
    }

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed (%s)", esp_err_to_name(err));
        http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
        http_err_msg = "OTA end error";
        result = ESP_FAIL;
        goto done;
    }

    err = esp_ota_set_boot_partition(ota_partition);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed (%s)", esp_err_to_name(err));
        http_code = HTTPD_500_INTERNAL_SERVER_ERROR;
        http_err_msg = "Set boot partition failed";
        result = ESP_FAIL;
        goto done;
    }

    ESP_LOGI(TAG, "OTA_SUCCESS, scheduling reboot...");
    httpd_resp_sendstr(req, "OK");

    // Request restart via event bus
    app_event_t evt = {
        .type = EVT_SYSTEM_RESTART_REQ,
        .source = EVENT_SOURCE,
        .data.restart = {
            .delay_ms = OTA_RESTART_DELAY_MS,
        }
    };
    event_bus_post(&evt);

    goto done; // fallthrough to unified return

done_end:
    // End OTA session safely if started
    if (ota_handle) {
        esp_ota_end(ota_handle);
    }
done:
    // Send error once here if any
    if (result != ESP_OK && http_err_msg) {
        httpd_resp_send_err(req, http_code, http_err_msg);
    }
    header_skipped = false;

    return result;
}
