#include "power.h"

RTC_DATA_ATTR static int64_t album_deadline_us; // 下次定时换图时间，跨深睡保留，单位微秒

static void POWER_Run_Hotspot(bool tap_enabled, int64_t *cycle_start_us);
static int64_t POWER_Advance_Album(void);
static void POWER_Wait_For_Image(void);
static int64_t POWER_Now_Us(void);
static void POWER_Enter_Sleep(bool tap_enabled);

/**
 * @brief 从唤醒来源和敲击次数决定本次启动动作。
 */
power_boot_action_t POWER_Get_Boot_Action(void)
{
	uint32_t wake_causes = esp_sleep_get_wakeup_causes(); // 本轮唤醒原因位图
	esp_reset_reason_t reset_reason = esp_reset_reason(); // 区分上电和 USB 烧录复位
	bool timer_wakeup = (wake_causes & (1U << ESP_SLEEP_WAKEUP_TIMER)) != 0; // RTC 轮播计时到期

	if ((wake_causes & (1U << ESP_SLEEP_WAKEUP_GPIO)) != 0) // 唤醒敲击算第一下
	{
		KEY_Init();
		if (KEY_Wait_Tap(pdMS_TO_TICKS(POWER_TAP_WINDOW_MS)) >= 0) // 确认第二下后立即换图
		{
			return POWER_BOOT_NEXT_IMAGE;
		}
		KEY_Stop();
		if (timer_wakeup == false) // 三秒内没有第二下，按原轮播期限继续休眠
		{
			POWER_Enter_Sleep(true); // 本轮由 GPIO 唤醒，敲击开关仍开启
		}
	}

	if (timer_wakeup == true) // RTC 定时唤醒
	{
		return POWER_BOOT_TIMED_IMAGE;
	}
	if (reset_reason == ESP_RST_POWERON || reset_reason == ESP_RST_USB) // 上电、按 RST 或 USB 烧录后打开热点
	{
		return POWER_BOOT_HOTSPOT;
	}
	return POWER_BOOT_IDLE;
}

/**
 * @brief 执行本轮热点或换图动作，完成后进入深睡。
 *
 * @param[in] arg 指向 app_main 保存的启动动作。
 */
void POWER_Task(void *arg)
{
	power_boot_action_t action = *(const power_boot_action_t *)arg; // 本轮启动动作
	album_schedule_t schedule; // 相册轮播设置
	bool tap_enabled = action == POWER_BOOT_NEXT_IMAGE; // 唤醒换图已在启动时开启敲击接收
	int64_t cycle_start_us = 0; // 双敲重启计时的时刻，单位微秒
	int64_t refresh_start_us; // 提交刷屏的时间，单位微秒
	int64_t group_start_us = 0; // 刷屏期间这组敲击的首沿时间，单位微秒
	int64_t tap_us; // 本次敲击的时间戳，单位微秒
	uint8_t refresh_taps = 0; // 刷屏期间一组有效敲击数

	/**敲击换图与热点手势**/
	if (action == POWER_BOOT_HOTSPOT) // 上电或复位启动的热点需要开始接收敲击
	{
		NVS_Get_Album_Schedule(&schedule);
		tap_enabled = schedule.tap_enabled == 1;
		if (tap_enabled == true)
		{
			KEY_Init();
		}
	}
	else if (action == POWER_BOOT_NEXT_IMAGE) // 第二下已确认，继续使用本轮敲击队列
	{
		POWER_Wait_For_Image(); // 等首次引导结束，避免占用显示任务
		ESP_LOGI("POWER", "敲击换图，准备显示下一张");
		refresh_start_us = esp_timer_get_time();
		cycle_start_us = POWER_Advance_Album();
		while (IMAGE_Is_Busy() == true && refresh_taps < 3)
		{
			tap_us = KEY_Wait_Tap(pdMS_TO_TICKS(20)); // 每 20 ms 检查一次刷屏是否结束
			if (tap_us < refresh_start_us || IMAGE_Is_Busy() == false) // 等待超时或敲击发生在本次刷屏之外
			{
				continue;
			}
			if (refresh_taps == 0 || tap_us - group_start_us >= POWER_TAP_WINDOW_MS * 1000LL) // 首次敲击或上一组已超时
			{
				group_start_us = tap_us;
				refresh_taps = 0;
			}
			refresh_taps++;
		}
		if (refresh_taps == 3) // 转入热点管理，继续接收敲击
		{
			action = POWER_BOOT_HOTSPOT;
		}
		else // 换图结束后不再接收本轮敲击
		{
			KEY_Stop();
		}
	}

	/**热点管理**/
	if (action == POWER_BOOT_HOTSPOT) // 上电、复位或刷屏期间敲三下
	{
		POWER_Run_Hotspot(tap_enabled, &cycle_start_us);
	}

	/**相册换图**/
	NVS_Get_Album_Schedule(&schedule);
	POWER_Wait_For_Image(); // 等首次引导或已有图片处理完毕
	if (action == POWER_BOOT_TIMED_IMAGE && schedule.enabled == 1) // 定时唤醒，沿用网页设置的顺序
	{
		ESP_LOGI("POWER", "定时唤醒，准备换图");
		IMAGE_Show_Next(schedule.random == 1);
		POWER_Wait_For_Image();
	}

	/**安排下一次唤醒**/
	album_deadline_us = 0;
	if (schedule.enabled == 1 && IMAGE_Album_Has_Next() == true) // 相册有图可切换时启动轮播计时
	{
		if (cycle_start_us == 0) // 没有手动快进，从本轮结束时开始计时
		{
			cycle_start_us = POWER_Now_Us();
		}
		album_deadline_us = cycle_start_us + (int64_t)schedule.minutes * 60 * 1000000;
	}
	else if (schedule.enabled == 1) // 相册没有下一张照片
	{
		ESP_LOGI("POWER", "相册没有可切换的照片");
	}
	POWER_Enter_Sleep(schedule.tap_enabled == 1);
}

/**
 * @brief 开启热点会话，只在等候手机连接时处理双敲换图。
 *
 * @param[in] tap_enabled 本轮热点是否接收敲击。
 * @param[out] cycle_start_us 热点期间发生双敲时，更新轮播起点，单位微秒。
 */
static void POWER_Run_Hotspot(bool tap_enabled, int64_t *cycle_start_us)
{
	int64_t hotspot_start_us; // 热点开启时间，单位微秒
	int64_t first_tap_us = -1; // 双敲的首沿时间，负值表示尚未收到
	int64_t tap_us; // 本次敲击的时间戳，单位微秒
	wifi_ap_state_t hotspot_state; // 当前热点连接状态
	bool image_busy; // 收图或刷屏是否正在进行

	WIFI_AP_Init();
	LED_Set_Hotspot_Active(true);
	hotspot_start_us = esp_timer_get_time();
	while (1)
	{
		tap_us = -1; // 关闭敲击时，本轮只检查热点和刷屏状态
		if (tap_enabled == true)
		{
			tap_us = KEY_Wait_Tap(pdMS_TO_TICKS(250)); // 等敲击，每 250 ms 检查一次热点状态
		}
		else
		{
			vTaskDelay(pdMS_TO_TICKS(250)); // 每 250 ms 检查一次热点状态
		}
		hotspot_state = WIFI_AP_Get_State();
		image_busy = IMAGE_Is_Busy();
		if (hotspot_state == WIFI_AP_FINISHED && image_busy == false) // 会话结束且图片处理完成后关闭热点
		{
			break;
		}
		if (hotspot_state != WIFI_AP_WAITING || image_busy == true) // 手机连接、会话结束或正在刷屏时清空双敲进度
		{
			first_tap_us = -1;
			continue;
		}
		if (tap_us < hotspot_start_us) // 跳过超时及开启热点之前的敲击
		{
			continue;
		}
		if (first_tap_us < 0 || tap_us - first_tap_us >= POWER_TAP_WINDOW_MS * 1000LL) // 第一敲或上一组已超时
		{
			first_tap_us = tap_us;
			continue;
		}
		first_tap_us = -1;
		*cycle_start_us = POWER_Advance_Album();
	}
	if (tap_enabled == true)
	{
		KEY_Stop();
	}
	ESP_LOGI("POWER", "热点会话结束，关闭 Wi-Fi");
	WIFI_AP_Stop();
	LED_Set_Hotspot_Active(false);
}

/**
 * @brief 清零本轮倒计时，按网页设置立即换图。
 *
 * @return 新一轮计时的起点，单位微秒。
 */
static int64_t POWER_Advance_Album(void)
{
	album_schedule_t schedule; // 网页保存的相册设置
	int64_t cycle_start_us = POWER_Now_Us(); // 第二下确认后的新一轮起点

	album_deadline_us = 0;
	NVS_Get_Album_Schedule(&schedule);
	IMAGE_Show_Next(schedule.random == 1);
	return cycle_start_us;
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
 * @brief 按轮播剩余时间设置定时唤醒，并按设置启用 GPIO5 敲击唤醒。
 *
 * @param[in] tap_enabled 是否允许 GPIO5 敲击唤醒。
 */
static void POWER_Enter_Sleep(bool tap_enabled)
{
	int64_t remaining_us; // 距下次轮播的时间，单位微秒

	if (tap_enabled == true)
	{
		KEY_Enable_Deep_Sleep_Wakeup();
	}
	if (album_deadline_us != 0) // 轮播已有下一次换图期限
	{
		remaining_us = album_deadline_us - POWER_Now_Us();
		if (remaining_us <= 0) // 处理敲击期间轮播到期，入睡后尽快由定时器唤醒
		{
			remaining_us = 1000; // 延迟 1 ms 触发定时唤醒
		}
		esp_sleep_enable_timer_wakeup((uint64_t)remaining_us); // 换图间隔已在保存和读取设置时限制
		ESP_LOGI("POWER", "下次定时换图约 %lu 秒后", (unsigned long)((remaining_us + 999999) / 1000000));
	}
	ESP_LOGI("POWER", "进入深睡，敲击唤醒%s", tap_enabled ? "开启" : "关闭");
	esp_deep_sleep_start();
}
