#include "bsp_image.h"

static const char *TAG = "IMAGE";
static const esp_partition_t *image_partition;

/* 原生四位像素位于固件只读 Flash，不占用整帧 RAM。 */
extern const uint8_t welcome_raw_start[] asm("_binary_welcome_raw_start");

/* HTTP 服务是唯一上传者；QUEUED/REFRESHING 期间由 EINK_Task 独占图片。 */
static volatile image_state_t image_state = IMAGE_STATE_IDLE;
static size_t image_received_bytes;
static bool image_stored;
static const char *image_error = "";
static const char *image_error_stage = "";

TaskHandle_t image_task_handle;

typedef struct
{
	uint32_t magic;
	uint32_t length;
} image_header_t;

/**
 * @brief 定位图片分区，记录开机屏幕故障，屏幕就绪后按保存标记安排首次引导。
 */
void IMAGE_Init(void)
{
	image_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
											   ESP_PARTITION_SUBTYPE_DATA_UNDEFINED, "image");
	if (image_partition == NULL)
	{
		IMAGE_Cancel_Upload(ESP_ERR_NOT_FOUND, "init");
		return;
	}

	image_header_t header;
	esp_err_t ret = esp_partition_read(image_partition, 0, &header, sizeof(header));
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "init");
		return;
	}
	if (header.magic == IMAGE_HEADER_MAGIC && header.length == EINK_FRAME_BYTES)
	{
		image_stored = true;
	}

	ret = EINK_Get_Last_Error();
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "screen");
		return;
	}
	if (image_stored == true)
	{
		ESP_LOGI(TAG, "已有完整图片，上电保留原画面");
	}
	else
	{
		/* 在启动热点前预约显示，首次引导完成前不接受上传。 */
		image_state = IMAGE_STATE_QUEUED;
		ESP_LOGI(TAG, "图片分区为空，准备显示首次引导图");
	}
}

/**
 * @brief 在显示任务启动时处理首次引导，完成刷新后才写入图片保存标记。
 *
 * @note 已有完整图片时直接返回；刷新失败时下次上电仍可重试引导。
 */
void IMAGE_Show_Startup(void)
{
	if (image_state != IMAGE_STATE_QUEUED || image_stored == true)
	{
		return;
	}

	/**保存首次引导像素**/
	image_state = IMAGE_STATE_REFRESHING;
	esp_err_t ret = esp_partition_erase_range(image_partition, 0, IMAGE_ERASE_BYTES);
	if (ret == ESP_OK)
	{
		ret = esp_partition_write(image_partition, IMAGE_DATA_OFFSET, welcome_raw_start,
								  EINK_FRAME_BYTES);
	}
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return;
	}

	/**刷新并确认首次引导**/
	bool refreshed = EINK_Show_Image(welcome_raw_start, EINK_FRAME_BYTES);
	EINK_Deep_Sleep();
	if (refreshed == false)
	{
		IMAGE_Cancel_Upload(EINK_Get_Last_Error(), "refresh");
		return;
	}
	const image_header_t header = {
		.magic = IMAGE_HEADER_MAGIC,
		.length = EINK_FRAME_BYTES,
	};
	ret = esp_partition_write(image_partition, 0, &header, sizeof(header));
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return;
	}
	image_stored = true;
	image_state = IMAGE_STATE_DONE;
	ESP_LOGI(TAG, "首次引导图已显示并保存，后续上电保留画面");
}

/**
 * @brief 读取当前上传或显示阶段，供 HTTP 返回设备状态。
 *
 * @param[out] status 调用者提供的状态结构体。
 */
void IMAGE_Get_Status(image_status_t *status)
{
	status->state = image_state;
	status->received_bytes = image_received_bytes;
	status->stored = image_stored;
	status->error = image_error;
	status->error_stage = image_error_stage;
}

/**
 * @brief 接受一次新上传并擦除图片占用的扇区，刷新期间保持原分区不变。
 *
 * @return ESP_OK 表示可以写入，ESP_ERR_INVALID_STATE 表示设备正忙。
 */
esp_err_t IMAGE_Begin_Upload(void)
{
	if (image_state == IMAGE_STATE_RECEIVING || image_state == IMAGE_STATE_QUEUED ||
		image_state == IMAGE_STATE_REFRESHING)
	{
		return ESP_ERR_INVALID_STATE;
	}
	if (image_partition == NULL || image_task_handle == NULL)
	{
		IMAGE_Cancel_Upload(ESP_ERR_NOT_FOUND, "init");
		return ESP_ERR_NOT_FOUND;
	}

	image_state = IMAGE_STATE_RECEIVING;
	image_received_bytes = 0;
	image_stored = false;
	image_error = "";
	image_error_stage = "";
	/* 先擦除保存标记；未完整接收时不会留下有效图片标记。 */
	esp_err_t ret = esp_partition_erase_range(image_partition, 0, IMAGE_ERASE_BYTES);
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
	}
	return ret;
}

/**
 * @brief 在 BSP 接收边界检查原生色码并追加写入一块像素。
 *
 * @param[in] data HTTP 接收缓冲区，同步写入结束后可以复用。
 * @param[in] length 本块接收到的字节数。
 * @return 色码检查或 Flash 写入结果。
 */
esp_err_t IMAGE_Write_Chunk(const uint8_t *data, size_t length)
{
	static const bool valid_color[16] = {
		[0x0] = true,
		[0x1] = true,
		[0x2] = true,
		[0x3] = true,
		[0x5] = true,
		[0x6] = true,
	};
	for (size_t i = 0; i < length; i++)
	{
		if (valid_color[data[i] >> 4] == false || valid_color[data[i] & 0x0F] == false)
		{
			IMAGE_Cancel_Upload(ESP_ERR_INVALID_ARG, "receive");
			return ESP_ERR_INVALID_ARG;
		}
	}

	esp_err_t ret = esp_partition_write(image_partition, IMAGE_DATA_OFFSET + image_received_bytes,
										data, length);
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return ret;
	}
	image_received_bytes += length;
	return ESP_OK;
}

/**
 * @brief 整帧接收结束后写保存标记，再通知显示任务。
 *
 * @return 图片标记的 Flash 写入结果。
 */
esp_err_t IMAGE_Finish_Upload(void)
{
	const image_header_t header = {
		.magic = IMAGE_HEADER_MAGIC,
		.length = EINK_FRAME_BYTES,
	};
	esp_err_t ret = esp_partition_write(image_partition, 0, &header, sizeof(header));
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return ret;
	}

	image_stored = true;
	image_state = IMAGE_STATE_QUEUED;
	xTaskNotifyGive(image_task_handle);
	ESP_LOGI(TAG, "图片已保存：%u 字节", (unsigned)image_received_bytes);
	return ESP_OK;
}

/**
 * @brief 记录图片接收、存储或刷屏错误，供网页查询。
 *
 * @param[in] error 底层图片操作返回的错误码。
 * @param[in] stage 失败阶段，供网页区分接收、存储和刷屏错误。
 */
void IMAGE_Cancel_Upload(esp_err_t error, const char *stage)
{
	image_error = esp_err_to_name(error);
	image_error_stage = stage;
	image_state = IMAGE_STATE_ERROR;
	ESP_LOGE(TAG, "图片 %s 阶段失败：%s", stage, image_error);
}

/**
 * @brief 在显示任务中读取已保存的图片，刷新后休眠并释放映射。
 *
 * @note 映射数据只在同步写屏期间使用，任务结束本轮操作前不接受新上传。
 */
void IMAGE_Show(void)
{
	image_state = IMAGE_STATE_REFRESHING;
	const void *pixels;
	esp_partition_mmap_handle_t mapping;
	esp_err_t ret = esp_partition_mmap(image_partition, IMAGE_DATA_OFFSET, EINK_FRAME_BYTES,
									   ESP_PARTITION_MMAP_DATA, &pixels, &mapping);
	if (ret != ESP_OK)
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return;
	}

	bool refreshed = EINK_Show_Image(pixels, EINK_FRAME_BYTES);
	EINK_Deep_Sleep();
	esp_partition_munmap(mapping);
	if (refreshed == false)
	{
		IMAGE_Cancel_Upload(EINK_Get_Last_Error(), "refresh");
		return;
	}

	image_error = "";
	image_error_stage = "";
	image_state = IMAGE_STATE_DONE;
	ESP_LOGI(TAG, "已保存图片刷新完成");
}
