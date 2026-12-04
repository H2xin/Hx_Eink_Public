#ifndef BAT_H
#define BAT_H

#include <stdint.h>
#include "drv_adc.h" // GPIO0 分压点电压采样

uint8_t BAT_Calculate_Percent(int voltage_mv);
void BAT_Read(int *voltage_mv, uint8_t *percent);

#endif
