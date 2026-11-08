#include "bsp_nvs.h"

/**
 * @brief 初始化 NVS，空间不足或版本不兼容时擦除后重新初始化。
 */
void nvs_init(void)
{
	esp_err_t ret = nvs_flash_init(); // 初始化 NVS 分区
	/* NVS 空间不足或数据版本不兼容时，清空旧数据后重新初始化。 */
	if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
		ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
	{
		ESP_ERROR_CHECK(nvs_flash_erase()); // 擦除 NVS 中保存的全部数据
		ret = nvs_flash_init();				// 擦除后重新初始化 NVS 分区
	}
	ESP_ERROR_CHECK(ret);
}


