#include "key.h"

static int64_t last_edge_us = -KEY_TEST_QUIET_US;		// 上一个下降沿时间，单位微秒，仅在中断里更新

/**
 * @brief 将静默后的第一个下降沿作为一次敲击。
 */
static void KEY_Falling_Edge_callback(void *arg)
{
	QueueHandle_t tap_queue = arg;			  // 保存敲击事件的队列
	const uint8_t tap = 1;					  // 一次有效敲击
	int64_t now_us = esp_timer_get_time();	  // 当前下降沿时间，单位微秒
	int64_t quiet_us = now_us - last_edge_us; // 相邻下降沿的间隔，单位微秒
	BaseType_t task_woken = pdFALSE;		  // 是否需要切换到测试任务

	last_edge_us = now_us;
	if (quiet_us < KEY_TEST_QUIET_US) // 仍是同一次敲击产生的跳变
	{
		return;
	}
	xQueueSendFromISR(tap_queue, &tap, &task_woken);
	if (task_woken == pdTRUE) // 测试任务已就绪，立即切换
	{
		portYIELD_FROM_ISR();
	}
}

/**
 * @brief 配置震动开关及其下降沿中断。
 *
 * @param[in] tap_queue 接收敲击事件的队列。
 */
static void KEY_Init(QueueHandle_t tap_queue)
{
	/* 开关断开时由内部上拉保持高电平。 */
	gpio_config_t config = {
		.pin_bit_mask = 1ULL << KEY_GPIO,	   // 震动开关引脚
		.mode = GPIO_MODE_INPUT,			   // 输入模式
		.pull_up_en = GPIO_PULLUP_ENABLE,	   // 内部上拉
		.pull_down_en = GPIO_PULLDOWN_DISABLE, // 关闭下拉
		.intr_type = GPIO_INTR_NEGEDGE,		   // 导通时产生下降沿
	};

	gpio_config(&config);
	gpio_install_isr_service(0);
	gpio_isr_handler_add(KEY_GPIO, KEY_Falling_Edge_callback, tap_queue);
}

/**
 * @brief 等待敲击事件，每次敲击打印一行。
 */
void KEY_Test_Task(void *arg)
{
	QueueHandle_t tap_queue = xQueueCreate(32, sizeof(uint8_t)); // 最多暂存 32 次敲击
	uint8_t tap;			// 从队列收到的一次敲击
	uint32_t tap_count = 0; // 开机以来的有效敲击次数

	KEY_Init(tap_queue);
	while (1)
	{
		xQueueReceive(tap_queue, &tap, portMAX_DELAY); // 等待一个敲击事件
		tap_count += tap;
		ESP_LOGI("KEY", "敲击 #%" PRIu32, tap_count);
	}
}
