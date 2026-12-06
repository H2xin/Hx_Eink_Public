#ifndef HXEINK_POWER_H
#define HXEINK_POWER_H

#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "bsp_image.h"
#include "bsp_nvs.h"
#include "bsp_wifi_ap.h"
#include "key.h"
#include "led.h"

#define POWER_TAP_WINDOW_MS 3000 // 每组敲击的判断窗口，单位 ms

typedef enum
{
	POWER_BOOT_IDLE,
	POWER_BOOT_HOTSPOT,
	POWER_BOOT_NEXT_IMAGE,
	POWER_BOOT_TIMED_IMAGE,
} power_boot_action_t;

power_boot_action_t POWER_Get_Boot_Action(void);
void POWER_Task(void *arg);

#endif /* HXEINK_POWER_H */
