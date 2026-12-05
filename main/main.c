#include "mysys.h"

/**
 * @brief 启动震动开关测试，或初始化硬件并创建各应用任务。
 */
void app_main(void)
{
#if KEY_TEST_MODE
	xTaskCreate(KEY_Test_Task, "KEY_Test_Task", 3072, NULL, 2, NULL); // 保持运行以观察下降沿日志
#else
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
	if (POWER_Is_Management_Boot() == true) // 只有热点管理期间需要网页电量
	{
		ADC_Init();
		xTaskCreate(Sensor_Task, "Sensor_Task", 2048, NULL, 1, NULL);
	}
	xTaskCreate(POWER_Task, "POWER_Task", 4096, NULL, 1, NULL); // 电池热点管理与休眠
#else
	WIFI_AP_Init();
#endif
#endif
}
