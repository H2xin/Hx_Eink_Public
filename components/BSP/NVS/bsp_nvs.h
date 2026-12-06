#ifndef BSP_NVS_H
#define BSP_NVS_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#define ALBUM_SCHEDULE_MAX_MINUTES (999U * 60U + 59U)

typedef struct
{
	uint32_t minutes;
	uint8_t enabled;
	uint8_t random;
	uint8_t tap_enabled; // 1 表示允许双敲换图
} album_schedule_t;

void nvs_init(void);
void NVS_Get_Album_Schedule(album_schedule_t *schedule);
bool NVS_Set_Album_Schedule(const album_schedule_t *schedule);

#endif /* BSP_NVS_H */
