#ifndef BSP_WIFI_AP_H
#define BSP_WIFI_AP_H

#include <string.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "bsp_http.h"

#define WIFI_AP_SSID "Hx_Eink"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CONNECTIONS 1
#define WIFI_AP_CONNECT_WINDOW_MS 90000

typedef enum
{
	WIFI_AP_WAITING,
	WIFI_AP_CONNECTED,
	WIFI_AP_DISCONNECTED,
	WIFI_AP_TIMEOUT,
} wifi_ap_state_t;

void WIFI_AP_Init(void);
void WIFI_AP_Stop(void);
wifi_ap_state_t WIFI_AP_Get_State(void);

#endif /* BSP_WIFI_AP_H */
