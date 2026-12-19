#include "key.h"

static QueueHandle_t shake_queue; // C06 双边沿时间戳队列

typedef struct
{
	int64_t first_us; // 首次跳变时间，单位微秒
	int64_t last_us; // 最近一次跳变时间，单位微秒
	uint64_t edges; // 已捕获的双边沿数
} key_shake_group_t;

static key_shake_group_t shake_group; // 正在收集的振动

static void KEY_Configure_Input(gpio_int_type_t interrupt_type);

/**
 * @brief 将 C06 双边沿时间送入振动队列。
 */
static void KEY_C06_Edge_callback(void *arg)
{
	QueueHandle_t queue = arg; // 当前接收振动的队列
	int64_t edge_us = esp_timer_get_time(); // 本次跳变时间，单位微秒
	BaseType_t task_woken = pdFALSE; // 是否唤醒了接收任务

	xQueueSendFromISR(queue, &edge_us, &task_woken); // 队列满时丢弃本次跳变
	if (task_woken == pdTRUE) // 接收任务已就绪
	{
		portYIELD_FROM_ISR();
	}
}

/**
 * @brief 配置 C06 上拉输入及双边沿中断。
 */
void KEY_Init(void)
{
	shake_queue = xQueueCreate(512, sizeof(int64_t)); // 暂存双边沿的微秒时间戳
	shake_group = (key_shake_group_t){0};
	KEY_Configure_Input(GPIO_INTR_ANYEDGE);
	gpio_install_isr_service(0);
	gpio_isr_handler_add(KEY_GPIO, KEY_C06_Edge_callback, shake_queue);
}

/**
 * @brief 按持续时间和平均跳变密度判定一组摇晃。
 */
static bool KEY_Is_Shake(uint64_t span_us, uint64_t edges)
{
	return span_us >= 900000 && edges * 1000000 >= span_us * 1250; // 最少 900 ms，平均至少 1250 沿/秒
}

/**
 * @brief 记录双边沿并在静默后判定摇晃。
 *
 * @param[in] timeout 等待首沿的系统节拍数。
 * @return 静止、正在收集振动或已确认摇晃。
 */
key_shake_state_t KEY_Wait_Shake(TickType_t timeout)
{
	TickType_t start_tick = xTaskGetTickCount(); // 本次等待的起点
	TickType_t remaining = timeout; // 本次调用剩余等待节拍
	TickType_t elapsed; // 已等待的节拍数
	TickType_t wait_ticks; // 取样与结束本组所允许等待的节拍
	int64_t edge_us; // 本次跳变时刻，单位微秒
	int64_t sample_us; // 事件时刻或当前时间，单位微秒
	BaseType_t received; // 是否收到跳变
	bool detected; // 是否结束一组有效摇晃

	while (remaining > 0)
	{
		wait_ticks = remaining;
		if (shake_group.edges != 0 && wait_ticks > pdMS_TO_TICKS(KEY_C06_GROUP_GAP_MS))
		{
			wait_ticks = pdMS_TO_TICKS(KEY_C06_GROUP_GAP_MS); // 静默后尽快判定当前组
		}
		received = xQueueReceive(shake_queue, &edge_us, wait_ticks);
		if (received == pdTRUE)
		{
			sample_us = edge_us;
		}
		else
		{
			sample_us = esp_timer_get_time();
		}
		detected = false;
		if (shake_group.edges != 0 && sample_us - shake_group.last_us >= KEY_C06_GROUP_GAP_MS * 1000LL)
		{
			detected = KEY_Is_Shake((uint64_t)(shake_group.last_us - shake_group.first_us), shake_group.edges);
			shake_group.edges = 0;
		}
		if (received == pdTRUE)
		{
			if (shake_group.edges == 0)
			{
				shake_group.first_us = edge_us;
			}
			shake_group.last_us = edge_us;
			shake_group.edges++;
		}
		if (detected == true)
		{
			return KEY_SHAKE_DETECTED;
		}
		if (received == pdFALSE && shake_group.edges == 0) // 首沿未到，或本组短促振动已结束
		{
			return KEY_SHAKE_IDLE;
		}
		elapsed = xTaskGetTickCount() - start_tick;
		if (elapsed >= timeout)
		{
			break;
		}
		remaining = timeout - elapsed;
	}
	if (shake_group.edges == 0)
	{
		return KEY_SHAKE_IDLE;
	}
	return KEY_SHAKE_COLLECTING;
}

/**
 * @brief 关闭双边沿中断并释放振动队列。
 */
void KEY_Stop(void)
{
	gpio_isr_handler_remove(KEY_GPIO);
	vQueueDelete(shake_queue);
}

/**
 * @brief 以 GPIO5 当前电平的反向电平作为深睡唤醒条件。
 */
void KEY_Enable_Deep_Sleep_Wakeup(void)
{
	int idle_level; // 开关入睡前的电平

	KEY_Configure_Input(GPIO_INTR_DISABLE);
	idle_level = gpio_get_level(KEY_GPIO);
	if (idle_level == 0)
	{
		esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(1ULL << KEY_GPIO, ESP_GPIO_WAKEUP_GPIO_HIGH);
	}
	else
	{
		esp_sleep_enable_gpio_wakeup_on_hp_periph_powerdown(1ULL << KEY_GPIO, ESP_GPIO_WAKEUP_GPIO_LOW);
	}
	ESP_LOGI("KEY", "GPIO%d 入睡电平=%d，唤醒电平=%d", KEY_GPIO, idle_level, 1 - idle_level);
}

/**
 * @brief 将 GPIO5 切到普通输入并开启上拉。
 *
 * @param[in] interrupt_type 运行时用双边沿，入睡前关闭运行时中断。
 */
static void KEY_Configure_Input(gpio_int_type_t interrupt_type)
{
	gpio_config_t config = {
		.pin_bit_mask = 1ULL << KEY_GPIO, // C06 振动开关引脚
		.mode = GPIO_MODE_INPUT, // 输入模式
		.pull_up_en = GPIO_PULLUP_ENABLE, // 开关断开时保持高电平
		.pull_down_en = GPIO_PULLDOWN_DISABLE, // 关闭下拉
		.intr_type = interrupt_type, // 按阶段选择运行时中断
	};

	gpio_config(&config);
}
