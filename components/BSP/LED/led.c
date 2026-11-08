#include "led.h"

/**
 * @brief 初始化板载 LED，默认熄灭。
 */
void LED_Init(void)
{
	/* 板载 LED 低电平点亮，先预置高电平再启用输出，避免初始化闪亮。 */
	gpio_set_level(LED_GPIO, 1);

	/* LED 输出引脚配置。 */
	gpio_config_t led_config = {
		.pin_bit_mask = (1ULL << LED_GPIO), // 选择板载 LED 引脚
		.mode = GPIO_MODE_OUTPUT, // 推挽输出
		.pull_up_en = GPIO_PULLUP_DISABLE, // 关闭内部上拉
		.pull_down_en = GPIO_PULLDOWN_DISABLE, // 关闭内部下拉
		.intr_type = GPIO_INTR_DISABLE, // 不使用中断
	};
	gpio_config(&led_config);
}

/**
 * @brief 设置板载 LED 的亮灭状态。
 *
 * @param[in] state true 点亮，false 熄灭。
 */
void LED_State(bool state)
{
	if (state == true)
	{
		gpio_set_level(LED_GPIO, 0);
	}
	else
	{
		gpio_set_level(LED_GPIO, 1);
	}
}


