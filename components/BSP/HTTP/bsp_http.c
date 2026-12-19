#include "bsp_http.h"

static const char *TAG = "HTTP_SERVER";
static const char album_changed[] = "{\"code\":\"SLOT_CHANGED\",\"message\":\"相册中的这张图片已更新，请重新确认\"}";
static atomic_int battery_percent = -1; // 电池采样任务发布的最近一次有效电量
static httpd_handle_t server;

/* CMake 将网页作为带结尾零字符的文本嵌入只读 Flash。 */
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char app_js_start[] asm("_binary_app_js_start");
extern const char image_js_start[] asm("_binary_image_js_start");

/* HTTP 任务独占 16KiB 输出和 8KiB 压缩输入缓冲，不分配整帧内存。 */
static uint8_t upload_buffer[IMAGE_RECEIVE_BYTES];
static uint8_t compressed_buffer[HTTP_COMPRESSED_BYTES];

static esp_err_t HTTP_Send_JSON(httpd_req_t *request, const char *status, const char *body);
static esp_err_t HTTP_Upload_Reject(httpd_req_t *request, const char *status, const char *message);
static esp_err_t HTTP_Upload_Failure(httpd_req_t *request, const char *message, esp_err_t error);
static bool HTTP_Get_Album_Slot(httpd_req_t *request, uint8_t *slot);
static bool HTTP_Get_Album_Revision(httpd_req_t *request, uint32_t *revision);
static bool HTTP_Get_Album_Photo_Info(httpd_req_t *request, image_photo_info_t *photo);
static bool HTTP_Album_Name_Valid(const char *name);
static esp_err_t HTTP_Album_Error(httpd_req_t *request, esp_err_t error);
static esp_err_t HTTP_Receive_Image(httpd_req_t *request, bool compressed, http_upload_times_t *times);
static esp_err_t HTTP_Write_Block(http_image_decoder_t *decoder, http_upload_times_t *times);
static esp_err_t HTTP_Decode_Image(http_image_decoder_t *decoder, const uint8_t *input,
	size_t length, http_upload_times_t *times);
static int HTTP_Read_Chunk(httpd_req_t *request, uint8_t *destination, size_t length,
	http_upload_times_t *times);
static esp_err_t HTTP_Send_Transfer_Result(httpd_req_t *request, const char *status,
	const char *message, const http_upload_times_t *times, TickType_t started, TickType_t erase_ticks);

/**
 * @brief 在 HTTP 服务任务中返回图片选择和预览网页。
 */
static esp_err_t HTTP_Index_callback(httpd_req_t *request)
{
	httpd_resp_set_type(request, "text/html; charset=utf-8");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	return httpd_resp_send(request, index_html_start, HTTPD_RESP_USE_STRLEN);
}

/**
 * @brief 返回编译进固件的浏览器脚本。
 */
static esp_err_t HTTP_Script_callback(httpd_req_t *request)
{
	httpd_resp_set_type(request, "application/javascript; charset=utf-8");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	return httpd_resp_send(request, request->user_ctx, HTTPD_RESP_USE_STRLEN);
}

/**
 * @brief 供电池采样任务更新网页读取的电量缓存，单位 %。
 */
void HTTP_Set_Battery_Percent(uint8_t percent)
{
	atomic_store_explicit(&battery_percent, percent, memory_order_relaxed);
}

/**
 * @brief 返回上传和刷屏状态，网页首次打开时可一并读取电量。
 */
static esp_err_t HTTP_Status_callback(httpd_req_t *request)
{
	static const char *states[] = {"idle", "receiving", "queued", "refreshing", "done", "error"};
	image_status_t status; // 当前收图与刷屏状态
	const char *stored = "false"; // JSON 布尔字面量
	const char *album = "false"; // JSON 布尔字面量
	char battery_field[sizeof(",\"battery_percent\":null")] = ""; // 首次请求才附带此字段
	char query[sizeof("battery=1")]; // 页面首次请求的查询参数
	char response[320]; // 状态响应正文

	IMAGE_Get_Status(&status);
	if (status.stored == true) // 当前图片已写入存储
	{
		stored = "true";
	}

	if (IMAGE_Album_Enabled() == true) // 电池版网页打开相册界面
	{
		album = "true";
		if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK &&
			strcmp(query, "battery=1") == 0) // 仅回复网页主动请求的电量
		{
			int percent = atomic_load_explicit(&battery_percent, memory_order_relaxed);
			if (percent >= 0) // 已取得有效电量
			{
				snprintf(battery_field, sizeof(battery_field), ",\"battery_percent\":%hhu", (uint8_t)percent);
			}
			else // 等待首次有效采样
			{
				strcpy(battery_field, ",\"battery_percent\":null");
			}
		}
	}
	snprintf(response, sizeof(response),
		"{\"state\":\"%s\",\"received\":%u,\"total\":%u,\"stored\":%s,\"error\":\"%s\",\"error_stage\":\"%s\",\"refresh_ms\":%u,\"album\":%s%s}",
		states[status.state], (unsigned)status.received_bytes, (unsigned)EINK_FRAME_BYTES,
		stored, status.error, status.error_stage, status.refresh_ms, album, battery_field);
	return HTTP_Send_JSON(request, "200 OK", response);
}

/**
 * @brief 接收 RAW 或无损 RLE，按槽保存或直接保存并刷新。
 */
static esp_err_t HTTP_Upload_callback(httpd_req_t *request)
{
	uint8_t slot = 0; // 原上传入口默认使用第一个槽
	uint32_t revision = 0; // 没有版本请求头的旧客户端只能写空槽
	bool refresh = true; // USB 和原有直传入口默认刷屏
	bool compressed = false; // 是否接收 RLE 格式
	char content_type[48] = ""; // HTTP 请求的图片类型
	size_t type_length; // Content-Type 长度，单位字节
	TickType_t started; // 本次上传开始时的系统 tick
	TickType_t erase_ticks; // Flash 擦除耗时，单位 tick
	esp_err_t ret; // 图片接收与保存结果
	http_upload_times_t times = {0}; // 本次接收与写入耗时
	image_photo_info_t photo = {0}; // 电池版相册照片名称与方向

	/**检查本次上传入口**/
	if (IMAGE_Album_Enabled() == true) // 电池版所有上传入口均检查槽位版本
	{
		if (httpd_req_get_url_query_len(request) > 0) // 显式指定相册槽号
		{
			if (HTTP_Get_Album_Slot(request, &slot) == false) // 无法解析照片槽号
			{
				return HTTP_Upload_Reject(request, "400 Bad Request", "相册图片编号无效");
			}
			refresh = false;
		}
		if (httpd_req_get_hdr_value_len(request, "X-Album-Display") > 0) // 网页保存成功后直接预约刷屏
		{
			char display[2]; // 仅接受字面量 1
			if (httpd_req_get_hdr_value_str(request, "X-Album-Display", display, sizeof(display)) != ESP_OK ||
				strcmp(display, "1") != 0) // 显示请求头无效
			{
				return HTTP_Upload_Reject(request, "400 Bad Request", "照片显示参数无效");
			}
			refresh = true;
		}
		if (HTTP_Get_Album_Revision(request, &revision) == false ||
			HTTP_Get_Album_Photo_Info(request, &photo) == false) // 相册版本或照片信息格式错误
		{
			return HTTP_Upload_Reject(request, "400 Bad Request", "照片信息无效");
		}
	}
	type_length = httpd_req_get_hdr_value_len(request, "Content-Type");
	if (type_length >= sizeof(content_type)) // Content-Type 长度超过接收缓冲区
	{
		return HTTP_Upload_Reject(request, "415 Unsupported Media Type", "不支持的图片传输格式");
	}
	if (type_length > 0) // 显式指定了传输格式
	{
		httpd_req_get_hdr_value_str(request, "Content-Type", content_type, sizeof(content_type));
		if (strcmp(content_type, "application/x-eink-rle") == 0) // 按无损 RLE 解码
		{
			compressed = true;
		}
		else if (strcmp(content_type, "application/octet-stream") != 0) // 其余仅支持 RAW 帧
		{
			return HTTP_Upload_Reject(request, "415 Unsupported Media Type", "不支持的图片传输格式");
		}
	}
	if ((compressed == false && request->content_len != EINK_FRAME_BYTES) ||
		(compressed == true && (request->content_len == 0 || request->content_len >= EINK_FRAME_BYTES))) // 传输长度不可能还原为一帧
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "图片传输长度无效");
	}
	started = xTaskGetTickCount();
	ret = IMAGE_Begin_Upload(slot, revision);
	if (ret == ESP_ERR_INVALID_ARG) // 槽号超出相册范围
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "相册槽位无效");
	}
	if (ret == ESP_ERR_INVALID_STATE) // 正在收图或刷屏
	{
		return HTTP_Upload_Reject(request, "409 Conflict", "设备正在处理图片，请等待刷新完成");
	}
	if (ret == ESP_ERR_INVALID_VERSION) // 网页显示的槽位已被另一操作更新
	{
		httpd_resp_set_hdr(request, "Connection", "close");
		HTTP_Album_Error(request, ret);
		return ESP_FAIL;
	}
	if (ret != ESP_OK) // 图片分区不可用或擦除失败
	{
		return HTTP_Upload_Reject(request, "503 Service Unavailable", "图片存储未就绪，请查看设备日志");
	}
	erase_ticks = xTaskGetTickCount() - started;

	/**按块接收并保存像素**/
	ret = HTTP_Receive_Image(request, compressed, &times);
	if (ret == ESP_ERR_TIMEOUT) // 等待 HTTP 数据超时
	{
		return HTTP_Upload_Reject(request, "408 Request Timeout", "图片接收超时，请重新上传");
	}
	if (ret == ESP_ERR_INVALID_ARG || ret == ESP_ERR_INVALID_SIZE) // 像素、帧长或 RLE 无效
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "图片长度、压缩数据或色码无效");
	}
	if (ret != ESP_OK) // 连接中断或写入 Flash 失败
	{
		return HTTP_Upload_Failure(request, "图片接收或写入失败", ret);
	}

	/**提交整帧并返回保存结果**/
	ret = IMAGE_Finish_Upload(refresh, &photo);
	if (ret != ESP_OK) // 完整图片暂未提交到存储
	{
		return HTTP_Upload_Failure(request, "提交照片或相册目录失败", ret);
	}
	if (refresh == false) // 相册上传只保存到指定槽位
	{
		return HTTP_Send_Transfer_Result(request, "200 OK", "图片已存入相册",
			&times, started, erase_ticks);
	}
	return HTTP_Send_Transfer_Result(request, "202 Accepted", "图片已保存，正在准备刷新",
		&times, started, erase_ticks);
}

/**
 * @brief 请求从 Flash 刷新指定槽位的照片，请求体为空。
 */
static esp_err_t HTTP_Album_Show_callback(httpd_req_t *request)
{
	uint8_t slot; // 从 0 开始的照片槽位
	uint32_t revision; // 客户端选中的照片版本
	esp_err_t ret; // 刷屏预约结果

	if (request->content_len != 0 || HTTP_Get_Album_Slot(request, &slot) == false ||
		HTTP_Get_Album_Revision(request, &revision) == false) // 刷屏请求只接受槽号和版本
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "相册槽位或请求体无效");
	}
	ret = IMAGE_Request_Show(slot, revision);
	if (ret != ESP_OK) // 未能预约刷屏
	{
		return HTTP_Album_Error(request, ret);
	}
	return HTTP_Send_JSON(request, "202 Accepted", "{\"message\":\"正在准备刷新\"}");
}

/**
 * @brief 返回照片槽位、名称、方向和最近显示记录。
 */
static esp_err_t HTTP_Album_Index_callback(httpd_req_t *request)
{
	uint8_t shown; // 最近显示的槽号，0 表示无记录
	uint32_t revision; // 当前照片的槽位版本
	image_photo_info_t photo; // 当前槽位的照片信息
	char *response = (char *)upload_buffer; // HTTP 单任务复用接收缓冲区组织目录
	size_t used; // 当前 JSON 已写入的字节数
	esp_err_t ret; // 每个槽位的查询结果

	if (IMAGE_Get_Album_Shown(&shown) == false) // 分区或相册目录未准备好
	{
		return HTTP_Album_Error(request, ESP_FAIL);
	}
	used = snprintf(response, sizeof(upload_buffer), "{\"shown\":%u,\"slots\":[", (unsigned)shown);
	// 十个槽位的元数据最多约 2 KiB，HTTP 任务读目录期间没有上传使用此缓冲区。
	for (uint8_t i = 0; i < IMAGE_ALBUM_SLOTS; i++)
	{
		if (i > 0) // 分隔 JSON 数组项
		{
			response[used++] = ',';
		}
		ret = IMAGE_Get_Album_Photo(i, &photo, &revision);
		if (ret == ESP_ERR_NOT_FOUND) // 空槽以 null 表示
		{
			used += snprintf(response + used, sizeof(upload_buffer) - used, "null");
			continue;
		}
		if (ret != ESP_OK) // Flash 读取失败，整份目录稍后重试
		{
			return HTTP_Album_Error(request, ret);
		}
		if (HTTP_Album_Name_Valid(photo.name) == false) // 无法安全输出的名称回退到槽位名
		{
			photo.name[0] = '\0';
		}
		used += snprintf(response + used, sizeof(upload_buffer) - used,
							 "{\"name\":\"%s\",\"portrait\":%u,\"revision\":%" PRIu32 "}",
							 photo.name, (unsigned)photo.portrait, revision);
	}
	snprintf(response + used, sizeof(upload_buffer) - used, "]}");
	return HTTP_Send_JSON(request, "200 OK", response);
}

/**
 * @brief 按槽回传六色 RAW 帧，HTTP 同步发送期间持有 Flash 映射。
 */
static esp_err_t HTTP_Album_Preview_callback(httpd_req_t *request)
{
	uint8_t slot; // 从 0 开始的照片槽位
	uint32_t revision; // 客户端选中的照片版本
	const void *pixels; // 回传期间保持有效的 Flash 像素地址
	esp_partition_mmap_handle_t mapping; // 同步发送结束后释放的句柄
	esp_err_t ret; // 照片映射或发送结果

	if (HTTP_Get_Album_Slot(request, &slot) == false ||
		HTTP_Get_Album_Revision(request, &revision) == false) // 预览请求需要合法的槽号和版本
	{
		return HTTP_Album_Error(request, ESP_ERR_INVALID_ARG);
	}
	ret = IMAGE_Map_Album_Photo(slot, revision, &pixels, &mapping);
	if (ret != ESP_OK) // 槽位无图或无法映射照片
	{
		return HTTP_Album_Error(request, ret);
	}
	httpd_resp_set_type(request, "application/octet-stream");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	ret = httpd_resp_send(request, pixels, EINK_FRAME_BYTES);
	esp_partition_munmap(mapping);
	return ret;
}

/**
 * @brief 接收并丢弃同一份传输数据，测量接收速度，不操作图片分区或显示任务。
 */
static esp_err_t HTTP_Transfer_Test_callback(httpd_req_t *request)
{
	if (request->content_len == 0 || request->content_len > EINK_FRAME_BYTES)
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "测速数据长度无效");
	}
	image_status_t image_status;
	IMAGE_Get_Status(&image_status);
	if (image_status.state == IMAGE_STATE_RECEIVING || image_status.state == IMAGE_STATE_QUEUED ||
		image_status.state == IMAGE_STATE_REFRESHING)
	{
		return HTTP_Upload_Reject(request, "409 Conflict", "请等待当前图片处理完成后再测速");
	}

	const TickType_t started = xTaskGetTickCount();
	http_upload_times_t times = {0};
	size_t remaining = request->content_len;
	while (remaining > 0)
	{
		size_t chunk = sizeof(compressed_buffer);
		if (chunk > remaining)
		{
			chunk = remaining;
		}
		int received = HTTP_Read_Chunk(request, compressed_buffer, chunk, &times);
		if (received == HTTPD_SOCK_ERR_TIMEOUT)
		{
			return HTTP_Upload_Reject(request, "408 Request Timeout", "传输测速接收超时");
		}
		if (received <= 0)
		{
			return HTTP_Upload_Reject(request, "400 Bad Request", "传输测速连接中断");
		}
		remaining -= received;
	}
	return HTTP_Send_Transfer_Result(request, "200 OK", "传输测速完成", &times, started, 0);
}

/**
 * @brief 读取定时和摇晃开关、间隔及换图顺序。
 */
static esp_err_t HTTP_Schedule_Get_callback(httpd_req_t *request)
{
	album_schedule_t schedule;
	char response[80];
	const char *enabled = "false";
	const char *random = "false";
	const char *shake = "false";

	NVS_Get_Album_Schedule(&schedule);
	if (schedule.enabled == 1)
	{
		enabled = "true";
	}
	if (schedule.random == 1)
	{
		random = "true";
	}
	if (schedule.shake_enabled == 1)
	{
		shake = "true";
	}
	snprintf(response, sizeof(response), "{\"enabled\":%s,\"minutes\":%" PRIu32 ",\"random\":%s,\"shakeEnabled\":%s}",
		enabled, schedule.minutes, random, shake);
	return HTTP_Send_JSON(request, "200 OK", response);
}

/**
 * @brief 校验并保存网页传入的相册换图设置。
 */
static esp_err_t HTTP_Schedule_Set_callback(httpd_req_t *request)
{
	char query[48];
	char enabled[2];
	char minutes[6];
	char random[2];
	char shake_enabled[2]; // 摇晃开关，缺省时沿用设备设置
	esp_err_t shake_result; // 摇晃开关解析结果
	unsigned long minutes_value; // 定时间隔，单位分钟
	album_schedule_t schedule; // 待保存的换图设置

	if (request->content_len != 0 || httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
		httpd_query_key_value(query, "enabled", enabled, sizeof(enabled)) != ESP_OK ||
		httpd_query_key_value(query, "minutes", minutes, sizeof(minutes)) != ESP_OK ||
		httpd_query_key_value(query, "random", random, sizeof(random)) != ESP_OK ||
		(enabled[0] != '0' && enabled[0] != '1') || (random[0] != '0' && random[0] != '1') ||
		minutes[strspn(minutes, "0123456789")] != '\0') // 开关、间隔和顺序只接受约定值
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "定时换图参数无效");
	}

	shake_result = httpd_query_key_value(query, "shakeEnabled", shake_enabled, sizeof(shake_enabled));
	if (shake_result == ESP_ERR_NOT_FOUND) // 兼容只提交定时与顺序的网页
	{
		NVS_Get_Album_Schedule(&schedule);
	}
	else if (shake_result == ESP_OK && (shake_enabled[0] == '0' || shake_enabled[0] == '1'))
	{
		schedule.shake_enabled = shake_enabled[0] == '1';
	}
	else
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "摇一摇换图参数无效");
	}

	minutes_value = strtoul(minutes, NULL, 10);
	if (minutes_value == 0 || minutes_value > ALBUM_SCHEDULE_MAX_MINUTES)
	{
		return HTTP_Send_JSON(request, "400 Bad Request", "{\"message\":\"换图间隔至少为 1 分钟\"}");
	}
	schedule.minutes = (uint32_t)minutes_value;
	schedule.enabled = enabled[0] == '1';
	schedule.random = random[0] == '1';
	if (NVS_Set_Album_Schedule(&schedule) == false)
	{
		return HTTP_Send_JSON(request, "500 Internal Server Error", "{\"message\":\"换图设置保存失败\"}");
	}
	return HTTP_Send_JSON(request, "200 OK", "{\"message\":\"换图设置已保存\"}");
}

/**
 * @brief 在热点启动后创建 HTTP 服务，注册网页、脚本和图片接口。
 *
 * @note 由 WIFI_EVENT_AP_START 事件调用一次，使用标准 HTTP 端口 80。
 */
void HTTP_Server_Init(void)
{
	httpd_config_t config = HTTPD_DEFAULT_CONFIG(); // 沿用 SDK 的任务栈和连接配置
	esp_err_t ret; // HTTP 服务创建结果
	httpd_uri_t routes[] = { // USB 和电池版共用的接口
		{.uri = "/", .method = HTTP_GET, .handler = HTTP_Index_callback},
		{.uri = "/app.js", .method = HTTP_GET, .handler = HTTP_Script_callback, .user_ctx = (void *)app_js_start},
		{.uri = "/image.js", .method = HTTP_GET, .handler = HTTP_Script_callback, .user_ctx = (void *)image_js_start},
		{.uri = "/api/status", .method = HTTP_GET, .handler = HTTP_Status_callback},
		{.uri = "/api/image", .method = HTTP_POST, .handler = HTTP_Upload_callback},
		{.uri = "/api/transfer-test", .method = HTTP_POST, .handler = HTTP_Transfer_Test_callback},
	};
	const httpd_uri_t album_routes[] = { // 电池版的目录、回读与按槽显示
		{.uri = "/api/album", .method = HTTP_GET, .handler = HTTP_Album_Index_callback},
		{.uri = "/api/album/image", .method = HTTP_GET, .handler = HTTP_Album_Preview_callback},
		{.uri = "/api/image/show", .method = HTTP_POST, .handler = HTTP_Album_Show_callback},
		{.uri = "/api/album/schedule", .method = HTTP_GET, .handler = HTTP_Schedule_Get_callback},
		{.uri = "/api/album/schedule", .method = HTTP_POST, .handler = HTTP_Schedule_Set_callback},
	};

	/**创建 HTTP 服务**/
	config.server_port = 80; // 浏览器直接输入 IP 时使用的 HTTP 端口
	config.recv_wait_timeout = 15; // 单次接收最多等待 15 秒，允许手机发送过程短暂停顿
	if (IMAGE_Album_Enabled() == true) // 相册接口超过 SDK 默认注册数量
	{
		config.max_uri_handlers = sizeof(routes) / sizeof(routes[0]) + sizeof(album_routes) / sizeof(album_routes[0]);
	}

	ret = httpd_start(&server, &config);
	if (ret != ESP_OK) // HTTP 服务启动失败
	{
		ESP_LOGE(TAG, "启动 HTTP 服务失败：%s", esp_err_to_name(ret));
		return;
	}

	/**注册页面和图片接口**/
	for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++)
	{
		httpd_register_uri_handler(server, &routes[i]);
	}
	if (IMAGE_Album_Enabled() == true) // 电池版注册相册接口
	{
		for (size_t i = 0; i < sizeof(album_routes) / sizeof(album_routes[0]); i++)
		{
			httpd_register_uri_handler(server, &album_routes[i]);
		}
	}

	ESP_LOGI(TAG, "HTTP 服务已启动：http://192.168.4.1，单次接收等待 %u 秒", (unsigned)config.recv_wait_timeout);
}

/**
 * @brief 等待 HTTP 服务停止后释放其句柄。
 */
void HTTP_Server_Stop(void)
{
	if (server != NULL)
	{
		esp_err_t ret = httpd_stop(server);
		if (ret == ESP_OK)
		{
			server = NULL;
		}
		else
		{
			ESP_LOGW(TAG, "停止 HTTP 服务失败：%s", esp_err_to_name(ret));
		}
	}
}

/**
 * @brief 从 HTTP 查询参数解析照片槽号，转换成从 0 开始的槽位。
 *
 * @param[in] request 带有 slot 查询参数的请求。
 * @param[out] slot 格式合法时存放槽位下标。
 * @return 是否读到了合法的槽号格式。
 */
static bool HTTP_Get_Album_Slot(httpd_req_t *request, uint8_t *slot)
{
	char query[32]; // HTTP 查询参数缓冲区
	char value[3]; // 两位十进制槽号和结束符
	char *end; // 跳过数字后的字符位置
	unsigned long number; // 客户端从 1 开始的槽号

	if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
		httpd_query_key_value(query, "slot", value, sizeof(value)) != ESP_OK) // 槽号缺失或长度超出缓冲区
	{
		return false;
	}
	number = strtoul(value, &end, 10);
	if (value[0] < '1' || value[0] > '9' || *end != '\0') // 只接受无前导零的正整数
	{
		return false;
	}
	*slot = number - 1;
	return true;
}

/**
 * @brief 读取客户端看到的相册版本，省略时按空槽处理。
 */
static bool HTTP_Get_Album_Revision(httpd_req_t *request, uint32_t *revision)
{
	char value[11]; // uint32_t 最多 10 位十进制数字，加结束符
	size_t length = httpd_req_get_hdr_value_len(request, "X-Album-Revision");

	if (length == 0) // 兼容旧客户端向空槽上传
	{
		*revision = 0;
		return true;
	}
	if (httpd_req_get_hdr_value_str(request, "X-Album-Revision", value, sizeof(value)) != ESP_OK ||
		strspn(value, "0123456789") != length) // 版本号只接受十进制数字
	{
		return false;
	}
	unsigned long long number = strtoull(value, NULL, 10);
	if (number > UINT32_MAX) // 超出目录版本字段范围
	{
		return false;
	}
	*revision = (uint32_t)number;
	return true;
}

/**
 * @brief 接收照片名称与方向。旧客户端省略这两个请求头时使用默认值。
 */
static bool HTTP_Get_Album_Photo_Info(httpd_req_t *request, image_photo_info_t *photo)
{
	char orientation[10]; // landscape 或 portrait，包含结束符
	size_t length; // 请求头值的长度，单位字节

	length = httpd_req_get_hdr_value_len(request, "X-Image-Name");
	if (length > 0 &&
		(httpd_req_get_hdr_value_str(request, "X-Image-Name", photo->name, sizeof(photo->name)) != ESP_OK ||
		 HTTP_Album_Name_Valid(photo->name) == false)) // 文件名须采用 URI 组件编码
	{
		return false;
	}
	length = httpd_req_get_hdr_value_len(request, "X-Image-Orientation");
	if (length > 0) // 相册预览根据上传时的方向还原
	{
		if (httpd_req_get_hdr_value_str(request, "X-Image-Orientation", orientation, sizeof(orientation)) != ESP_OK) // 方向请求头过长
		{
			return false;
		}
		if (strcmp(orientation, "portrait") == 0) // 竖放相框
		{
			photo->portrait = 1;
		}
		else if (strcmp(orientation, "landscape") != 0) // 横向保持默认值
		{
			return false;
		}
	}
	return true;
}

/**
 * @brief 检查名称是否仅包含 URI 组件编码允许的 ASCII 字符。
 */
static bool HTTP_Album_Name_Valid(const char *name)
{
	return name[strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.!~*'()%")] == '\0';
}

/**
 * @brief 返回目录、预览和指定槽位刷屏共用的错误响应。
 */
static esp_err_t HTTP_Album_Error(httpd_req_t *request, esp_err_t error)
{
	if (error == ESP_ERR_INVALID_ARG) // 槽号超出相册范围
	{
		return HTTP_Send_JSON(request, "400 Bad Request", "{\"message\":\"相册槽位无效\"}");
	}
	if (error == ESP_ERR_INVALID_STATE) // 显示任务或上传正在使用照片
	{
		return HTTP_Send_JSON(request, "409 Conflict", "{\"message\":\"设备正在处理图片\"}");
	}
	if (error == ESP_ERR_INVALID_VERSION) // 当前照片与客户端选中的版本不同
	{
		return HTTP_Send_JSON(request, "409 Conflict", album_changed);
	}
	if (error == ESP_ERR_NOT_FOUND) // 指定槽位没有照片
	{
		return HTTP_Send_JSON(request, "404 Not Found", "{\"message\":\"槽位为空\"}");
	}
	return HTTP_Send_JSON(request, "503 Service Unavailable", "{\"message\":\"相册暂时无法读取\"}");
}

/**
 * @brief 读取一段 HTTP 请求体，统计实际字节和等待，接收结果交给业务入口处理。
 *
 * @param[in] request 当前传输请求。
 * @param[out] destination HTTP 任务独占的接收缓冲区。
 * @param[in] length 本次最多读取的字节数。
 * @param[in,out] times 当前传输的接收耗时和等待分布。
 * @return HTTP 接收到的字节数，或 SDK 接收错误。
 */
static int HTTP_Read_Chunk(httpd_req_t *request, uint8_t *destination, size_t length,
	http_upload_times_t *times)
{
	TickType_t started = xTaskGetTickCount();
	int received = httpd_req_recv(request, (char *)destination, length);
	TickType_t waited = xTaskGetTickCount() - started;
	times->receive_ticks += waited;
	times->receive_calls++;
	if (waited > times->max_receive_ticks)
	{
		times->max_receive_ticks = waited;
	}
	if (waited >= pdMS_TO_TICKS(50))
	{
		times->slow_receive_calls++;
	}
	if (received > 0)
	{
		times->received_bytes += received;
	}
	return received;
}

/**
 * @brief 返回上传或纯接收测速的统一统计，记录当前 TCP 定时周期供复测核对。
 *
 * @param[in] request 当前传输请求。
 * @param[in] status HTTP 响应状态。
 * @param[in] message 当前业务完成提示。
 * @param[in] times 接收与写入的统计。
 * @param[in] started 开始接收本次业务时的系统 tick。
 * @param[in] erase_ticks 擦除耗时，纯接收测速传入 0。
 * @return HTTP 响应发送结果。
 */
static esp_err_t HTTP_Send_Transfer_Result(httpd_req_t *request, const char *status,
	const char *message, const http_upload_times_t *times, TickType_t started, TickType_t erase_ticks)
{
	unsigned total_ms = (xTaskGetTickCount() - started) * portTICK_PERIOD_MS;
	unsigned erase_ms = erase_ticks * portTICK_PERIOD_MS;
	unsigned receive_ms = times->receive_ticks * portTICK_PERIOD_MS;
	unsigned write_ms = times->write_ticks * portTICK_PERIOD_MS;
	unsigned max_wait_ms = times->max_receive_ticks * portTICK_PERIOD_MS;
	/* 只有一个接入设备时，信号强度才能明确对应当前上传者。 */
	wifi_sta_list_t stations;
	char rssi[16] = "null";
	if (esp_wifi_ap_get_sta_list(&stations) == ESP_OK && stations.num == 1)
	{
		snprintf(rssi, sizeof(rssi), "%d", stations.sta[0].rssi);
	}
	ESP_LOGI(TAG, "%s：传输接收 %u 字节，总计 %u ms，擦除 %u ms，接收 %u ms，写入 %u ms",
		message, (unsigned)times->received_bytes, total_ms, erase_ms, receive_ms, write_ms);
	ESP_LOGI(TAG, "接收诊断：%u 次，最长等待 %u ms，超过 50ms 共 %u 次，RSSI=%s dBm，TCP 周期=%d ms",
		(unsigned)times->receive_calls, max_wait_ms, (unsigned)times->slow_receive_calls, rssi,
		CONFIG_LWIP_TCP_TMR_INTERVAL);
	char response[384];
	snprintf(response, sizeof(response),
		"{\"message\":\"%s\",\"bytes\":%u,\"total_ms\":%u,\"erase_ms\":%u,\"receive_ms\":%u,\"write_ms\":%u,\"recv_calls\":%u,\"max_wait_ms\":%u,\"slow_recvs\":%u,\"rssi\":%s,\"tcp_timer_ms\":%d}",
		message, (unsigned)request->content_len, total_ms, erase_ms, receive_ms, write_ms,
		(unsigned)times->receive_calls, max_wait_ms, (unsigned)times->slow_receive_calls, rssi,
		CONFIG_LWIP_TCP_TMR_INTERVAL);
	return HTTP_Send_JSON(request, status, response);
}

/**
 * @brief 累计满 16KiB 再写 Flash，接收完毕后写最后一块。
 *
 * @param[in] request 当前上传请求。
 * @param[in] compressed true 表示接收无损 RLE，false 表示原生 RAW。
 * @param[out] times 接收与写入耗时，单位为系统 tick。
 * @return 接收、解码或写入结果；失败时 BSP 保留阶段和错误。
 */
static esp_err_t HTTP_Receive_Image(httpd_req_t *request, bool compressed, http_upload_times_t *times)
{
	http_image_decoder_t decoder = {0};
	size_t remaining = request->content_len;
	while (remaining > 0)
	{
		uint8_t *destination = upload_buffer + decoder.used;
		size_t chunk = sizeof(upload_buffer) - decoder.used;
		if (compressed == true)
		{
			destination = compressed_buffer;
			chunk = sizeof(compressed_buffer);
		}
		if (chunk > remaining)
		{
			chunk = remaining;
		}
		int received = HTTP_Read_Chunk(request, destination, chunk, times);
		if (received <= 0)
		{
			esp_err_t error = ESP_FAIL;
			if (received == HTTPD_SOCK_ERR_TIMEOUT)
			{
				error = ESP_ERR_TIMEOUT;
			}
			IMAGE_Cancel_Upload(error, "receive");
			return error;
		}
		remaining -= received;
		esp_err_t ret = ESP_OK;
		if (compressed == true)
		{
			ret = HTTP_Decode_Image(&decoder, destination, received, times);
		}
		else
		{
			decoder.used += received;
			decoder.decoded += received;
			if (decoder.used == sizeof(upload_buffer))
			{
				ret = HTTP_Write_Block(&decoder, times);
			}
		}
		if (ret != ESP_OK)
		{
			return ret;
		}
	}
	if (decoder.pending != 0 || decoder.decoded != EINK_FRAME_BYTES)
	{
		IMAGE_Cancel_Upload(ESP_ERR_INVALID_SIZE, "receive");
		return ESP_ERR_INVALID_SIZE;
	}
	if (decoder.used > 0)
	{
		return HTTP_Write_Block(&decoder, times);
	}
	return ESP_OK;
}

/**
 * @brief 同步保存一块已还原的原生像素，结束后复用 HTTP 输出缓冲。
 *
 * @param[in,out] decoder 接收或解码过程中累计的输出。
 * @param[in,out] times 记录 Flash 写入耗时。
 * @return BSP 图像检查与写入结果。
 */
static esp_err_t HTTP_Write_Block(http_image_decoder_t *decoder, http_upload_times_t *times)
{
	TickType_t started = xTaskGetTickCount();
	esp_err_t ret = IMAGE_Write_Chunk(upload_buffer, decoder->used);
	times->write_ticks += xTaskGetTickCount() - started;
	decoder->used = 0;
	return ret;
}

/**
 * @brief 流式还原 RLE，控制字、重复值和字面量均允许跨 TCP 接收边界。
 *
 * @param[in,out] decoder 当前包和整帧的解码进度。
 * @param[in] input 本次收到的压缩数据。
 * @param[in] length 本次数据长度，单位字节。
 * @param[in,out] times 记录 Flash 写入耗时。
 * @return 解码或写入结果；输出必须恰好为一帧且不能越界。
 */
static esp_err_t HTTP_Decode_Image(http_image_decoder_t *decoder, const uint8_t *input,
	size_t length, http_upload_times_t *times)
{
	size_t position = 0;
	while (position < length || (decoder->repeat == true && decoder->needs_value == false && decoder->pending > 0))
	{
		if (decoder->pending == 0)
		{
			uint8_t control = input[position++];
			decoder->repeat = false;
			decoder->pending = control + 1;
			if ((control & 0x80) != 0)
			{
				decoder->repeat = true;
				decoder->needs_value = true;
				decoder->pending = (control & 0x7F) + 3;
			}
		}
		if (decoder->repeat == true && decoder->needs_value == true)
		{
			if (position == length)
			{
				break;
			}
			decoder->value = input[position++];
			decoder->needs_value = false;
		}
		size_t chunk = sizeof(upload_buffer) - decoder->used;
		if (chunk > decoder->pending)
		{
			chunk = decoder->pending;
		}
		if (decoder->repeat == false && chunk > length - position)
		{
			chunk = length - position;
		}
		if (decoder->decoded + chunk > EINK_FRAME_BYTES)
		{
			IMAGE_Cancel_Upload(ESP_ERR_INVALID_SIZE, "receive");
			return ESP_ERR_INVALID_SIZE;
		}
		if (decoder->repeat == true)
		{
			memset(upload_buffer + decoder->used, decoder->value, chunk);
		}
		else
		{
			memcpy(upload_buffer + decoder->used, input + position, chunk);
			position += chunk;
		}
		decoder->used += chunk;
		decoder->decoded += chunk;
		decoder->pending -= chunk;
		if (decoder->used == sizeof(upload_buffer))
		{
			esp_err_t ret = HTTP_Write_Block(decoder, times);
			if (ret != ESP_OK)
			{
				return ret;
			}
		}
	}
	return ESP_OK;
}

/**
 * @brief 返回不缓存的 UTF-8 JSON 响应。
 *
 * @param[in] request SDK 提供的当前 HTTP 请求。
 * @param[in] status HTTP 状态码文本。
 * @param[in] body JSON 正文，在同步发送完成前保持有效。
 * @return HTTP 响应发送结果。
 */
static esp_err_t HTTP_Send_JSON(httpd_req_t *request, const char *status, const char *body)
{
	httpd_resp_set_status(request, status);
	httpd_resp_set_type(request, "application/json; charset=utf-8");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	return httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
}

/**
 * @brief 拒绝未完成的上传，并关闭连接以丢弃剩余请求数据。
 *
 * @param[in] request 当前上传请求。
 * @param[in] status HTTP 错误状态。
 * @param[in] message 固定的错误提示。
 * @return ESP_FAIL 通知 HTTP 服务关闭当前连接。
 */
static esp_err_t HTTP_Upload_Reject(httpd_req_t *request, const char *status, const char *message)
{
	char response[256];
	snprintf(response, sizeof(response), "{\"message\":\"%s\"}", message);
	httpd_resp_set_hdr(request, "Connection", "close");
	HTTP_Send_JSON(request, status, response);
	return ESP_FAIL;
}
/**
 * @brief 在上传失败响应中返回实际的接收或存储错误。
 */
static esp_err_t HTTP_Upload_Failure(httpd_req_t *request, const char *message, esp_err_t error)
{
	char detail[128]; // 网页显示的故障阶段及 SDK 错误名
	snprintf(detail, sizeof(detail), "%s（%s）", message, esp_err_to_name(error));
	return HTTP_Upload_Reject(request, "500 Internal Server Error", detail);
}
