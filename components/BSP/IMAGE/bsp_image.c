#include "bsp_image.h"

static const char *TAG = "IMAGE";
static const esp_partition_t *image_partition; // 当前供电版本的照片存储分区
static const esp_partition_t *startup_partition; // 首次引导与 USB 单图分区
static bool image_album_enabled;
static nvs_handle_t album_nvs;
static image_album_directory_t album_directory; // 相册目录，槽位和显示记录一起提交

/* 原生四位像素位于固件只读 Flash，不占用整帧 RAM。 */
extern const uint8_t welcome_raw_start[] asm("_binary_welcome_raw_start");

/* HTTP 服务是唯一上传者；QUEUED/REFRESHING 期间由 EINK_Task 独占图片。 */
static volatile image_state_t image_state = IMAGE_STATE_IDLE;
static size_t image_received_bytes;
static unsigned image_refresh_ms; // 显示任务在本次刷屏成功后发布，单位毫秒。
static bool image_stored;
static const char *image_error = "";
static const char *image_error_stage = "";
static uint8_t image_slot; // 本次上传或已预约刷屏的逻辑槽
static size_t image_block_offset; // 当前上传或刷屏的物理块起始偏移，单位字节

static esp_err_t IMAGE_Load_Album(void);
static esp_err_t IMAGE_Save_Album_Slot(void);
static esp_err_t IMAGE_Write_Album_Directory(const image_album_directory_t *directory);
static esp_err_t IMAGE_Get_Album_Offset(uint8_t slot, uint32_t revision, size_t *offset);

TaskHandle_t image_task_handle;

typedef struct
{
	uint32_t magic;
	uint32_t length;
} image_header_t;

typedef struct
{
	image_header_t frame;
	uint8_t metadata_version;
	image_photo_info_t photo;
} image_album_header_t;

/**
 * @brief 定位照片分区并恢复保存状态，首次使用时预约显示引导图。
 *
 * @param[in] use_album 电池版使用相册，USB 版使用单图分区。
 */
void IMAGE_Init(bool use_album)
{
	image_header_t header; // 单图分区的保存标记
	esp_err_t ret; // Flash 或显示初始化结果

	image_album_enabled = use_album;
	startup_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
											   ESP_PARTITION_SUBTYPE_DATA_UNDEFINED, "image");
	if (startup_partition == NULL) // 分区表中没有单图和引导分区
	{
		IMAGE_Cancel_Upload(ESP_ERR_NOT_FOUND, "init");
		return;
	}
	if (image_album_enabled == true) // 电池版需读回相册槽位映射
	{
		ret = IMAGE_Load_Album();
		if (ret != ESP_OK) // 相册分区或目录无法读取
		{
			IMAGE_Cancel_Upload(ret, "init");
			return;
		}
	}
	else // USB 版在单图分区保存照片
	{
		image_partition = startup_partition;
	}

	if (image_stored == false) // 相册为空时，根据单图分区的标记决定是否显示引导
	{
		ret = esp_partition_read(startup_partition, 0, &header, sizeof(header));
		if (ret != ESP_OK) // 单图保存标记读取失败
		{
			IMAGE_Cancel_Upload(ret, "init");
			return;
		}
		if (header.magic == IMAGE_HEADER_MAGIC && header.length == EINK_FRAME_BYTES) // 已保存图片或引导图
		{
			image_stored = true;
		}
	}

	ret = EINK_Get_Last_Error();
	if (ret != ESP_OK) // 开机时未能检测到屏幕
	{
		IMAGE_Cancel_Upload(ret, "screen");
		return;
	}
	if (image_stored == true) // 已有图片，保留墨水屏上的画面
	{
		ESP_LOGI(TAG, "已有完整图片，上电保留原画面");
	}
	else // 首次启动，预约显示引导图
	{
		/* 在启动热点前预约显示，首次引导完成前不接受上传。 */
		image_state = IMAGE_STATE_QUEUED;
		ESP_LOGI(TAG, "图片分区为空，准备显示首次引导图");
	}
}

/**
 * @brief 返回本固件是否启用电池版相册接口。
 */
bool IMAGE_Album_Enabled(void)
{
	return image_album_enabled;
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
	esp_err_t ret = esp_partition_erase_range(startup_partition, 0, IMAGE_ERASE_BYTES);
	if (ret == ESP_OK)
	{
		ret = esp_partition_write(startup_partition, IMAGE_DATA_OFFSET, welcome_raw_start,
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
	ret = esp_partition_write(startup_partition, 0, &header, sizeof(header));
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
	status->refresh_ms = image_refresh_ms;
	status->stored = image_stored;
	status->error = image_error;
	status->error_stage = image_error_stage;
}

/**
 * @brief 为一次上传预留一个可写物理块，已保存的相册照片继续保留。
 *
 * @param[in] slot 本次上传的逻辑槽位，从 0 开始。
 * @param[in] revision 客户端读取的槽位版本，USB 版忽略。
 * @return 图片入口检查或 Flash 擦除结果。
 */
esp_err_t IMAGE_Begin_Upload(uint8_t slot, uint32_t revision)
{
	uint16_t used_blocks = 0; // 目录正在使用的物理块位图
	uint8_t block = 1; // 待写物理块编号，从 1 开始
	esp_err_t ret; // 待写物理块的擦除结果

	if (IMAGE_Is_Busy() == true) // 正在收图或显示任务占用照片
	{
		return ESP_ERR_INVALID_STATE;
	}
	if (image_partition == NULL || image_task_handle == NULL) // 未准备好图片存储或显示任务
	{
		IMAGE_Cancel_Upload(ESP_ERR_NOT_FOUND, "init");
		return ESP_ERR_NOT_FOUND;
	}
	if (slot >= IMAGE_ALBUM_SLOTS || (image_album_enabled == false && slot != 0)) // 槽号超出当前版本范围
	{
		return ESP_ERR_INVALID_ARG;
	}
	if (image_album_enabled == true && revision != album_directory.revisions[slot]) // 槽位已被更新，保留现有照片
	{
		return ESP_ERR_INVALID_VERSION;
	}

	/**预约写入位置**/
	image_state = IMAGE_STATE_RECEIVING;
	image_slot = slot;
	image_block_offset = 0;
	image_received_bytes = 0;
	image_refresh_ms = 0;
	image_stored = false;
	image_error = "";
	image_error_stage = "";
	if (image_album_enabled == true) // 相册上传只擦除目录未引用的物理块
	{
		for (uint8_t i = 0; i < IMAGE_ALBUM_SLOTS; i++)
		{
			used_blocks |= 1U << album_directory.slots[i];
		}
		while ((used_blocks & (1U << block)) != 0)
		{
			block++;
		}
		image_block_offset = (block - 1U) * IMAGE_ERASE_BYTES;
	}

	/**擦除待写块**/
	ret = esp_partition_erase_range(image_partition, image_block_offset, IMAGE_ERASE_BYTES);
	if (ret != ESP_OK) // 擦除失败，结束本次上传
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
	size_t offset = image_block_offset + IMAGE_DATA_OFFSET + image_received_bytes; // 本块像素写入地址偏移
	esp_err_t ret; // 本块 Flash 写入结果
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

	ret = esp_partition_write(image_partition, offset, data, length);
	if (ret != ESP_OK) // 无法继续写入本帧
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return ret;
	}
	image_received_bytes += length;
	return ESP_OK;
}

/**
 * @brief 整帧接收结束后写入保存标记，提交相册目录后可预约刷屏。
 *
 * @param[in] refresh 保存成功后是否通知显示任务。
 * @param[in] photo HTTP 入口准备的照片元数据。
 * @return 照片标记或相册目录的写入结果。
 */
esp_err_t IMAGE_Finish_Upload(bool refresh, const image_photo_info_t *photo)
{
	const image_album_header_t header = { // 保存标记及照片信息，整帧完成后落盘
		.frame = {.magic = IMAGE_HEADER_MAGIC, .length = EINK_FRAME_BYTES},
		.metadata_version = IMAGE_ALBUM_METADATA_VERSION,
		.photo = *photo,
	};
	size_t header_bytes = sizeof(header.frame); // USB 单图保存标记长度，单位字节
	esp_err_t ret; // 保存标记或目录的写入结果

	/**提交保存标记与相册目录**/
	if (image_album_enabled == true) // 电池版在同一帧头中写入照片信息
	{
		header_bytes = sizeof(header);
	}
	ret = esp_partition_write(image_partition, image_block_offset, &header, header_bytes);
	if (ret == ESP_OK && image_album_enabled == true) // 照片完成后再切换槽位映射
	{
		ret = IMAGE_Save_Album_Slot();
	}
	if (ret != ESP_OK) // 网页可根据状态查询保存失败原因
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return ret;
	}

	/**发布完成状态**/
	image_stored = true;
	if (refresh == true) // 兼容直接上传并刷屏
	{
		image_state = IMAGE_STATE_QUEUED;
		xTaskNotifyGive(image_task_handle);
	}
	else // 仅存入相册，直接结束上传
	{
		image_state = IMAGE_STATE_IDLE;
	}
	ESP_LOGI(TAG, "槽 %u 已保存：%u 字节", (unsigned)image_slot + 1, (unsigned)image_received_bytes);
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
 * @brief 通知显示任务刷新一个已保存的相册槽位。
 *
 * @param[in] slot 相册逻辑槽位，从 0 开始。
 * @param[in] revision 客户端选择的照片版本，0 表示直接读取当前照片。
 * @return 请求是否已排队，或设备忙、存储未就绪、槽位无图等错误。
 */
esp_err_t IMAGE_Request_Show(uint8_t slot, uint32_t revision)
{
	esp_err_t ret; // 槽位查找结果

	if (IMAGE_Is_Busy() == true) // 上传或刷屏占用照片存储
	{
		return ESP_ERR_INVALID_STATE;
	}
	if (image_task_handle == NULL) // 显示任务未就绪
	{
		return ESP_FAIL;
	}
	ret = IMAGE_Get_Album_Offset(slot, revision, &image_block_offset);
	if (ret != ESP_OK) // 相册不可用或槽位无图
	{
		return ret;
	}

	image_slot = slot;
	image_received_bytes = EINK_FRAME_BYTES;
	image_refresh_ms = 0;
	image_stored = true;
	image_error = "";
	image_error_stage = "";
	image_state = IMAGE_STATE_QUEUED;
	xTaskNotifyGive(image_task_handle);
	return ESP_OK;
}

/**
 * @brief 读取相册最近显示的照片槽号。
 *
 * @param[out] shown 最近成功显示的槽号，0 表示未记录。
 * @return 当前相册目录是否可读。
 */
bool IMAGE_Get_Album_Shown(uint8_t *shown)
{
	*shown = album_directory.shown;
	return image_album_enabled == true && image_partition != NULL;
}

/**
 * @brief 读取相册照片名称及方向。
 *
 * @param[in] slot 从 0 开始的逻辑槽位。
 * @param[out] photo 查到的照片信息。
 * @param[out] revision 照片当前的槽位版本。
 * @return 槽位查找或 Flash 读取结果。
 */
esp_err_t IMAGE_Get_Album_Photo(uint8_t slot, image_photo_info_t *photo, uint32_t *revision)
{
	size_t offset; // 照片块起始偏移，单位字节
	image_album_header_t header; // Flash 内的照片帧头及元数据
	esp_err_t ret = IMAGE_Get_Album_Offset(slot, 0, &offset); // 槽位查找结果

	if (ret != ESP_OK) // 相册不可用或槽位无图
	{
		return ret;
	}
	ret = esp_partition_read(image_partition, offset, &header, sizeof(header));
	if (ret != ESP_OK) // 帧头读取失败
	{
		return ret;
	}
	if (header.metadata_version == IMAGE_ALBUM_METADATA_VERSION) // 此帧保存过名称和方向
	{
		*photo = header.photo;
		photo->name[sizeof(photo->name) - 1] = '\0';
	}
	else // 旧相册照片沿用默认槽位名和横向预览
	{
		photo->name[0] = '\0';
		photo->portrait = 0;
	}
	*revision = album_directory.revisions[slot];
	return ESP_OK;
}

/**
 * @brief 映射指定照片的 RAW 像素，供 HTTP 同步回传。
 *
 * @param[in] slot 从 0 开始的逻辑槽位。
 * @param[in] revision 客户端选择的照片版本，0 表示直接读取当前照片。
 * @param[out] pixels 照片的原生帧地址。
 * @param[out] mapping 发送完成后需要释放的映射句柄。
 * @return 槽位查找或 Flash 映射结果。
 */
esp_err_t IMAGE_Map_Album_Photo(uint8_t slot, uint32_t revision, const void **pixels,
							  esp_partition_mmap_handle_t *mapping)
{
	size_t offset; // 照片块起始偏移，单位字节
	esp_err_t ret = IMAGE_Get_Album_Offset(slot, revision, &offset); // 槽位查找结果

	if (ret != ESP_OK) // 相册不可用或槽位无图
	{
		return ret;
	}
	return esp_partition_mmap(image_partition, offset + IMAGE_DATA_OFFSET, EINK_FRAME_BYTES,
							  ESP_PARTITION_MMAP_DATA, pixels, mapping);
}

/**
 * @brief 在显示任务中读取并计时刷新已保存的图片，随后休眠并释放映射。
 *
 * @note 映射数据只在同步写屏期间使用，任务结束本轮操作前不接受新上传。
 */
void IMAGE_Show(void)
{
	size_t offset = image_block_offset + IMAGE_DATA_OFFSET; // 原生像素地址偏移，单位字节
	const void *pixels; // 同步刷屏期间持有的 Flash 映射地址
	esp_partition_mmap_handle_t mapping; // Flash 映射句柄
	esp_err_t ret; // Flash 映射结果
	TickType_t refresh_started; // 开始刷新时的系统 tick
	bool refreshed; // 屏幕刷新结果
	unsigned refresh_ms; // 本次刷新用时，单位毫秒
	uint8_t shown = image_slot + 1U; // 本轮显示的逻辑槽号，从 1 开始

	/**映射已预约的照片**/
	image_state = IMAGE_STATE_REFRESHING;
	ret = esp_partition_mmap(image_partition, offset, EINK_FRAME_BYTES,
							 ESP_PARTITION_MMAP_DATA, &pixels, &mapping);
	if (ret != ESP_OK) // 无法读取照片像素
	{
		IMAGE_Cancel_Upload(ret, "storage");
		return;
	}

	/**刷新并释放映射**/
	refresh_started = xTaskGetTickCount();
	refreshed = EINK_Show_Image(pixels, EINK_FRAME_BYTES);
	refresh_ms = (xTaskGetTickCount() - refresh_started) * portTICK_PERIOD_MS;
	EINK_Deep_Sleep();
	esp_partition_munmap(mapping);
	if (refreshed == false) // 屏幕通信失败或 BUSY 超时
	{
		IMAGE_Cancel_Upload(EINK_Get_Last_Error(), "refresh");
		return;
	}

	if (image_album_enabled == true && album_directory.shown != shown) // 记录最近成功显示的照片
	{
		album_directory.shown = shown;
		ret = IMAGE_Write_Album_Directory(&album_directory);
		if (ret != ESP_OK) // 画面已显示，重启后的显示记录可能仍是上次保存值
		{
			ESP_LOGW(TAG, "保存显示槽号失败：%s", esp_err_to_name(ret));
		}
	}

	image_error = "";
	image_error_stage = "";
	image_refresh_ms = refresh_ms;
	ESP_LOGI(TAG, "槽 %u 刷新完成", (unsigned)image_slot + 1);
	image_state = IMAGE_STATE_DONE;
}

/**
 * @brief 判断相册中是否有不同于当前画面的照片。
 * @note 热点已关闭后调用，相册目录不会被网页同时更改。
 */
bool IMAGE_Album_Has_Next(void)
{
	if (image_partition == NULL)
	{
		return false;
	}
	for (uint8_t i = 0; i < IMAGE_ALBUM_SLOTS; i++)
	{
		if (album_directory.slots[i] != 0 && i + 1U != album_directory.shown)
		{
			return true;
		}
	}
	return false;
}

/**
 * @brief 跳过空槽和当前画面，按顺序或随机预约下一张照片。
 * @note 热点开启时，只在没有设备连接的情况下调用。
 */
void IMAGE_Show_Next(bool random)
{
	uint8_t candidates[IMAGE_ALBUM_SLOTS];
	uint8_t count = 0;

	if (image_partition == NULL)
	{
		return;
	}
	for (uint8_t i = 0; i < IMAGE_ALBUM_SLOTS; i++)
	{
		uint8_t slot = (album_directory.shown + i) % IMAGE_ALBUM_SLOTS;
		if (album_directory.slots[slot] != 0 && slot + 1U != album_directory.shown)
		{
			candidates[count++] = slot;
		}
	}
	if (count == 0) // 已显示唯一一张照片，或相册还没有照片
	{
		ESP_LOGI(TAG, "相册没有下一张可显示的照片");
		return;
	}

	uint8_t index = 0;
	if (random == true)
	{
		index = esp_random() % count;
	}
	esp_err_t ret = IMAGE_Request_Show(candidates[index], 0);
	if (ret != ESP_OK)
	{
		ESP_LOGW(TAG, "无法预约轮播图片：%s", esp_err_to_name(ret));
	}
}

/**
 * @brief 判断收图任务或显示任务是否正在占用图片。
 */
bool IMAGE_Is_Busy(void)
{
	return image_state == IMAGE_STATE_RECEIVING || image_state == IMAGE_STATE_QUEUED ||
		   image_state == IMAGE_STATE_REFRESHING;
}

/**
 * @brief 加载相册分区和 NVS 目录，检查每个引用指向独立的有效物理块。
 *
 * @return 分区检查或 NVS 读取结果。
 */
static esp_err_t IMAGE_Load_Album(void)
{
	const esp_partition_t *partition; // 待检查的相册分区
	size_t length = sizeof(album_directory); // NVS 目录长度，单位字节
	uint16_t used_blocks = 0; // 已验证的物理块位图
	uint8_t block; // 当前逻辑槽对应的物理块编号
	esp_err_t ret; // NVS 初始化或目录读取结果

	/**定位相册分区**/
	partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
										 ESP_PARTITION_SUBTYPE_DATA_UNDEFINED, "album");
	if (partition == NULL) // 电池版使用包含相册的分区表
	{
		return ESP_ERR_NOT_FOUND;
	}
	if (partition->size < (IMAGE_ALBUM_SLOTS + 1) * IMAGE_ERASE_BYTES) // 容量必须包含一个备用块
	{
		return ESP_ERR_INVALID_SIZE;
	}

	/**恢复相册目录**/
	ret = nvs_open("eink_album", NVS_READWRITE, &album_nvs);
	if (ret != ESP_OK) // 无法打开相册目录
	{
		return ret;
	}
	ret = nvs_get_blob(album_nvs, "slots", &album_directory, &length);
	if (ret == ESP_ERR_NVS_NOT_FOUND) // 首次使用，目录从空槽开始
	{
		image_partition = partition;
		return ESP_OK;
	}
	if (ret != ESP_OK || (length != sizeof(album_directory) && length != sizeof(album_directory.slots) &&
		length != sizeof(album_directory.slots) + sizeof(album_directory.shown))) // 兼容 10 字节和 11 字节的旧目录
	{
		nvs_close(album_nvs);
		if (ret == ESP_OK) // 读取成功但字段长度不匹配
		{
			ret = ESP_ERR_INVALID_SIZE;
		}
		return ret;
	}
	for (uint8_t i = 0; i < IMAGE_ALBUM_SLOTS; i++)
	{
		block = album_directory.slots[i];
		if (block == 0) // 空槽没有占用物理块
		{
			continue;
		}
		if (block > IMAGE_ALBUM_SLOTS + 1 || (used_blocks & (1U << block)) != 0) // 越界或多个槽共用物理块
		{
			nvs_close(album_nvs);
			return ESP_ERR_INVALID_RESPONSE;
		}
		used_blocks |= 1U << block;
		if (album_directory.revisions[i] == 0) // 给旧目录中的照片分配初始版本
		{
			album_directory.revisions[i] = 1;
		}
	}
	if (album_directory.shown > IMAGE_ALBUM_SLOTS ||
		(album_directory.shown > 0 && album_directory.slots[album_directory.shown - 1] == 0)) // 目录未记录有效的已显示槽
	{
		album_directory.shown = 0;
	}
	if (used_blocks != 0) // 至少有一张照片，开机保留当前画面
	{
		image_stored = true;
	}
	image_partition = partition;
	return ESP_OK;
}

/**
 * @brief 提交更新后的相册目录，成功后旧物理块才可被下一次上传复用。
 *
 * @return NVS 保存结果。
 */
static esp_err_t IMAGE_Save_Album_Slot(void)
{
	image_album_directory_t directory = album_directory; // 写入完整新帧后待提交的目录
	esp_err_t ret; // NVS 写入结果

	directory.slots[image_slot] = image_block_offset / IMAGE_ERASE_BYTES + 1U;
	directory.revisions[image_slot]++;
	if (directory.revisions[image_slot] == 0) // 0 保留给空槽
	{
		directory.revisions[image_slot] = 1;
	}
	if (directory.shown == image_slot + 1U) // 当前画面还是此槽替换前的照片
	{
		directory.shown = 0;
	}
	ret = IMAGE_Write_Album_Directory(&directory);
	if (ret != ESP_OK) // 写入失败后等待重启重新读取目录，避免复用归属未确认的块
	{
		nvs_close(album_nvs);
		image_partition = NULL;
		return ret;
	}
	album_directory = directory;
	return ESP_OK;
}

/**
 * @brief 将相册目录作为一项 NVS 数据提交。
 */
static esp_err_t IMAGE_Write_Album_Directory(const image_album_directory_t *directory)
{
	esp_err_t ret = nvs_set_blob(album_nvs, "slots", directory, sizeof(*directory)); // NVS 目录写入结果

	if (ret == ESP_OK) // 整份目录写入后提交
	{
		ret = nvs_commit(album_nvs);
	}
	return ret;
}

/**
 * @brief 校验相册槽位并定位对应物理块。
 */
static esp_err_t IMAGE_Get_Album_Offset(uint8_t slot, uint32_t revision, size_t *offset)
{
	if (image_album_enabled == false || slot >= IMAGE_ALBUM_SLOTS) // 请求须指向相册有效槽位
	{
		return ESP_ERR_INVALID_ARG;
	}
	if (image_partition == NULL) // 相册存储未就绪
	{
		return ESP_FAIL;
	}
	if (album_directory.slots[slot] == 0) // 指定位置没有照片
	{
		return ESP_ERR_NOT_FOUND;
	}
	if (revision != 0 && revision != album_directory.revisions[slot]) // 网页选中的照片已被替换
	{
		return ESP_ERR_INVALID_VERSION;
	}
	*offset = (album_directory.slots[slot] - 1U) * IMAGE_ERASE_BYTES;
	return ESP_OK;
}
