#include "mysys.h"

/**
 * @brief 初始化硬件和 Wi-Fi 热点，并创建各应用任务。
 */
void app_main(void)
{
	nvs_init();
	LED_Init();
	EINK_Init();
#if Eink_Version == Power_BAT
	IMAGE_Init(true);
	ADC_Init();
#else
	IMAGE_Init(false);
#endif

	/* 任务创建 */
	xTaskCreate(LED_Task, "LED_Task", 2048, NULL, 6, NULL);					// 高于 HTTP 收图和 SPI 写屏，及时更新亮度
	xTaskCreate(EINK_Task, "EINK_Task", 4096, NULL, 2, &image_task_handle); // 等待完整图片后刷新
#if Eink_Version == Power_BAT
	xTaskCreate(Sensor_Task, "Sensor_Task", 2048, NULL, 1, NULL); // 电池采集任务，栈 2048 字节，优先级低于刷屏
#endif
	WIFI_AP_Init();
}
