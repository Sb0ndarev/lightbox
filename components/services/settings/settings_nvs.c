#include "settings_nvs.h"
#include "settings_defaults.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include <string.h>
#include "dfw_lib.h"

static const char *TAG = "SETTINGS_NVS";

// Single namespace for all settings keys
#define NVS_NAMESPACE  "settings"
#define DFW_ENCRYPTION  (1U)

#define DATA_MAX_LEN   (96U)
static uint8_t encrypted_data[DATA_MAX_LEN];
static uint32_t crc_dummy;

esp_err_t settings_nvs_load_key(const char *key, void *data, size_t len)
{
    if (!key || !data || len == 0) return ESP_ERR_INVALID_ARG;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(TAG, "NVS namespace '%s' not found", NVS_NAMESPACE);
        } else {
            ESP_LOGE(TAG, "nvs_open failed for '%s': %s", NVS_NAMESPACE, esp_err_to_name(err));
        }
        return err;
    }

    size_t required = len;
    if((required > DATA_MAX_LEN) && (required % 16 != 0)) {
        ESP_LOGE(TAG, "invalid len %d", (unsigned)required);
        err = ESP_ERR_INVALID_ARG;
    }
    else {
        #if DFW_ENCRYPTION
            err = nvs_get_blob(handle, key, encrypted_data, &required);
            if (err == ESP_OK) {
                if (required != len) {
                    ESP_LOGE(TAG, "NVS key '%s' size mismatch (expected %u, got %u)", key, (unsigned)len, (unsigned)required);
                    err = ESP_ERR_INVALID_SIZE;
                }
                else {
                    // Decrypt data
                    AesDecryptChunk(encrypted_data, (uint8_t *)data, len, &crc_dummy);
                    ESP_LOGI(TAG, "Loaded key '%s' from NVS", key);
                }
            } 
            else {
                ESP_LOGE(TAG, "nvs_get_blob('%s') failed: %s", key, esp_err_to_name(err));
            }

        #else
            err = nvs_get_blob(handle, key, data, &required);
            if (err == ESP_ERR_NVS_NOT_FOUND) {
                ESP_LOGW(TAG, "NVS key '%s' not found", key);
            } else if (err == ESP_OK) {
                if (required != len) {
                    ESP_LOGW(TAG, "NVS key '%s' size mismatch (expected %u, got %u)", key, (unsigned)len, (unsigned)required);
                }
                ESP_LOGI(TAG, "Loaded key '%s' from NVS", key);
            } else {
                ESP_LOGE(TAG, "nvs_get_blob('%s') failed: %s", key, esp_err_to_name(err));
            }
        #endif
    }

    nvs_close(handle);
    return err;
}

esp_err_t settings_nvs_save_key(const char *key, const void *data, size_t len)
{
    if (!key || !data || len == 0) return ESP_ERR_INVALID_ARG;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open RW failed for '%s': %s", NVS_NAMESPACE, esp_err_to_name(err));
        return err;
    }

    #if DFW_ENCRYPTION
        if((len > DATA_MAX_LEN) && (len % 16 != 0)) {
            ESP_LOGE(TAG, "invalid len %d", (unsigned)len);
            nvs_close(handle);
            return ESP_ERR_INVALID_ARG;
        }
        // Encrypt data
        AesEncryptChunk((uint8_t *)data, encrypted_data, len, &crc_dummy);
        err = nvs_set_blob(handle, key, encrypted_data, len);
    #else
        err = nvs_set_blob(handle, key, data, len);
    #endif
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "nvs_set_blob('%s') failed: %s", key, esp_err_to_name(err));
            nvs_close(handle);
            return err;
        }

        err = nvs_commit(handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
        } else {
            ESP_LOGI(TAG, "Saved key '%s' to NVS", key);
        }

    nvs_close(handle);
    return err;
}
