#ifndef BSP_HTTP_H
#define BSP_HTTP_H

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "bsp_image.h"
#include "bsp_nvs.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_wifi.h"

#define HTTP_COMPRESSED_BYTES (8 * 1024)

typedef struct
{
	size_t used;
	size_t decoded;
	size_t pending;
	bool repeat;
	bool needs_value;
	uint8_t value;
} http_image_decoder_t;

typedef struct
{
	size_t received_bytes; // 本次实际接收的传输字节数，压缩帧按压缩后大小计数
	TickType_t receive_ticks;
	TickType_t write_ticks;
	TickType_t max_receive_ticks;
	uint32_t receive_calls;
	uint32_t slow_receive_calls;
} http_upload_times_t;

void HTTP_Server_Init(void);
void HTTP_Server_Stop(void);
void HTTP_Set_Battery_Percent(uint8_t percent);

#endif /* BSP_HTTP_H */
