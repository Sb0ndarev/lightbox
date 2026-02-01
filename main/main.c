#include "esp_log.h"
#include "nvs_flash.h"

#include "lightbox_app.h"
#include "console.h"

//static const char *TAG = "MAIN";

void app_main(void)
{
    /* Initialize NVS */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* Инициализация и запуск консоли */
    console_init();

    lightbox_init();

    // BaseType_t rc = xTaskCreate(rfid_reader_main, "app", 8192, NULL, 5, NULL);
    // if (rc != pdPASS) {
    //     ESP_LOGE("MAIN", "xTask: %ld", (long)rc);
    // }

    /* Запуск REPL консоли в контексте app_main (низкий приоритет) */
    console_start();
}
