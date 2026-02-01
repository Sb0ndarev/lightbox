#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef struct {
    int adc_unit;        /* ADC unit (platform-dependent) */
    int adc_channel;     /* ADC channel number */
    uint32_t vref_mv;    /* ADC reference voltage in millivolts */
    float divider_ratio; /* multiplier to convert ADC voltage to VIN (VIN = adc_voltage * divider_ratio) */
} vin_measure_config_t;

esp_err_t vin_measure_init(void);
