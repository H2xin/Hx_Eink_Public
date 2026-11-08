#ifndef __MYSYS_H__
#define __MYSYS_H__

/* 主程序及 SYS 使用的公用接口。 */
#include <stdio.h>			   // 标准输出
#include "freertos/FreeRTOS.h" // FreeRTOS 基础定义
#include "freertos/task.h"	   // 任务创建与延时

/* 主程序使用的 BSP 接口。 */
#include "led.h"		 // 板载 LED
#include "eink.h"		 // JD7601 六色墨水屏
#include "bsp_image.h" // 图片存储与显示通知
#include "bsp_nvs.h"	 // NVS 底层初始化
#include "bsp_wifi_ap.h" // Wi-Fi AP 热点

/* 主程序使用的 Middleware 接口。 */
#include "eink_task.h" // 墨水屏显示任务

#endif
