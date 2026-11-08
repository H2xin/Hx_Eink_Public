#ifndef BSP_WIFI_AP_H
#define BSP_WIFI_AP_H

#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "bsp_http.h"

#define WIFI_AP_SSID "EINK-AP"
#define WIFI_AP_PASSWORD "qwer123456"
#define WIFI_AP_CHANNEL 1
#define WIFI_AP_MAX_CONNECTIONS 2

void WIFI_AP_Init(void);

#endif /* BSP_WIFI_AP_H */
