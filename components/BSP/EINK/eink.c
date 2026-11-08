/* SPDX-License-Identifier: CC-BY-4.0
 * SPDX-FileCopyrightText: 2026 OSPTEK
 */
#include "eink.h"

static const char *TAG = "EINK";
static spi_device_handle_t eink_spi;
static bool eink_ready;
static esp_err_t eink_error;

/* EINK_Task 单独使用此缓冲区；同步 DMA 传输返回后才能改写。 */
static DMA_ATTR uint8_t eink_buffer[EINK_BUFFER_BYTES];

static esp_err_t EINK_Hardware_Init(void);
static esp_err_t EINK_Controller_Init(void);
static bool EINK_Draw(const uint8_t *image, const eink_color_t *colors, size_t color_count);
static esp_err_t EINK_Write_Command(uint8_t command);
static esp_err_t EINK_Write_Data_Byte(uint8_t data);
static esp_err_t EINK_Write_Frame(const uint8_t *image, const eink_color_t *colors, size_t color_count);
static esp_err_t EINK_Refresh(void);

/**
 * @brief 在 SPI 传输开始前设置命令或数据电平，回调中不进行阻塞操作。
 */
static void EINK_SPI_Pre_Transfer_callback(spi_transaction_t *transaction)
{
	if (transaction->user == NULL) // 当前传输为命令
	{
		gpio_set_level(EINK_DC_GPIO, 0);
	}
	else // 当前传输为数据
	{
		gpio_set_level(EINK_DC_GPIO, 1);
	}
}

/**
 * @brief 初始化 SPI 和控制引脚，上电不复位控制器或刷新屏幕。
 *
 * @note 在创建显示任务前调用一次，控制器在首次写屏时唤醒。
 */
void EINK_Init(void)
{
	esp_err_t ret = EINK_Hardware_Init();
	eink_error = ret;
	if (ret != ESP_OK)
	{
		ESP_LOGE(TAG, "JD7601 初始化失败：%s", esp_err_to_name(ret));
		return;
	}

	ESP_LOGI(TAG, "屏幕 SPI 就绪：%d x %d，等待图片", EINK_WIDTH, EINK_HEIGHT);
}

/**
 * @brief 将整个屏幕刷新为指定颜色。
 *
 * @param[in] color 六种屏幕颜色之一。
 */
void EINK_Fill(eink_color_t color)
{
	EINK_Draw(NULL, &color, 1);
}

/**
 * @brief 沿帧扫描方向显示六色色条，每种颜色占整帧的六分之一。
 */
void EINK_Show_Bars(void)
{
	static const eink_color_t colors[] = {
		EINK_COLOR_BLACK,
		EINK_COLOR_WHITE,
		EINK_COLOR_YELLOW,
		EINK_COLOR_RED,
		EINK_COLOR_BLUE,
		EINK_COLOR_GREEN,
	};

	EINK_Draw(NULL, colors, sizeof(colors) / sizeof(colors[0]));
}

/**
 * @brief 显示按横屏扫描顺序打包的四位像素图像，每行 360 字节。
 *
 * @param[in] image 每字节包含两个原生色码的整帧数据。
 * @param[in] length 必须为 172800 字节。
 * @return true 表示整帧刷新成功，false 表示参数、通信或 BUSY 等待失败。
 * @note 同步传输结束前，调用者必须保持图像数据有效且不改写。
 */
bool EINK_Show_Image(const uint8_t *image, size_t length)
{
	if (image == NULL || length != EINK_FRAME_BYTES)
	{
		eink_error = ESP_ERR_INVALID_ARG;
		ESP_LOGE(TAG, "图像数据无效：需要 %u 字节，实际 %u 字节",
				 (unsigned)EINK_FRAME_BYTES, (unsigned)length);
		return false;
	}

	return EINK_Draw(image, NULL, 0);
}

/**
 * @brief 供 BSP 图片模块在写屏失败后读取原始错误，保留 BUSY 超时等原因。
 *
 * @return 最近一次初始化或写屏的 SDK 错误码。
 */
esp_err_t EINK_Get_Last_Error(void)
{
	return eink_error;
}

/**
 * @brief 让屏幕进入深度休眠，保留已刷新的画面。
 */
void EINK_Deep_Sleep(void)
{
	if (eink_ready == false)
	{
		return;
	}

	esp_err_t ret = EINK_Write_Command(0x07);
	if (ret == ESP_OK)
	{
		ret = EINK_Write_Data_Byte(0xA5);
	}

	/* 下一次写屏前重新复位控制器，SPI 总线继续保留。 */
	eink_ready = false;
	if (ret != ESP_OK)
	{
		ESP_LOGE(TAG, "屏幕休眠失败：%s", esp_err_to_name(ret));
		return;
	}

	ESP_LOGI(TAG, "屏幕已休眠，保留当前画面");
}

/**
 * @brief 在显示任务中唤醒控制器并完成整帧写入和刷新。
 *
 * @param[in] image 非空时发送打包图像，为空时使用色块数组。
 * @param[in] colors 纯色或六色色条的颜色数组，图像模式下不使用。
 * @param[in] color_count 色块模式下由模块内部传入 1 或 6。
 * @return true 表示刷新成功，false 表示初始化或写屏失败。
 */
static bool EINK_Draw(const uint8_t *image, const eink_color_t *colors, size_t color_count)
{
	eink_error = ESP_OK;
	if (eink_spi == NULL)
	{
		eink_error = ESP_ERR_INVALID_STATE;
		ESP_LOGE(TAG, "屏幕 SPI 未初始化，跳过写屏");
		return false;
	}
	if (eink_ready == false)
	{
		esp_err_t ret = EINK_Controller_Init();
		if (ret != ESP_OK)
		{
			eink_error = ret;
			ESP_LOGE(TAG, "唤醒屏幕失败：%s", esp_err_to_name(ret));
			return false;
		}
		eink_ready = true;
	}

	ESP_LOGI(TAG, "开始写屏：共 %u 字节", (unsigned)EINK_FRAME_BYTES);
	esp_err_t ret = EINK_Write_Frame(image, colors, color_count);
	if (ret == ESP_OK)
	{
		ESP_LOGI(TAG, "像素发送完成，等待屏幕刷新");
		ret = EINK_Refresh();
	}
	if (ret != ESP_OK)
	{
		eink_ready = false;
		eink_error = ret;
		ESP_LOGE(TAG, "屏幕刷新失败：%s", esp_err_to_name(ret));
		return false;
	}

	ESP_LOGI(TAG, "屏幕刷新完成");
	return true;
}

/**
 * @brief 等待屏幕空闲，超时时记录当前操作和 BUSY 引脚状态。
 *
 * @param[in] stage 当前等待阶段。
 * @return ESP_OK 表示空闲，ESP_ERR_TIMEOUT 表示等待超时。
 */
static esp_err_t EINK_Wait_Busy(const char *stage)
{
	const TickType_t start = xTaskGetTickCount();
	while (gpio_get_level(EINK_BUSY_GPIO) == EINK_BUSY_LEVEL)
	{
		/* 使用经过的 tick 数比较，避免系统 tick 回绕影响超时判断。 */
		if ((TickType_t)(xTaskGetTickCount() - start) >= pdMS_TO_TICKS(EINK_BUSY_TIMEOUT_MS))
		{
			ESP_LOGE(TAG, "%s等待 BUSY 超时：GPIO%d=%d（0=忙，1=空闲）",
					 stage, EINK_BUSY_GPIO, gpio_get_level(EINK_BUSY_GPIO));
			return ESP_ERR_TIMEOUT;
		}
		vTaskDelay(pdMS_TO_TICKS(10));
	}

	return ESP_OK;
}

/**
 * @brief 发送一个 JD7601 命令字节。
 *
 * @param[in] command 命令编码。
 * @return SPI 传输结果。
 */
static esp_err_t EINK_Write_Command(uint8_t command)
{
	spi_transaction_t transaction = {
		.flags = SPI_TRANS_USE_TXDATA,
		.length = 8,
		.tx_data = {command},
		.user = NULL,
	};
	return spi_device_polling_transmit(eink_spi, &transaction);
}

/**
 * @brief 发送一个 JD7601 数据字节。
 *
 * @param[in] data 命令参数。
 * @return SPI 传输结果。
 */
static esp_err_t EINK_Write_Data_Byte(uint8_t data)
{
	spi_transaction_t transaction = {
		.flags = SPI_TRANS_USE_TXDATA,
		.length = 8,
		.tx_data = {data},
		.user = (void *)1,
	};
	return spi_device_polling_transmit(eink_spi, &transaction);
}

/**
 * @brief 通过同一块 DMA 缓冲发送图像或重复像素，不分配整帧缓存。
 *
 * @param[in] image 图像数据，NULL 表示用固定像素字节填充。
 * @param[in] pixel_byte 高低四位分别表示相邻两个像素。
 * @param[in] count 本次写入的总字节数。
 * @return SPI 传输结果。
 */
static esp_err_t EINK_Write_Pixels(const uint8_t *image, uint8_t pixel_byte, size_t count)
{
	if (image == NULL)
	{
		memset(eink_buffer, pixel_byte, sizeof(eink_buffer));
	}

	while (count > 0)
	{
		size_t chunk = count;
		if (chunk > sizeof(eink_buffer))
		{
			chunk = sizeof(eink_buffer);
		}
		if (image != NULL)
		{
			/* Flash 图像先复制到 DMA 内存，传输完成后才能覆盖下一块。 */
			memcpy(eink_buffer, image, chunk);
			image += chunk;
		}

		spi_transaction_t transaction = {
			.length = chunk * 8,
			.tx_buffer = eink_buffer,
			.user = (void *)1,
		};
		/* 同步等待 DMA 完成，返回前不改写缓冲区。 */
		esp_err_t ret = spi_device_polling_transmit(eink_spi, &transaction);
		if (ret != ESP_OK)
		{
			return ret;
		}
		count -= chunk;
	}

	return ESP_OK;
}

/**
 * @brief 发送写 RAM 命令，按已确定的图像或色块格式写入整帧。
 *
 * @param[in] image 已在 BSP 入口校验的图像，NULL 表示色块模式。
 * @param[in] colors 模块内部提供的纯色或六色色条数组。
 * @param[in] color_count 色块数量，图像模式下不使用。
 * @return SPI 传输结果。
 */
static esp_err_t EINK_Write_Frame(const uint8_t *image, const eink_color_t *colors, size_t color_count)
{
	ESP_RETURN_ON_ERROR(EINK_Write_Command(0x10), TAG, "发送写 RAM 命令失败");
	ESP_RETURN_ON_ERROR(EINK_Wait_Busy("写屏准备"), TAG, "屏幕未准备好写入");

	if (image != NULL)
	{
		return EINK_Write_Pixels(image, 0, EINK_FRAME_BYTES);
	}

	const size_t bytes_per_color = EINK_FRAME_BYTES / color_count;
	for (size_t i = 0; i < color_count; i++)
	{
		uint8_t pixel_byte = (uint8_t)((colors[i] << 4) | colors[i]);
		ESP_RETURN_ON_ERROR(EINK_Write_Pixels(NULL, pixel_byte, bytes_per_color),
							TAG, "发送色块像素失败");
	}

	return ESP_OK;
}

/**
 * @brief 按 JD7601 时序开启高压、刷新屏幕并关闭高压。
 *
 * @return 刷新过程中的通信或超时结果。
 */
static esp_err_t EINK_Refresh(void)
{
	ESP_RETURN_ON_ERROR(EINK_Write_Command(0x04), TAG, "发送上电命令失败");
	ESP_RETURN_ON_ERROR(EINK_Wait_Busy("高压上电"), TAG, "高压上电未完成");
	vTaskDelay(pdMS_TO_TICKS(10));

	ESP_RETURN_ON_ERROR(EINK_Write_Command(0x12), TAG, "发送刷新命令失败");
	ESP_RETURN_ON_ERROR(EINK_Write_Data_Byte(0x00), TAG, "发送刷新参数失败");
	vTaskDelay(pdMS_TO_TICKS(10));
	ESP_RETURN_ON_ERROR(EINK_Wait_Busy("画面刷新"), TAG, "画面刷新未完成");

	ESP_RETURN_ON_ERROR(EINK_Write_Command(0x02), TAG, "发送断电命令失败");
	ESP_RETURN_ON_ERROR(EINK_Write_Data_Byte(0x00), TAG, "发送断电参数失败");
	ESP_RETURN_ON_ERROR(EINK_Wait_Busy("高压断电"), TAG, "高压断电未完成");
	vTaskDelay(pdMS_TO_TICKS(20));
	return ESP_OK;
}

/**
 * @brief 配置四线 SPI 和控制引脚，保留屏幕当前画面。
 *
 * @return 初始化过程中的通信或超时结果。
 */
static esp_err_t EINK_Hardware_Init(void)
{
	/**控制引脚配置**/
	gpio_set_level(EINK_CS_GPIO, 1);
	gpio_set_level(EINK_DC_GPIO, 1);
	gpio_set_level(EINK_RST_GPIO, 1);

	/* 片选、命令数据选择与复位输出。 */
	gpio_config_t output_config = {
		.pin_bit_mask = (1ULL << EINK_CS_GPIO) | (1ULL << EINK_DC_GPIO) | (1ULL << EINK_RST_GPIO), // 控制信号引脚
		.mode = GPIO_MODE_OUTPUT,																   // 推挽输出
		.pull_up_en = GPIO_PULLUP_DISABLE,														   // 关闭内部上拉
		.pull_down_en = GPIO_PULLDOWN_DISABLE,													   // 关闭内部下拉
		.intr_type = GPIO_INTR_DISABLE,															   // 不使用中断
	};
	gpio_config(&output_config);

	/* BUSY 由屏幕驱动，低电平表示忙。 */
	gpio_config_t input_config = {
		.pin_bit_mask = (1ULL << EINK_BUSY_GPIO), // 忙闲状态输入
		.mode = GPIO_MODE_INPUT,				  // 读取屏幕状态
		.pull_up_en = GPIO_PULLUP_DISABLE,		  // 关闭内部上拉
		.pull_down_en = GPIO_PULLDOWN_DISABLE,	  // 关闭内部下拉
		.intr_type = GPIO_INTR_DISABLE,			  // 使用任务轮询
	};
	gpio_config(&input_config);

	/**SPI 总线配置**/
	spi_bus_config_t bus_config = {
		.mosi_io_num = EINK_SDA_GPIO,		  // 屏幕 SDA，主机发送数据
		.miso_io_num = -1,					  // 写屏无需 MISO
		.sclk_io_num = EINK_CLK_GPIO,		  // SPI 时钟
		.quadwp_io_num = -1,				  // 不使用四线数据总线
		.quadhd_io_num = -1,				  // 不使用四线数据总线
		.max_transfer_sz = EINK_BUFFER_BYTES, // 单次最多发送 4096 字节
	};
	ESP_RETURN_ON_ERROR(spi_bus_initialize(EINK_SPI_HOST, &bus_config, SPI_DMA_CH_AUTO),
						TAG, "初始化 SPI 总线失败");

	/* JD7601 使用 SPI mode 0，时钟 2MHz。 */
	spi_device_interface_config_t device_config = {
		.clock_speed_hz = EINK_SPI_CLOCK_HZ,	  // SPI 时钟频率，单位 Hz
		.mode = 0,								  // CPOL=0，CPHA=0
		.spics_io_num = EINK_CS_GPIO,			  // 片选由 SPI 驱动控制
		.queue_size = 1,						  // 所有传输均同步等待完成
		.pre_cb = EINK_SPI_Pre_Transfer_callback, // 传输前设置 DC
		.flags = SPI_DEVICE_NO_DUMMY,			  // 不插入 dummy 时钟
	};
	ESP_RETURN_ON_ERROR(spi_bus_add_device(EINK_SPI_HOST, &device_config, &eink_spi),
						TAG, "注册 JD7601 SPI 设备失败");
	ESP_LOGI(TAG, "引脚 SDA=%d CLK=%d CS=%d DC=%d RST=%d BUSY=%d",
			 EINK_SDA_GPIO, EINK_CLK_GPIO, EINK_CS_GPIO, EINK_DC_GPIO, EINK_RST_GPIO, EINK_BUSY_GPIO);
	return ESP_OK;
}

/**
 * @brief 写屏前复位并初始化 JD7601，可从屏幕休眠状态重新启动。
 *
 * @return 控制器初始化过程中的通信或 BUSY 超时结果。
 */
static esp_err_t EINK_Controller_Init(void)
{
	/**硬件复位与控制器初始化**/
	gpio_set_level(EINK_RST_GPIO, 0);
	vTaskDelay(pdMS_TO_TICKS(20));
	gpio_set_level(EINK_RST_GPIO, 1);
	vTaskDelay(pdMS_TO_TICKS(10));
	gpio_set_level(EINK_RST_GPIO, 0);
	vTaskDelay(pdMS_TO_TICKS(20));
	gpio_set_level(EINK_RST_GPIO, 1);
	vTaskDelay(pdMS_TO_TICKS(10));
	ESP_RETURN_ON_ERROR(EINK_Wait_Busy("硬件复位"), TAG, "屏幕复位未完成");
	vTaskDelay(pdMS_TO_TICKS(10));

	ESP_RETURN_ON_ERROR(EINK_Write_Command(0xE9), TAG, "发送初始化命令失败");
	ESP_RETURN_ON_ERROR(EINK_Write_Data_Byte(0x01), TAG, "发送初始化参数失败");
	return ESP_OK;
}
