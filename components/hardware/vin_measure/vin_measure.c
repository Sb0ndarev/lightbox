#include "vin_measure.h"
#include "esp_log.h"
#include "driver/adc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "VIN";

// static bool s_initialized = false;

static uint32_t adc_raw;
static uint32_t voltage;
static uint32_t external_voltage;
static bool do_calibration1_chan1 = false;
adc_cali_handle_t adc1_cali_chan1_handle = NULL;
static bool example_adc_calibration_init(adc_unit_t unit, adc_channel_t channel, adc_atten_t atten, adc_cali_handle_t *out_handle);
//static void example_adc_calibration_deinit(adc_cali_handle_t handle);
#define VOLTAGE_DIVIDER_RATIO ((CONFIG_VIN_RESISTOR_HIGH + CONFIG_VIN_RESISTOR_LOW)/CONFIG_VIN_RESISTOR_LOW)
#define EXAMPLE_ADC_ATTEN           ADC_ATTEN_DB_12
adc_oneshot_unit_handle_t adc1_handle;

TaskHandle_t pxADC_Conv;
void vADC_singleConversion_task(void *arg);

esp_err_t vin_measure_init(void)
{
    //-------------ADC1 Init---------------//
    adc_oneshot_unit_init_cfg_t init_config1 = {
        .unit_id = ADC_UNIT_1,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config1, &adc1_handle));

    //-------------ADC1 Config---------------//
    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = EXAMPLE_ADC_ATTEN,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, CONFIG_VIN_ADC_CHANNEL, &config));

    //-------------ADC1 Calibration Init---------------//
    do_calibration1_chan1 = example_adc_calibration_init(ADC_UNIT_1, CONFIG_VIN_ADC_CHANNEL, EXAMPLE_ADC_ATTEN, &adc1_cali_chan1_handle);

    xTaskCreate(vADC_singleConversion_task, "adc_conv", 4096, NULL, 2, &pxADC_Conv);
    return ESP_OK;
}

/**
 * @brief 
 * 
 * @param arg 
 */
void vADC_singleConversion_task(void *arg)
{
    while(1) {
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, CONFIG_VIN_ADC_CHANNEL, (int*)&adc_raw));
        if (do_calibration1_chan1) {
            ESP_ERROR_CHECK(adc_cali_raw_to_voltage(adc1_cali_chan1_handle, adc_raw, (int*)&voltage));
            external_voltage = VOLTAGE_DIVIDER_RATIO * voltage;
            ESP_LOGI(TAG, "ADC%d Channel[%d] Raw: %d, ADC mV: %d, External mV: %d (ratio=%d)",
                     ADC_UNIT_1 + 1, CONFIG_VIN_ADC_CHANNEL, adc_raw, voltage, external_voltage, VOLTAGE_DIVIDER_RATIO);
        } else {
            ESP_LOGI(TAG, "ADC%d Channel[%d] Raw (no cali): %d", ADC_UNIT_1 + 1, CONFIG_VIN_ADC_CHANNEL, adc_raw);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    vTaskDelete(NULL);
}

static bool example_adc_calibration_init(adc_unit_t unit, adc_channel_t channel, adc_atten_t atten, adc_cali_handle_t *out_handle)
{
    adc_cali_handle_t handle = NULL;
    esp_err_t ret = ESP_FAIL;
    bool calibrated = false;

    #if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
        if (!calibrated) {
            //ESP_LOGI(TAG, "calibration scheme version is %s", "Curve Fitting");
            adc_cali_curve_fitting_config_t cali_config = {
                .unit_id = unit,
                .chan = channel,
                .atten = atten,
                .bitwidth = ADC_BITWIDTH_DEFAULT,
            };
            ret = adc_cali_create_scheme_curve_fitting(&cali_config, &handle);
            if (ret == ESP_OK) {
                calibrated = true;
            }
        }
    #endif

    #if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
        if (!calibrated) {
            //ESP_LOGI(TAG, "calibration scheme version is %s", "Line Fitting");
            adc_cali_line_fitting_config_t cali_config = {
                .unit_id = unit,
                .atten = atten,
                .bitwidth = ADC_BITWIDTH_DEFAULT,
            };
            ret = adc_cali_create_scheme_line_fitting(&cali_config, &handle);
            if (ret == ESP_OK) {
                calibrated = true;
            }
        }
    #endif

    *out_handle = handle;
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Calibration Success");
    } else if (ret == ESP_ERR_NOT_SUPPORTED || !calibrated) {
        ESP_LOGW(TAG, "eFuse not burnt, skip software calibration");
    } else {
        ESP_LOGE(TAG, "Invalid arg or no memory");
    }

    return calibrated;
}
