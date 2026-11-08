#include "bsp_http.h"

static const char *TAG = "HTTP_SERVER";

/* CMake 将网页作为带结尾零字符的文本嵌入只读 Flash。 */
extern const char index_html_start[] asm("_binary_index_html_start");
extern const char app_js_start[] asm("_binary_app_js_start");
extern const char image_js_start[] asm("_binary_image_js_start");

/* HTTP 任务独占 16KiB 输出和 8KiB 压缩输入缓冲，不分配整帧内存。 */
static uint8_t upload_buffer[IMAGE_RECEIVE_BYTES];
static uint8_t compressed_buffer[HTTP_COMPRESSED_BYTES];

static esp_err_t HTTP_Send_JSON(httpd_req_t *request, const char *status, const char *body);
static esp_err_t HTTP_Upload_Reject(httpd_req_t *request, const char *status, const char *message);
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
 * @brief 返回上传、保存和屏幕刷新阶段，刷新期间由显示任务更新状态。
 */
static esp_err_t HTTP_Status_callback(httpd_req_t *request)
{
	static const char *states[] = {"idle", "receiving", "queued", "refreshing", "done", "error"};
	image_status_t status;
	IMAGE_Get_Status(&status);
	const char *stored = "false";
	if (status.stored == true)
	{
		stored = "true";
	}

	char response[256];
	snprintf(response, sizeof(response),
		"{\"state\":\"%s\",\"received\":%u,\"total\":%u,\"stored\":%s,\"error\":\"%s\",\"error_stage\":\"%s\"}",
		states[status.state], (unsigned)status.received_bytes, (unsigned)EINK_FRAME_BYTES,
		stored, status.error, status.error_stage);
	return HTTP_Send_JSON(request, "200 OK", response);
}

/**
 * @brief 接收原生 RAW 或无损 RLE，保存成功后由显示任务异步刷新。
 */
static esp_err_t HTTP_Upload_callback(httpd_req_t *request)
{
	/**检查本次上传入口**/
	bool compressed = false;
	char content_type[48] = "";
	size_t type_length = httpd_req_get_hdr_value_len(request, "Content-Type");
	if (type_length >= sizeof(content_type))
	{
		return HTTP_Upload_Reject(request, "415 Unsupported Media Type", "不支持的图片传输格式");
	}
	if (type_length > 0)
	{
		httpd_req_get_hdr_value_str(request, "Content-Type", content_type, sizeof(content_type));
		if (strcmp(content_type, "application/x-eink-rle") == 0)
		{
			compressed = true;
		}
		else if (strcmp(content_type, "application/octet-stream") != 0)
		{
			return HTTP_Upload_Reject(request, "415 Unsupported Media Type", "不支持的图片传输格式");
		}
	}
	if ((compressed == false && request->content_len != EINK_FRAME_BYTES) ||
		(compressed == true && (request->content_len == 0 || request->content_len >= EINK_FRAME_BYTES)))
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "图片传输长度无效");
	}
	const TickType_t started = xTaskGetTickCount();
	esp_err_t ret = IMAGE_Begin_Upload();
	if (ret == ESP_ERR_INVALID_STATE)
	{
		return HTTP_Upload_Reject(request, "409 Conflict", "设备正在处理图片，请等待刷新完成");
	}
	if (ret != ESP_OK)
	{
		return HTTP_Upload_Reject(request, "503 Service Unavailable", "图片存储未就绪，请查看设备日志");
	}
	const TickType_t erase_ticks = xTaskGetTickCount() - started;

	/**按块接收并保存像素**/
	http_upload_times_t times = {0};
	ret = HTTP_Receive_Image(request, compressed, &times);
	if (ret == ESP_ERR_TIMEOUT)
	{
		return HTTP_Upload_Reject(request, "408 Request Timeout", "图片接收超时，请重新上传");
	}
	if (ret == ESP_ERR_INVALID_ARG || ret == ESP_ERR_INVALID_SIZE)
	{
		return HTTP_Upload_Reject(request, "400 Bad Request", "图片长度、压缩数据或色码无效");
	}
	if (ret != ESP_OK)
	{
		return HTTP_Upload_Reject(request, "500 Internal Server Error", "图片接收或保存失败，请查看设备日志");
	}

	/**提交整帧并通知显示任务**/
	ret = IMAGE_Finish_Upload();
	if (ret != ESP_OK)
	{
		return HTTP_Upload_Reject(request, "500 Internal Server Error", "写入图片保存标记失败");
	}
	return HTTP_Send_Transfer_Result(request, "202 Accepted", "图片已保存，正在准备刷新",
		&times, started, erase_ticks);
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
 * @brief 在热点启动后创建 HTTP 服务，注册网页、脚本和图片接口。
 *
 * @note 由 WIFI_EVENT_AP_START 事件调用一次，使用标准 HTTP 端口 80。
 */
void HTTP_Server_Init(void)
{
	/**创建 HTTP 服务**/
	httpd_handle_t server = NULL;
	httpd_config_t config = HTTPD_DEFAULT_CONFIG(); // 沿用 SDK 的任务栈和连接配置
	config.server_port = 80; // 浏览器直接输入 IP 时使用的 HTTP 端口
	config.recv_wait_timeout = 15; // 单次接收最多等待 15 秒，允许手机发送过程短暂停顿

	esp_err_t ret = httpd_start(&server, &config);
	if (ret != ESP_OK)
	{
		ESP_LOGE(TAG, "启动 HTTP 服务失败：%s", esp_err_to_name(ret));
		return;
	}

	/**注册页面和图片接口**/
	httpd_uri_t routes[] = {
		{.uri = "/", .method = HTTP_GET, .handler = HTTP_Index_callback},
		{.uri = "/app.js", .method = HTTP_GET, .handler = HTTP_Script_callback, .user_ctx = (void *)app_js_start},
		{.uri = "/image.js", .method = HTTP_GET, .handler = HTTP_Script_callback, .user_ctx = (void *)image_js_start},
		{.uri = "/api/status", .method = HTTP_GET, .handler = HTTP_Status_callback},
		{.uri = "/api/image", .method = HTTP_POST, .handler = HTTP_Upload_callback},
		{.uri = "/api/transfer-test", .method = HTTP_POST, .handler = HTTP_Transfer_Test_callback},
	};
	for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++)
	{
		ret = httpd_register_uri_handler(server, &routes[i]);
		if (ret != ESP_OK)
		{
			ESP_LOGE(TAG, "注册 HTTP 接口 %s 失败：%s", routes[i].uri, esp_err_to_name(ret));
			httpd_stop(server);
			return;
		}
	}

	ESP_LOGI(TAG, "HTTP 服务已启动：http://192.168.4.1，单次接收等待 %u 秒", (unsigned)config.recv_wait_timeout);
}

/**
 * @brief 读取一段 HTTP 请求体，统计实际字节和等待，失败时记录停止位置。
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
	else
	{
		const char *reason = "连接中断";
		if (received == HTTPD_SOCK_ERR_TIMEOUT)
		{
			reason = "等待超时";
		}
		ESP_LOGW(TAG, "%s 接收停止：%s，已接收 %u/%u 字节，本次等待 %u ms，累计接收等待 %u ms，SDK 返回 %d",
			request->uri, reason, (unsigned)times->received_bytes, (unsigned)request->content_len,
			(unsigned)(waited * portTICK_PERIOD_MS), (unsigned)(times->receive_ticks * portTICK_PERIOD_MS), received);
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
