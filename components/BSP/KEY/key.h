#ifndef KEY_H
#define KEY_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#define KEY_GPIO GPIO_NUM_5 // 震动开关导通时将输入拉低
#define KEY_C06_GROUP_GAP_MS 120 // C06 振动结束前的静默时间，单位毫秒

typedef enum
{
	KEY_SHAKE_IDLE,
	KEY_SHAKE_COLLECTING,
	KEY_SHAKE_DETECTED,
} key_shake_state_t;

void KEY_Init(void);
key_shake_state_t KEY_Wait_Shake(TickType_t timeout);
void KEY_Stop(void);
void KEY_Enable_Deep_Sleep_Wakeup(void);

#endif /* KEY_H */
