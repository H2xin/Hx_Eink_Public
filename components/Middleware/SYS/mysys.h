#ifndef __MYSYS_H__
#define __MYSYS_H__

#define Power_USB 1 // USB 供电版本
#define Power_BAT 2 // 电池供电版本
#ifndef Eink_Version
#define Eink_Version Power_USB // 开源模块版默认 USB 供电
#endif

#define KEY_TEST_MODE 1 // 上电只运行震动开关测试，设为 0 恢复正常启动

/* 主程序及 SYS 使用的公用接口。 */
#include "freertos/FreeRTOS.h" // FreeRTOS 基础定义
#include "freertos/task.h"	   // 任务创建与延时

/* 主程序使用的 BSP 接口。 */
#include "key.h"		 // 震动开关测试
#include "led.h"		 // 板载 LED
#include "eink.h"		 // 六色墨水屏
#include "bsp_image.h"	 // 图片存储与显示通知
#include "bsp_nvs.h"	 // NVS 底层初始化
#include "bsp_wifi_ap.h" // Wi-Fi AP 热点
#include "drv_adc.h"     // 电池电压采样初始化

/* 主程序使用的 Middleware 接口。 */
#include "eink_task.h" // 墨水屏显示任务
#include "power.h"     // 热点管理和定时唤醒任务
#include "sensor.h"    // 电池电压采集任务

#endif
