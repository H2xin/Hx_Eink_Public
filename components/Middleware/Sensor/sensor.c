#include "sensor.h"

/**
 * @brief 每隔 1 分钟采集一次电池电压和估算电量。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
void Sensor_Task(void *arg)
{
	while (1)
	{
		int battery_mv = -1; // 电池端电压，负值表示未取得读数
		uint8_t battery_percent = 0; // 本次估算电量，单位 %

		BAT_Read(&battery_mv, &battery_percent);
		if (battery_mv >= 0) // 仅发布有效读数
		{
			HTTP_Set_Battery_Percent(battery_percent);
			ESP_LOGI("sensor", "电池电压 %d mV，电量 %u%%", battery_mv, (unsigned)battery_percent);
		}
		vTaskDelay(pdMS_TO_TICKS(60000)); // 采样结束后等待 60 秒
	}
}
