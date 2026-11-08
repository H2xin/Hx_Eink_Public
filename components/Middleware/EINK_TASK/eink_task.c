#include "eink_task.h"

/* CMake 嵌入到只读 Flash 的图像，在整个显示任务期间始终有效。 */
extern const uint8_t eink_color_chart_start[] asm("_binary_color_test_landscape_raw_start");
extern const uint8_t eink_color_chart_end[] asm("_binary_color_test_landscape_raw_end");
extern const uint8_t eink_kame_house_start[] asm("_binary_kame_house_landscape_raw_start");
extern const uint8_t eink_kame_house_end[] asm("_binary_kame_house_landscape_raw_end");

/**
 * @brief 显示一次横屏龟仙屋图片，让屏幕休眠后结束任务。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
void EINK_Task(void *arg)
{
	size_t image_size = eink_kame_house_end - eink_kame_house_start;
	EINK_Show_Image(eink_kame_house_start, image_size);
	EINK_Deep_Sleep();
	vTaskDelete(NULL);
}
