#ifndef HXEINK_POWER_H
#define HXEINK_POWER_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "bsp_image.h"
#include "bsp_nvs.h"
#include "bsp_wifi_ap.h"

void POWER_Task(void *arg);
bool POWER_Is_Management_Boot(void);

#endif /* HXEINK_POWER_H */
