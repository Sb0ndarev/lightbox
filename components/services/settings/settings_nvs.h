#pragma once

#include "settings.h"
#include "esp_err.h"

// Internal NVS helpers for the settings component.
// These functions are implementation details of the settings module.

// Generic key read/write
esp_err_t settings_nvs_load_key(const char *key, void *data, size_t len);
esp_err_t settings_nvs_save_key(const char *key, const void *data, size_t len);

