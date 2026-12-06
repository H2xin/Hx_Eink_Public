#ifndef KEY_H
#define KEY_H

#include <stdint.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define KEY_GPIO GPIO_NUM_5 // 震动开关导通时将输入拉低

void KEY_Init(void);
int64_t KEY_Wait_Tap(TickType_t timeout);
void KEY_Stop(void);
void KEY_Enable_Deep_Sleep_Wakeup(void);

#endif /* KEY_H */
