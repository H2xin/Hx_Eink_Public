#ifndef DRV_ADC_H
#define DRV_ADC_H

#include <stdint.h>
#include "esp_log.h"                 // ADC 日志
#include "esp_adc/adc_oneshot.h"     // 单次采样
#include "esp_adc/adc_cali.h"        // 原始码值校准
#include "esp_adc/adc_cali_scheme.h" // 曲线拟合校准

#define ADC_BAT_CHANNEL ADC_CHANNEL_0 // GPIO0，ADC1 电池分压采样

void ADC_Init(void);
void ADC_ReadVoltage(int *voltage_mv);

#endif
