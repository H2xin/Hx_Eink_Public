#include "led.h"

static atomic_bool hotspot_active; // 电池版热点会话是否在运行

/**
 * @brief 初始化板载蓝灯的 PWM，默认熄灭。
 */
void LED_Init(void)
{
	/* 先将板载 LED 置于熄灭电平，再由 PWM 接管。 */
	gpio_set_level(LED_GPIO, 1);
	gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);

	/* ESP32-C3 的 LEDC 使用低速模式。 */
	ledc_timer_config_t timer = {
		.speed_mode = LEDC_LOW_SPEED_MODE,	 // 选择低速模式
		.duty_resolution = LEDC_TIMER_8_BIT, // 8 位亮度
		.timer_num = LEDC_TIMER_0,			 // 使用定时器 0
		.freq_hz = LED_PWM_FREQUENCY_HZ,	 // PWM 载波频率，单位 Hz
		.clk_cfg = LEDC_AUTO_CLK,			 // 由驱动选择时钟
	};
	ledc_timer_config(&timer);

	/* 板载蓝灯低电平点亮，反相后占空比越大越亮。 */
	ledc_channel_config_t channel = {
		.gpio_num = LED_GPIO,			   // 板载蓝灯输出
		.speed_mode = LEDC_LOW_SPEED_MODE, // 与定时器模式一致
		.channel = LEDC_CHANNEL_0,		   // 使用通道 0
		.timer_sel = LEDC_TIMER_0,		   // 绑定定时器 0
		.duty = 0,						   // 上电熄灭
		.hpoint = 0,					   // 从周期起点输出
		.flags.output_invert = 1,		   // 低电平有效
	};
	ledc_channel_config(&channel);
}

/**
 * @brief 设置板载蓝灯亮度，由 LED_Task 单独调用。
 *
 * @param[in] brightness 0 为熄灭，255 为最大亮度。
 */
void LED_Set_Brightness(uint8_t brightness)
{
	ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, brightness);
	ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

/**
 * @brief 设置电池版热点开启期间的常亮状态。
 *
 * @param[in] active 电池版热点是否开启。
 */
void LED_Set_Hotspot_Active(bool active)
{
	hotspot_active = active;
}

/**
 * @brief 更新板载蓝灯，热点开启期间优先常亮。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
void LED_Task(void *arg)
{
	TickType_t phase_start = 0;
	bool breathing = false;
	bool device_fault = false;

	while (1)
	{
		image_status_t status;
		IMAGE_Get_Status(&status);
		const TickType_t now = xTaskGetTickCount();
		if (status.state == IMAGE_STATE_ERROR && strcmp(status.error_stage, "receive") != 0)
		{
			device_fault = true;
		}
		else if (status.state == IMAGE_STATE_DONE)
		{
			device_fault = false;
		}

		/**灯效更新**/
		uint8_t brightness = 0;
		if (hotspot_active == true) // 热点开启后，收图或刷屏期间也保持常亮
		{
			breathing = false;
			brightness = LED_BRIGHTNESS_MAX;
		}
		else if (status.state == IMAGE_STATE_RECEIVING || status.state == IMAGE_STATE_QUEUED ||
				 status.state == IMAGE_STATE_REFRESHING) // 热点关闭时收图或刷屏使用呼吸灯
		{
			const uint8_t min_brightness = 5; // 呼吸最低占空比约 2%
			const TickType_t half = pdMS_TO_TICKS(400); // 渐亮或渐暗各 400 ms

			if (breathing == false)
			{
				phase_start = now;
				breathing = true;
			}
			const TickType_t elapsed = now - phase_start;
			TickType_t phase = elapsed % (2 * half);
			if (phase > half)
			{
				phase = 2 * half - phase;
			}
			brightness = min_brightness + (LED_BRIGHTNESS_MAX - min_brightness) * phase / half;
		}
		else
		{
			breathing = false;
			if (device_fault == true) // 故障时常亮
			{
				brightness = LED_BRIGHTNESS_MAX;
			}
		}
		LED_Set_Brightness(brightness);
		vTaskDelay(pdMS_TO_TICKS(20)); // 每 20 ms 更新一次灯效
	}
}
