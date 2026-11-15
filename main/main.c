#include "mysys.h"

/**
 * @brief 初始化硬件与 Wi-Fi 热点，并创建 LED 和墨水屏任务。
 */
void app_main(void)
{
	nvs_init();
	LED_Init();
	EINK_Init();
	IMAGE_Init();

	/* 任务创建 */
	xTaskCreate(LED_Task, "LED_Task", 2048, NULL, 6, NULL);					// 高于 HTTP 收图和 SPI 写屏，及时更新亮度
	xTaskCreate(EINK_Task, "EINK_Task", 4096, NULL, 2, &image_task_handle); // 等待完整图片后刷新
	WIFI_AP_Init();
}
