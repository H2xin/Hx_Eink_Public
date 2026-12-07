#include "power.h"

RTC_DATA_ATTR static int64_t album_deadline_us; // 下次定时换图时间，跨深睡保留，单位微秒

static bool POWER_Run_Hotspot(bool sleep_after_refresh);
static void POWER_Wait_For_Image(void);
static int64_t POWER_Now_Us(void);
static void POWER_Enter_Sleep(bool shake_enabled);

/**
 * @brief 从唤醒来源和摇晃判定决定本次启动动作。
 */
power_boot_action_t POWER_Get_Boot_Action(void)
{
	uint32_t wake_causes = esp_sleep_get_wakeup_causes(); // 本轮唤醒原因位图
	bool timer_wakeup = (wake_causes & (1U << ESP_SLEEP_WAKEUP_TIMER)) != 0; // RTC 轮播到期
	int64_t confirm_until_us; // 唤醒确认窗口结束时间，单位微秒
	key_shake_state_t shake_state; // 本轮唤醒后的振动判定

	if ((wake_causes & (1U << ESP_SLEEP_WAKEUP_GPIO)) != 0) // GPIO 电平变化先唤醒芯片，再确认摇晃
	{
		KEY_Init();
		ESP_LOGI("POWER", "GPIO 唤醒，确认摇一摇");
		confirm_until_us = esp_timer_get_time() + 5000000; // 最多用 5 秒确认本次摇晃
		while (esp_timer_get_time() < confirm_until_us)
		{
			shake_state = KEY_Wait_Shake(pdMS_TO_TICKS(220)); // 没有后续振动时尽快重返深睡
			if (shake_state == KEY_SHAKE_DETECTED) // 本次摇晃通过判定
			{
				ESP_LOGI("POWER", "摇一摇确认，退出深睡");
				return POWER_BOOT_RESUMED;
			}
			if (shake_state == KEY_SHAKE_IDLE) // 短促振动已结束，无需等到 5 秒
			{
				break;
			}
		}
		KEY_Stop();
		if (timer_wakeup == false) // 短促振动未达到门槛，继续深睡
		{
			ESP_LOGI("POWER", "未确认摇晃，返回深睡");
			POWER_Enter_Sleep(true);
		}
	}
	if (timer_wakeup == true) // 到点换图，刷完继续深睡
	{
		return POWER_BOOT_TIMED_IMAGE;
	}
	album_deadline_us = 0;
	return POWER_BOOT_HOTSPOT; // RST 和正常上电默认清醒
}

/**
 * @brief 管理热点、定时轮播与摇晃入睡。
 *
 * @param[in] arg 指向 app_main 保存的启动动作。
 */
void POWER_Task(void *arg)
{
	power_boot_action_t action = *(const power_boot_action_t *)arg; // 本轮启动动作
	album_schedule_t schedule; // 网页保存的定时换图设置
	int64_t interval_us; // 换图间隔，单位微秒
	bool sleep_requested = action == POWER_BOOT_TIMED_IMAGE; // 定时唤醒结束后恢复深睡
	bool sleep_after_refresh = false; // 摇醒换图后，热点无人连接时自动深睡

	/**唤醒时先处理本地照片**/
	if (action == POWER_BOOT_HOTSPOT) // RST 或上电，开始接收摇晃
	{
		KEY_Init();
	}
	else // 深睡唤醒，读取相册换图设置
	{
		NVS_Get_Album_Schedule(&schedule);
		if (action == POWER_BOOT_RESUMED || schedule.enabled == 1) // 摇醒即可换图，定时唤醒按定时开关
		{
			POWER_Wait_For_Image(); // 先让首次引导处理完毕
			sleep_after_refresh = action == POWER_BOOT_RESUMED && IMAGE_Album_Has_Next(); // 有下一张照片时，热点窗口跟随本次刷屏
			ESP_LOGI("POWER", "%s，准备切换本地照片", action == POWER_BOOT_RESUMED ? "摇一摇唤醒" : "定时唤醒");
			IMAGE_Show_Next(schedule.random == 1);
		}
	}

	/**热点会话**/
	if (action != POWER_BOOT_TIMED_IMAGE) // RST 或摇醒，允许手机首次连接
	{
		sleep_requested = POWER_Run_Hotspot(sleep_after_refresh);
		NVS_Get_Album_Schedule(&schedule); // 热点期间的网页保存可能更新设置
	}
	POWER_Wait_For_Image();
	interval_us = (int64_t)schedule.minutes * 60 * 1000000;

	/**清醒期间继续轮播，摇晃后入睡**/
	album_deadline_us = 0;
	if (schedule.enabled == 1 && IMAGE_Album_Has_Next() == true)
	{
		album_deadline_us = POWER_Now_Us() + interval_us;
	}
	if (sleep_requested == false) // 热点关闭后继续清醒
	{
		ESP_LOGI("POWER", "保持清醒，摇一摇切换休眠%s", schedule.shake_enabled == 1 ? "开启" : "关闭");
		while (1)
		{
			if (KEY_Wait_Shake(pdMS_TO_TICKS(100)) == KEY_SHAKE_DETECTED && schedule.shake_enabled == 1)
			{
				ESP_LOGI("POWER", "摇一摇确认，准备进入深睡");
				break;
			}
			if (album_deadline_us != 0 && POWER_Now_Us() >= album_deadline_us && IMAGE_Is_Busy() == false) // 本地轮播到期
			{
				IMAGE_Show_Next(schedule.random == 1);
				album_deadline_us = POWER_Now_Us() + interval_us;
			}
		}
	}
	if (action != POWER_BOOT_TIMED_IMAGE) // 停止双边沿接收，再配置深睡唤醒
	{
		KEY_Stop();
	}
	POWER_Wait_For_Image();
	POWER_Enter_Sleep(schedule.shake_enabled == 1);
}

/**
 * @brief 管理本轮热点，结束前等待已开始的图片操作完成。
 *
 * @param[in] sleep_after_refresh 本次由摇醒换图开启热点，刷完时决定是否入睡。
 * @return 收到入睡摇晃、手机断开，或摇醒刷完时无人连接，则返回 true。
 */
static bool POWER_Run_Hotspot(bool sleep_after_refresh)
{
	album_schedule_t schedule; // 网页最新保存的摇晃设置
	wifi_ap_state_t hotspot_state; // 当前热点连接状态
	bool image_busy; // 当前仍在接收图片或刷屏
	bool sleep_requested = false; // 是否已收到入睡命令

	WIFI_AP_Init();
	LED_Set_Hotspot_Active(true);
	while (1)
	{
		if (KEY_Wait_Shake(pdMS_TO_TICKS(100)) == KEY_SHAKE_DETECTED && sleep_requested == false) // 记住入睡命令，等图片处理完成
		{
			NVS_Get_Album_Schedule(&schedule);
			if (schedule.shake_enabled == 1)
			{
				sleep_requested = true;
				ESP_LOGI("POWER", "摇一摇确认，等图片处理完成后进入深睡");
			}
		}
		hotspot_state = WIFI_AP_Get_State();
		image_busy = IMAGE_Is_Busy();
		if (hotspot_state == WIFI_AP_DISCONNECTED && sleep_requested == false) // 手机断开后，完成图片处理就入睡
		{
			sleep_requested = true;
			ESP_LOGI("POWER", "手机已断开热点，图片处理完成后进入深睡");
		}
		if (sleep_after_refresh == true && image_busy == false) // 刷完时只判断一次是否还有手机连接
		{
			sleep_after_refresh = false;
			if (hotspot_state != WIFI_AP_CONNECTED && sleep_requested == false)
			{
				sleep_requested = true;
				ESP_LOGI("POWER", "摇醒换图结束，热点无人连接，准备进入深睡");
			}
		}
		if ((sleep_requested == true || hotspot_state == WIFI_AP_TIMEOUT) && image_busy == false)
		{
			break;
		}
	}
	WIFI_AP_Stop();
	LED_Set_Hotspot_Active(false);
	return sleep_requested;
}

/**
 * @brief 等待显示任务完成并记录当前画面。
 */
static void POWER_Wait_For_Image(void)
{
	while (IMAGE_Is_Busy() == true)
	{
		vTaskDelay(pdMS_TO_TICKS(100));
	}
}

/**
 * @brief 读取深睡期间仍持续走时的系统时钟，单位微秒。
 */
static int64_t POWER_Now_Us(void)
{
	struct timeval now; // 当前系统时间

	gettimeofday(&now, NULL);
	return (int64_t)now.tv_sec * 1000000 + now.tv_usec;
}

/**
 * @brief 配置 C06 与轮播唤醒，进入深睡并保留当前画面。
 *
 * @param[in] shake_enabled 是否启用 C06 唤醒。
 */
static void POWER_Enter_Sleep(bool shake_enabled)
{
	int64_t remaining_us; // 距下次轮播的时间，单位微秒

	if (shake_enabled == true)
	{
		KEY_Enable_Deep_Sleep_Wakeup();
	}
	if (album_deadline_us != 0) // 已安排下一次定时换图
	{
		remaining_us = album_deadline_us - POWER_Now_Us();
		if (remaining_us <= 0) // 轮播已到期，入睡后尽快由定时器唤醒
		{
			remaining_us = 1000;
		}
		esp_sleep_enable_timer_wakeup((uint64_t)remaining_us);
		ESP_LOGI("POWER", "下次定时换图约 %lu 秒后", (unsigned long)((remaining_us + 999999) / 1000000));
	}
	ESP_LOGI("POWER", "进入深睡，摇晃唤醒%s", shake_enabled ? "开启" : "关闭");
	esp_deep_sleep_start();
}
