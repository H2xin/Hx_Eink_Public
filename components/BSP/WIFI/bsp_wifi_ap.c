#include "bsp_wifi_ap.h"

static const char *TAG = "WIFI_AP";
static atomic_bool client_connected;
static atomic_bool client_seen; // 本次开放热点时是否已有设备接入
static TickType_t ap_started_at; // 开始等待首次连接时的系统 tick

/**
 * @brief 在默认事件任务中启动 HTTP 服务，并记录热点连接状态。
 */
static void WIFI_Event_callback(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
	if (event_id == WIFI_EVENT_AP_START) // 热点启动完成
	{
		ESP_LOGI(TAG, "热点已启动，IP：192.168.4.1");
		HTTP_Server_Init();
	}
	else if (event_id == WIFI_EVENT_AP_STACONNECTED) // 手机或电脑接入热点
	{
		client_connected = true;
		client_seen = true;
		wifi_event_ap_staconnected_t *event = event_data;
		ESP_LOGI(TAG, "设备接入：" MACSTR "，AID=%d", MAC2STR(event->mac), event->aid);
	}
	else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) // 手机或电脑断开热点
	{
		client_connected = false;
		wifi_event_ap_stadisconnected_t *event = event_data;
		ESP_LOGI(TAG, "设备断开：" MACSTR "，AID=%d，原因=%d",
				 MAC2STR(event->mac), event->aid, event->reason);
	}
}

/**
 * @brief 初始化网络接口和 Wi-Fi 驱动，启动无密码热点及默认 DHCP 服务。
 *
 * @note 在 main 中完成 NVS 初始化后调用一次；热点参数集中在 bsp_wifi_ap.h。
 */
void WIFI_AP_Init(void)
{
	/**网络接口与事件配置**/
	esp_netif_init();
	esp_event_loop_create_default();
	/* 默认 AP 接口提供 192.168.4.1/24，并为接入设备分配地址。 */
	esp_netif_create_default_wifi_ap();

	/**Wi-Fi 驱动初始化**/
	wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT(); // 使用 SDK 默认驱动配置
	esp_wifi_init(&init_config);
	esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, WIFI_Event_callback, NULL);

	/**热点参数配置**/
	wifi_config_t ap_config = {
		.ap = {
			.ssid = WIFI_AP_SSID,					   // 手机和电脑看到的热点名称
			.ssid_len = strlen(WIFI_AP_SSID),		   // 热点名称的字节长度
			.channel = WIFI_AP_CHANNEL,				   // 2.4GHz 无线信道
			.max_connection = WIFI_AP_MAX_CONNECTIONS, // 同时接入的设备数量上限
			.authmode = WIFI_AUTH_OPEN,				   // 开放热点，无需密码
		},
	};
	esp_wifi_set_mode(WIFI_MODE_AP);
	esp_wifi_set_config(WIFI_IF_AP, &ap_config);
	ap_started_at = xTaskGetTickCount();
	esp_wifi_start();

	ESP_LOGI(TAG, "热点配置：SSID=%s，信道=%d，最多连接%d台设备",
			 WIFI_AP_SSID, WIFI_AP_CHANNEL, WIFI_AP_MAX_CONNECTIONS);
}

/**
 * @brief 获取热点连接状态，区分断开和首次连接超时。
 */
wifi_ap_state_t WIFI_AP_Get_State(void)
{
	wifi_sta_list_t stations; // 驱动当前的热点连接列表
	esp_err_t ret = esp_wifi_ap_get_sta_list(&stations); // 当前连接查询结果

	if (ret == ESP_OK) // 直接读取连接列表，避免等待事件派发
	{
		if (stations.num > 0) // 手机或电脑仍连接热点
		{
			client_seen = true;
			return WIFI_AP_CONNECTED;
		}
	}
	else if (client_connected == true) // 暂时读不到列表时沿用已知连接状态
	{
		return WIFI_AP_CONNECTED;
	}

	if (client_seen == true) // 本轮连过的设备已全部断开
	{
		return WIFI_AP_DISCONNECTED;
	}
	if (xTaskGetTickCount() - ap_started_at >= pdMS_TO_TICKS(WIFI_AP_CONNECT_WINDOW_MS)) // 首次连接超时
	{
		return WIFI_AP_TIMEOUT;
	}
	return WIFI_AP_WAITING;
}

/**
 * @brief 停止热点与其网页服务，供电池休眠流程调用。
 */
void WIFI_AP_Stop(void)
{
	esp_wifi_stop();
	HTTP_Server_Stop();
}
