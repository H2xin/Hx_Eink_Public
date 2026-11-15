#ifndef BSP_EINK_H
#define BSP_EINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* 2026-11-02 主控原理图：DC=GPIO1、RST=GPIO10；GPIO0 预留 ADC_BAT。 */
#define EINK_BUSY_GPIO GPIO_NUM_3
#define EINK_CS_GPIO GPIO_NUM_7
#define EINK_DC_GPIO GPIO_NUM_1
#define EINK_RST_GPIO GPIO_NUM_10
#define EINK_SDA_GPIO GPIO_NUM_6
#define EINK_CLK_GPIO GPIO_NUM_4

/* 横屏传输按每行 720 像素、480 行展开，每行 360 字节。 */
#define EINK_WIDTH 720
#define EINK_HEIGHT 480
#define EINK_FRAME_BYTES (EINK_WIDTH * EINK_HEIGHT / 2)
#define EINK_SPI_HOST SPI2_HOST
#define EINK_SPI_CLOCK_HZ (2 * 1000 * 1000)
#define EINK_BUFFER_BYTES 4096
#define EINK_BUSY_LEVEL 0
#define EINK_BUSY_TIMEOUT_MS 60000
#define EINK_STARTUP_TIMEOUT_MS 1500

/* 每像素四位，一个字节存放两个像素；色值与配套示例一致。 */
typedef enum
{
	EINK_COLOR_BLACK = 0x0,
	EINK_COLOR_WHITE = 0x1,
	EINK_COLOR_YELLOW = 0x2,
	EINK_COLOR_RED = 0x3,
	EINK_COLOR_BLUE = 0x5,
	EINK_COLOR_GREEN = 0x6,
} eink_color_t;

/* EINK_Init 在启动时调用一次；显示和休眠接口由 EINK_Task 单独调用。 */
void EINK_Init(void);
void EINK_Fill(eink_color_t color);
void EINK_Show_Bars(void);
bool EINK_Show_Image(const uint8_t *image, size_t length);
esp_err_t EINK_Get_Last_Error(void);
void EINK_Deep_Sleep(void);

#endif /* BSP_EINK_H */
