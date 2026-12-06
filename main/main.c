#include "mysys.h"

/**
 * @brief 初始化硬件并创建应用任务。
 */
void app_main(void)
{
#if Eink_Version == Power_BAT
	static power_boot_action_t boot_action; // 传给电源任务，主函数结束后继续有效

	boot_action = POWER_Get_Boot_Action();
#endif

	nvs_init();
	LED_Init();
	EINK_Init();
#if Eink_Version == Power_BAT
	IMAGE_Init(true);
#else
	IMAGE_Init(false);
#endif

	/* 任务创建 */
	xTaskCreate(LED_Task, "LED_Task", 2048, NULL, 6, NULL);					// 高于 HTTP 收图和 SPI 写屏，及时更新亮度
	xTaskCreate(EINK_Task, "EINK_Task", 4096, NULL, 2, &image_task_handle); // 等待完整图片后刷新
#if Eink_Version == Power_BAT
	if (boot_action == POWER_BOOT_HOTSPOT || boot_action == POWER_BOOT_NEXT_IMAGE) // 刷屏过程中也可能开启热点，需要网页电量
	{
		ADC_Init();
		xTaskCreate(Sensor_Task, "Sensor_Task", 2048, NULL, 1, NULL);
	}
	xTaskCreate(POWER_Task, "POWER_Task", 4096, &boot_action, 1, NULL); // 电池热点管理与休眠
#else
	WIFI_AP_Init();
#endif
}
