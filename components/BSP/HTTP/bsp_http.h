#ifndef BSP_HTTP_H
#define BSP_HTTP_H

#include <stdio.h>
#include "bsp_image.h"
#include "esp_http_server.h"
#include "esp_log.h"

#define HTTP_COMPRESSED_BYTES 2048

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
	TickType_t receive_ticks;
	TickType_t write_ticks;
} http_upload_times_t;

void HTTP_Server_Init(void);

#endif /* BSP_HTTP_H */
