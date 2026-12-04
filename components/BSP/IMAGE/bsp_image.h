#ifndef BSP_IMAGE_H
#define BSP_IMAGE_H

#include "eink.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "nvs.h"

#define IMAGE_DATA_OFFSET 0x1000
#define IMAGE_HEADER_MAGIC 0x4B4E4945
#define IMAGE_RECEIVE_BYTES (16 * 1024)
#define IMAGE_ERASE_BYTES ((IMAGE_DATA_OFFSET + EINK_FRAME_BYTES + 4095U) & ~4095U)
#define IMAGE_ALBUM_SLOTS 10
#define IMAGE_ALBUM_NAME_BYTES 193
#define IMAGE_ALBUM_METADATA_VERSION 1

typedef struct
{
	uint8_t portrait;
	char name[IMAGE_ALBUM_NAME_BYTES]; // 文件名的 URI 编码
} image_photo_info_t;

typedef struct
{
	uint8_t slots[IMAGE_ALBUM_SLOTS]; // 物理块编号从 1 开始，0 表示空槽
	uint8_t shown; // 最近成功显示的逻辑槽号，从 1 开始，0 表示未记录
	uint32_t revisions[IMAGE_ALBUM_SLOTS]; // 每次成功替换后递增，空槽为 0
} image_album_directory_t;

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
	unsigned refresh_ms;
	bool stored;
	const char *error;
	const char *error_stage;
} image_status_t;

/* main 创建显示任务时保存句柄，BSP 接受刷屏请求后发送任务通知。 */
extern TaskHandle_t image_task_handle;

void IMAGE_Init(bool use_album);
bool IMAGE_Album_Enabled(void);
bool IMAGE_Is_Busy(void);
bool IMAGE_Album_Has_Next(void);
void IMAGE_Show_Next(bool random);
void IMAGE_Show_Startup(void);
void IMAGE_Get_Status(image_status_t *status);
void IMAGE_Show(void);

/* HTTP 使用从 0 开始的内部槽位，USB 只使用槽位 0。 */
esp_err_t IMAGE_Begin_Upload(uint8_t slot, uint32_t revision);
esp_err_t IMAGE_Write_Chunk(const uint8_t *data, size_t length);
esp_err_t IMAGE_Finish_Upload(bool refresh, const image_photo_info_t *photo);
void IMAGE_Cancel_Upload(esp_err_t error, const char *stage);
esp_err_t IMAGE_Request_Show(uint8_t slot, uint32_t revision);
bool IMAGE_Get_Album_Shown(uint8_t *shown);
esp_err_t IMAGE_Get_Album_Photo(uint8_t slot, image_photo_info_t *photo, uint32_t *revision);
esp_err_t IMAGE_Map_Album_Photo(uint8_t slot, uint32_t revision, const void **pixels,
							  esp_partition_mmap_handle_t *mapping);

#endif /* BSP_IMAGE_H */
