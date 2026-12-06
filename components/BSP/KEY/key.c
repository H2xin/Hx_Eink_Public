#include "key.h"

static QueueHandle_t tap_queue; // 敲击事件队列
static int64_t last_edge_us = -1; // 上一个下降沿时间，单位微秒

static void KEY_Configure_Input(gpio_int_type_t interrupt_type);

/**
 * @brief 将静默后的第一个下降沿作为一次敲击。
 */
static void KEY_Falling_Edge_callback(void *arg)
{
	QueueHandle_t queue = arg; // 敲击事件队列
	int64_t now_us = esp_timer_get_time();	  // 当前下降沿时间，单位微秒
	int64_t previous_edge_us = last_edge_us; // 上一个下降沿时间，单位微秒
	BaseType_t task_woken = pdFALSE;		  // 是否需要切换到接收任务

	last_edge_us = now_us;
	if (previous_edge_us >= 0 && now_us - previous_edge_us < 80000) // 相邻下降沿间隔不足 80 ms，仍属同一次敲击
	{
		return;
	}
	xQueueSendFromISR(queue, &now_us, &task_woken);
	if (task_woken == pdTRUE) // 接收任务已就绪，立即切换
	{
		portYIELD_FROM_ISR();
	}
}

/**
 * @brief 配置震动开关及其下降沿中断。
 */
void KEY_Init(void)
{
	tap_queue = xQueueCreate(32, sizeof(int64_t)); // 暂存最多 32 次敲击的微秒时间戳
	KEY_Configure_Input(GPIO_INTR_NEGEDGE);
	gpio_install_isr_service(0);
	gpio_isr_handler_add(KEY_GPIO, KEY_Falling_Edge_callback, tap_queue);
}

/**
 * @brief 读取一次敲击的中断时间戳。
 *
 * @param[in] timeout 等待敲击的系统节拍数。
 * @return 时间戳单位为微秒，等待超时返回 -1。
 */
int64_t KEY_Wait_Tap(TickType_t timeout)
{
	int64_t tap_us; // 队列内敲击的时间戳，单位微秒

	if (xQueueReceive(tap_queue, &tap_us, timeout) == pdTRUE) // 收到一条有效敲击
	{
		return tap_us;
	}
	return -1;
}

/**
 * @brief 结束本轮敲击接收，关闭中断并释放队列。
 */
void KEY_Stop(void)
{
	gpio_isr_handler_remove(KEY_GPIO);
	vQueueDelete(tap_queue);
}

/**
 * @brief 等敲击开关释放，启用 GPIO5 低电平深睡唤醒。
 */
void KEY_Enable_Deep_Sleep_Wakeup(void)
{
	KEY_Configure_Input(GPIO_INTR_DISABLE);
	if (gpio_get_level(KEY_GPIO) == 0) // 开关仍导通时先等待释放
	{
		ESP_LOGI("KEY", "GPIO%d 为低电平，等待敲击开关释放", KEY_GPIO);
		do
		{
			vTaskDelay(pdMS_TO_TICKS(20)); // 每 20 ms 检查一次
		} while (gpio_get_level(KEY_GPIO) == 0);
	}
	esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(1ULL << KEY_GPIO, ESP_GPIO_WAKEUP_GPIO_LOW); // GPIO5 低电平唤醒
}

/**
 * @brief 将 GPIO5 切到普通输入并开启上拉。
 *
 * @param[in] interrupt_type 运行时用下降沿，入睡前关闭运行时中断。
 */
static void KEY_Configure_Input(gpio_int_type_t interrupt_type)
{
	gpio_config_t config = {
		.pin_bit_mask = 1ULL << KEY_GPIO, // 敲击开关引脚
		.mode = GPIO_MODE_INPUT, // 输入模式
		.pull_up_en = GPIO_PULLUP_ENABLE, // 开关断开时保持高电平
		.pull_down_en = GPIO_PULLDOWN_DISABLE, // 关闭下拉
		.intr_type = interrupt_type, // 按阶段选择运行时中断
	};

	gpio_config(&config);
}
