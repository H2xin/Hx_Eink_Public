#ifndef BSP_LED_H
#define BSP_LED_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "bsp_image.h"
#include "driver/gpio.h"
#include "driver/ledc.h"

#define LED_GPIO GPIO_NUM_8
#define LED_PWM_FREQUENCY_HZ 1000
#define LED_BRIGHTNESS_MAX 255U
#define LED_BREATH_MIN 13U
#define LED_STEP_MS 20
#define LED_BREATH_HALF_MS 600

void LED_Init(void);
void LED_Task(void *arg);
void LED_Set_Brightness(uint8_t brightness);

#endif /* BSP_LED_H */
