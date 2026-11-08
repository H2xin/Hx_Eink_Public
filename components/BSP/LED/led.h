#ifndef BSP_LED_H
#define BSP_LED_H

#include <stdbool.h>
#include "driver/gpio.h"

#define LED_GPIO GPIO_NUM_8

void LED_Init(void);
void LED_State(bool state);

#endif /* BSP_LED_H */
