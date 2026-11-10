#ifndef BSP_IMAGE_H
#define BSP_IMAGE_H

#include "eink.h"
#include "esp_partition.h"

#define IMAGE_DATA_OFFSET 0x1000
#define IMAGE_HEADER_MAGIC 0x4B4E4945
#define IMAGE_RECEIVE_BYTES (16 * 1024)
#define IMAGE_ERASE_BYTES ((IMAGE_DATA_OFFSET + EINK_FRAME_BYTES + 4095U) & ~4095U)

typedef enum
{
	IMAGE_STATE_IDLE,
	IMAGE_STATE_RECEIVING,
	IMAGE_STATE_QUEUED,
	IMAGE_STATE_REFRESHING,
	IMAGE_STATE_DONE,
	IMAGE_STATE_ERROR,
} image_state_t;

typedef struct
{
	image_state_t state;
	size_t received_bytes;
	bool stored;
	const char *error;
	const char *error_stage;
} image_status_t;

/* main 创建显示任务时保存句柄，BSP 在整帧保存成功后发送任务通知。 */
extern TaskHandle_t image_task_handle;

void IMAGE_Init(void);
void IMAGE_Show_Startup(void);
void IMAGE_Get_Status(image_status_t *status);
void IMAGE_Show(void);

/* 以下分块接口由 BSP 的 HTTP 接收入口调用，不交给 Middleware 判断 SDK 错误。 */
esp_err_t IMAGE_Begin_Upload(void);
esp_err_t IMAGE_Write_Chunk(const uint8_t *data, size_t length);
esp_err_t IMAGE_Finish_Upload(void);
void IMAGE_Cancel_Upload(esp_err_t error, const char *stage);

#endif /* BSP_IMAGE_H */
