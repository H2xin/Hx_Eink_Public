#include "mysys.h"

static void LED_Task(void *arg);

/**
 * @brief 初始化硬件并创建 LED 和墨水屏任务。
 */
void app_main(void)
{
	LED_Init();
	EINK_Init();

	/* 任务栈大小的单位为字节，应用任务统一在主程序中创建。 */
	xTaskCreate(LED_Task, "LED_Task", 2048, NULL, 1, NULL); // 保留每秒 LED 闪烁
	xTaskCreate(EINK_Task, "EINK_Task", 4096, NULL, 2, NULL); // 上电显示一次图片并让屏幕休眠
}

/**
 * @brief 每秒切换板载 LED，并保留原有计数打印。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
static void LED_Task(void *arg)
{
	uint16_t count = 0;

	while (1)
	{
		count++;
		count %= 2;
		if (count == 1)
		{
			LED_State(true);
		}
		else
		{
			LED_State(false);
		}
		//printf("C:%d\r\n", count);
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}
