#include "bsp_wifi_ap.h"

static const char *TAG = "WIFI_AP";

static esp_err_t WIFI_AP_Start(void);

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
		wifi_event_ap_staconnected_t *event = event_data;
		ESP_LOGI(TAG, "设备接入：" MACSTR "，AID=%d", MAC2STR(event->mac), event->aid);
	}
	else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) // 手机或电脑断开热点
	{
		wifi_event_ap_stadisconnected_t *event = event_data;
		ESP_LOGI(TAG, "设备断开：" MACSTR "，AID=%d，原因=%d",
				 MAC2STR(event->mac), event->aid, event->reason);
	}
}

/**
 * @brief 初始化网络接口和 Wi-Fi 驱动，启动 WPA2 热点及默认 DHCP 服务。
 *
 * @note 在 main 中完成 NVS 初始化后调用一次；热点参数集中在 bsp_wifi_ap.h。
 */
void WIFI_AP_Init(void)
{
	esp_err_t ret = WIFI_AP_Start();
	if (ret != ESP_OK)
	{
		ESP_LOGE(TAG, "AP 初始化失败：%s", esp_err_to_name(ret));
		return;
	}

	ESP_LOGI(TAG, "热点配置：SSID=%s，信道=%d，最多连接%d台设备",
			 WIFI_AP_SSID, WIFI_AP_CHANNEL, WIFI_AP_MAX_CONNECTIONS);
}

/**
 * @brief 配置默认网络接口、Wi-Fi 驱动和热点参数，启动 AP。
 *
 * @return 初始化或启动热点时的 SDK 错误码。
 */
static esp_err_t WIFI_AP_Start(void)
{
	/**网络接口与事件配置**/
	ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "初始化网络接口失败");
	ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "创建默认事件循环失败");
	/* 默认 AP 接口提供 192.168.4.1/24，并为接入设备分配地址。 */
	esp_netif_create_default_wifi_ap();

	/**Wi-Fi 驱动初始化**/
	wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT(); // 使用 SDK 默认驱动配置
	ESP_RETURN_ON_ERROR(esp_wifi_init(&init_config), TAG, "初始化 Wi-Fi 驱动失败");
	ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
												   WIFI_Event_callback, NULL),
						TAG, "注册热点事件回调失败");

	/**热点参数配置**/
	wifi_config_t ap_config = {
		.ap = {
			.ssid = WIFI_AP_SSID,					   // 手机和电脑看到的热点名称
			.ssid_len = strlen(WIFI_AP_SSID),		   // 热点名称的字节长度
			.password = WIFI_AP_PASSWORD,			   // WPA2 连接密码
			.channel = WIFI_AP_CHANNEL,				   // 2.4GHz 无线信道
			.max_connection = WIFI_AP_MAX_CONNECTIONS, // 同时接入的设备数量上限
			.authmode = WIFI_AUTH_WPA2_PSK,			   // 使用 WPA2-PSK 认证
		},
	};
	ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "设置 AP 模式失败");
	ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_config), TAG, "设置热点参数失败");
	ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "启动热点失败");

	return ESP_OK;
}
