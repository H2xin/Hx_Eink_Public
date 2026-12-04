#ifndef SENSOR_H
#define SENSOR_H

#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "BAT.h"
#include "bsp_http.h"

void Sensor_Task(void *arg);

#endif /* SENSOR_H */
