#include "eink_task.h"

/**
 * @brief 等待整帧保存通知，再调用 BSP 刷新屏幕，上电默认等待。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
void EINK_Task(void *arg)
{
	while (1)
	{
		/* 通知只表示已有一张保存完整的图片，不传递接收缓冲区指针。 */
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		IMAGE_Show();
	}
}
