/* Event bits */
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <string.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_random.h"
#include "settings.h"
#include "event_bus.h"

#include "wifi_manager.h"

static const char *TAG = "WIFI_MGR";

#define AP_CHANNEL  6
#define AP_MAX_CONNECTIONS 2
#define WIFI_AP_RANDOM_MAC   0

static EventGroupHandle_t s_wifi_event_group;
static const int WIFI_CONNECTED_BIT = BIT0;
static wifi_settings_t wifi_settings = {0};

static void wifi_init_sta(void);
static void wifi_init_softap(void);

static void wifi_sta_event_handler(void* arg, esp_event_base_t event_base,
                                   int32_t event_id, void* event_data)
{
    app_event_t evt = {
        .source = MODULE_WIFI,
        .data.wifi = {0}
    };

    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                ESP_LOGI(TAG, "WIFI_EVENT: STA start - connecting");
                esp_err_t err = esp_wifi_connect();
                if (err != ESP_OK) {
                    ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
                }
                break;

            case WIFI_EVENT_STA_CONNECTED: {
                ESP_LOGI(TAG, "WIFI_EVENT: STA connected");
                break;
            }

            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *disc_evt = (wifi_event_sta_disconnected_t *)event_data;
                ESP_LOGW(TAG, "WIFI_EVENT: STA disconnected - reason=%d", disc_evt->reason);
                
                if (s_wifi_event_group) {
                    xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
                }

                /* If station already reports association info, skip immediate reconnect to avoid
                 * esp_err ESP_ERR_WIFI_CONN / race conditions. */
                wifi_ap_record_t apinfo;
                if (esp_wifi_sta_get_ap_info(&apinfo) == ESP_OK) {
                    ESP_LOGW(TAG, "esp_wifi_sta_get_ap_info: already associated, skipping reconnect");
                    break;
                }

                /* small backoff before reconnecting */
                vTaskDelay(pdMS_TO_TICKS(500));
                esp_err_t conn_err = esp_wifi_connect();
                if (conn_err != ESP_OK) {
                    ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(conn_err));
                }
                break;
            }

            case WIFI_EVENT_AP_START:
                //ESP_LOGI(TAG, "WIFI_EVENT: AP started");
                evt.type = EVT_WIFI_AP_STARTED;
                //evt.data.wifi.mode = WIFI_MODE_AP_EVT;
                event_bus_post(&evt);
                break;

            case WIFI_EVENT_AP_STOP:
                //ESP_LOGI(TAG, "WIFI_EVENT: AP stopped");
                evt.type = EVT_WIFI_AP_STOPPED;
                //evt.data.wifi.mode = WIFI_MODE_AP_EVT;
                event_bus_post(&evt);
                break;

            case WIFI_EVENT_AP_STACONNECTED: {
                wifi_event_ap_staconnected_t *sta_evt = (wifi_event_ap_staconnected_t *)event_data;
                ESP_LOGI(TAG, "WIFI_EVENT: AP station connected - AID=%d, MAC=%02x:%02x:%02x:%02x:%02x:%02x",
                         sta_evt->aid,
                         sta_evt->mac[0], sta_evt->mac[1], sta_evt->mac[2], 
                         sta_evt->mac[3], sta_evt->mac[4], sta_evt->mac[5]);
                
                evt.type = EVT_WIFI_CLIENT_CONNECTED;
                //evt.data.wifi.mode = WIFI_MODE_AP_EVT;
                event_bus_post(&evt);
                break;
            }

            case WIFI_EVENT_AP_STADISCONNECTED: {
                wifi_event_ap_stadisconnected_t *sta_evt = (wifi_event_ap_stadisconnected_t *)event_data;
                ESP_LOGI(TAG, "WIFI_EVENT: AP station disconnected - AID=%d, MAC=%02x:%02x:%02x:%02x:%02x:%02x, reason=%d",
                         sta_evt->aid,
                         sta_evt->mac[0], sta_evt->mac[1], sta_evt->mac[2], 
                         sta_evt->mac[3], sta_evt->mac[4], sta_evt->mac[5],
                         sta_evt->reason);
                
                evt.type = EVT_WIFI_CLIENT_DISCONNECTED;
                //evt.data.wifi.mode = WIFI_MODE_AP_EVT;
                event_bus_post(&evt);
                break;
            }

            default:
                ESP_LOGD(TAG, "WIFI_EVENT: id=%ld", event_id);
                break;
        }
        return;
    }

    if (event_base == IP_EVENT) {
        switch (event_id) {
            case IP_EVENT_STA_GOT_IP: {
                ip_event_got_ip_t *ip_evt = (ip_event_got_ip_t *)event_data;
                ESP_LOGI(TAG, "IP_EVENT: STA got IP: " IPSTR, IP2STR(&ip_evt->ip_info.ip));        
                if (s_wifi_event_group) {
                    xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
                }
                break;
            }

            case IP_EVENT_AP_STAIPASSIGNED:
                ESP_LOGI(TAG, "IP_EVENT: AP assigned IP to a station");
                break;

            default:
                ESP_LOGD(TAG, "IP_EVENT: id=%ld", event_id);
                break;
        }
    }
}

esp_err_t wifi_init(void) {
    wifi_settings = settings_get_wifi();

    // ----------  Init netif + event loop ----------
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    if (wifi_settings.auto_connect && strlen(wifi_settings.sta_ssid) > 0 && strlen(wifi_settings.sta_password) > 0) {
        // Try STA with configured credentials and given number of attempts
        wifi_init_sta(); // this will configure and start WiFi using settings_get_wifi()

        // create event group and register local handler to detect IP
        s_wifi_event_group = xEventGroupCreate();
        if (s_wifi_event_group == NULL) {
            ESP_LOGW(TAG, "Failed to create wifi event group, falling back to AP");
            wifi_init_softap();
            return ESP_FAIL;
        }

        /* IP event handler is registered inside wifi_init_sta(); do not register twice */

        int attempts = wifi_settings.attempts_to_connect ? wifi_settings.attempts_to_connect : 3;
        bool connected = false;
        for (int i = 0; i < attempts; ++i) {
            ESP_LOGI(TAG, "STA connect attempt %d/%d", i+1, attempts);

            /* clear any previous connected bit */
            xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

            esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "esp_wifi_connect returned %s", esp_err_to_name(err));
                /* if connect failed immediately, skip waiting and retry */
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }

            EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(10000));
            if (bits & WIFI_CONNECTED_BIT) {
                ESP_LOGI(TAG, "Connected to WiFi (STA)");
                connected = true;
                break;
            }
            ESP_LOGW(TAG, "No IP yet, retrying...");
        }

        if (!connected) {
            app_event_t evt = {
                .source = MODULE_WIFI,
                .type = EVT_SYSTEM_ERROR,
            };
            ESP_LOGW(TAG, "Failed to connect as STA after %d attempts, switching to AP", attempts);
            snprintf(evt.data.error.message, sizeof(evt.data.error.message), "Failed to conn after N att");
            event_bus_post(&evt);
            
            wifi_manager_deinit();
            wifi_init_softap();
            return ESP_FAIL;
        }

        // leave event handler and group in place for runtime use; webserver/other modules may also register handlers
    } else {
        wifi_init_softap(); // Запускаем точку доступа, если авто-подключение отключено or credentials missing
    }
    return ESP_OK;
}

void wifi_manager_deinit(void) {
    esp_err_t err;
    
    /* Остановка WiFi */
    err = esp_wifi_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_stop failed: %s", esp_err_to_name(err));
    }
    
    /* Отписка от событий WiFi (регистрируется в обоих режимах) */
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_sta_event_handler);
    
    /* Отписка от IP событий и удаление event group (только для STA) */
    if (s_wifi_event_group) {
        esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_sta_event_handler);
        vEventGroupDelete(s_wifi_event_group);
        s_wifi_event_group = NULL;
    }
    
    /* Деинициализация WiFi */
    err = esp_wifi_deinit();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_deinit failed: %s", esp_err_to_name(err));
    }
    
    ESP_LOGI(TAG, "WiFi deinitialized");
}

static void wifi_init_sta(void)
{
    esp_netif_create_default_wifi_sta();

    // ---------- 3. Init WiFi ----------
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    // ---------- 4. Set mode BEFORE set_config ----------
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    // ---------- 5. Prepare config ----------
    static wifi_config_t wifi_config = {0};
    wifi_settings = settings_get_wifi();
    strncpy((char*)wifi_config.sta.ssid, wifi_settings.sta_ssid, sizeof(wifi_config.sta.ssid)-1);
    strncpy((char*)wifi_config.sta.password, wifi_settings.sta_password, sizeof(wifi_config.sta.password)-1);
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    // ---------- 6. Apply WiFi config ----------
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    // ---------- 7. Register event handlers ----------
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_sta_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_sta_event_handler, NULL));

    // ---------- 8. Start WiFi ----------
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "WiFi STA mode initialized");

    
}


// ---------- WiFi Access Point ----------
static void wifi_init_softap(void)
{
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t wifi_config;
    memset(&wifi_config, 0, sizeof(wifi_config));

    // copy SSID and password from settings (ensure NUL-termination)
    strncpy((char*)wifi_config.ap.ssid, wifi_settings.ap_ssid, sizeof(wifi_config.ap.ssid) - 1);
    wifi_config.ap.ssid_len = strlen((const char*)wifi_config.ap.ssid);
    strncpy((char*)wifi_config.ap.password, (const char*)wifi_settings.ap_password.pswd, sizeof(wifi_config.ap.password) - 1);
    wifi_config.ap.max_connection = AP_MAX_CONNECTIONS;
    wifi_config.ap.channel = AP_CHANNEL;
    wifi_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;

    // if (strlen(wifi_settings.ap_password) == 0) {
    //     wifi_config.ap.authmode = WIFI_AUTH_OPEN;
    // }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    #if WIFI_AP_RANDOM_MAC
    /* Установим случайный локально-администрируемый unicast MAC для точки доступа */
    uint8_t random_mac[6];
    esp_fill_random(random_mac, sizeof(random_mac));
    /* Очистить бит multicast (LSB) и установить бит локальной администрации */
    random_mac[0] = (random_mac[0] & 0xFE) | 0x02;
    esp_err_t mac_err = esp_wifi_set_mac(WIFI_IF_AP, random_mac);
    if (mac_err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_set_mac failed: %s", esp_err_to_name(mac_err));
    } else {
        ESP_LOGI(TAG, "WiFi AP MAC set to %02x:%02x:%02x:%02x:%02x:%02x",
                 random_mac[0], random_mac[1], random_mac[2],
                 random_mac[3], random_mac[4], random_mac[5]);
    }
    #endif
    // Регистрируем обработчик для AP событий (start/stop и подключения клиентов)
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_sta_event_handler, NULL));
    
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "WiFi AP started. SSID: %s", wifi_settings.ap_ssid);
}