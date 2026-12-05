#ifndef KEY_H
#define KEY_H

#include <inttypes.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define KEY_GPIO GPIO_NUM_5 // 震动开关导通时将输入拉低
#define KEY_TEST_QUIET_US 80000 // 相邻下降沿静默满 80 ms 后，计下一次敲击

void KEY_Test_Task(void *arg);

#endif /* KEY_H */
