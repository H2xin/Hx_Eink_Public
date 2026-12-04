#include "power.h"

static void POWER_Wait_For_Image(void);

/**
 * @brief SuperMini 的 RST 拉低 EN，和首次上电使用同一个复位原因。
 */
bool POWER_Is_Management_Boot(void)
{
	return esp_reset_reason() == ESP_RST_POWERON;
}

/**
 * @brief 普通开机开放热点，RTC 定时唤醒时直接更新相册画面。
 */
void POWER_Task(void *arg)
{
	bool timer_wakeup = (esp_sleep_get_wakeup_causes() & (1U << ESP_SLEEP_WAKEUP_TIMER)) != 0;
	album_schedule_t schedule;

	if (POWER_Is_Management_Boot() == true) // 上电或按 RST，允许手机连接
	{
		WIFI_AP_Init();
		while (WIFI_AP_Should_Sleep() == false)
		{
			vTaskDelay(pdMS_TO_TICKS(250));
		}
		ESP_LOGI("POWER", "热点会话结束，关闭 Wi-Fi");
		WIFI_AP_Stop();
	}

	NVS_Get_Album_Schedule(&schedule);
	POWER_Wait_For_Image(); // 等首次引导或已有图片处理完毕
	if (timer_wakeup == true && schedule.enabled == 1)
	{
		ESP_LOGI("POWER", "定时唤醒，准备换图");
		IMAGE_Show_Next(schedule.random == 1);
		POWER_Wait_For_Image();
	}

	if (schedule.enabled == 1 && IMAGE_Album_Has_Next() == true)
	{
		uint64_t interval_us = (uint64_t)schedule.minutes * 60U * 1000000U;
		esp_err_t ret = esp_sleep_enable_timer_wakeup(interval_us);
		if (ret == ESP_OK)
		{
			ESP_LOGI("POWER", "进入深睡，%lu 分钟后唤醒换图", (unsigned long)schedule.minutes);
		}
		else
		{
			ESP_LOGE("POWER", "启动定时唤醒失败：%s", esp_err_to_name(ret));
		}
	}
	else if (schedule.enabled == 1)
	{
		ESP_LOGI("POWER", "相册没有可切换的照片，进入深睡，按 RST 可开启热点");
	}
	else
	{
		ESP_LOGI("POWER", "进入深睡，按 RST 可开启热点");
	}
	esp_deep_sleep_start();
}

/**
 * @brief 等待显示任务刷完并记录当前画面。
 */
static void POWER_Wait_For_Image(void)
{
	while (IMAGE_Is_Busy() == true)
	{
		vTaskDelay(pdMS_TO_TICKS(100));
	}
}
