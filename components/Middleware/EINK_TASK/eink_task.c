#include "eink_task.h"

/**
 * @brief 启动时处理首次引导，随后等待整帧保存通知并调用 BSP 刷新屏幕。
 *
 * @param[in] arg 任务参数，当前不使用。
 */
void EINK_Task(void *arg)
{
	IMAGE_Show_Startup();

	while (1)
	{
		/* 通知只表示已有一张保存完整的图片，不传递接收缓冲区指针。 */
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
		IMAGE_Show();
	}
}
