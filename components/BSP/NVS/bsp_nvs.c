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
		nvs_flash_erase(); // 擦除 NVS 中保存的全部数据
		ret = nvs_flash_init();				// 擦除后重新初始化 NVS 分区
	}
	ESP_ERROR_CHECK(ret);
}

/**
 * @brief 读取换图设置，默认开启摇晃切换休眠，关闭定时换图并预设一小时。
 */
void NVS_Get_Album_Schedule(album_schedule_t *schedule)
{
	nvs_handle_t handle;
	album_schedule_t saved;
	size_t length = sizeof(saved);

	*schedule = (album_schedule_t){.minutes = 60, .shake_enabled = 1};
	esp_err_t ret = nvs_open("eink_schedule", NVS_READONLY, &handle);
	if (ret == ESP_OK)
	{
		ret = nvs_get_blob(handle, "settings_v2", &saved, &length);
		if (ret == ESP_ERR_NVS_NOT_FOUND)
		{
			ret = nvs_get_blob(handle, "settings", &saved, &length);
			saved.shake_enabled = 1; // 旧记录在这个字节只有结构体填充
		}
		nvs_close(handle);
	}
	if (ret == ESP_OK && length == sizeof(saved) && saved.minutes > 0 &&
		saved.minutes <= ALBUM_SCHEDULE_MAX_MINUTES && saved.enabled <= 1 &&
		saved.random <= 1 && saved.shake_enabled <= 1)
	{
		*schedule = saved;
	}
	else if (ret != ESP_ERR_NVS_NOT_FOUND)
	{
		ESP_LOGW("NVS", "未恢复轮播设置，已使用默认值：%s", esp_err_to_name(ret));
	}
}

/**
 * @brief 一次提交间隔、顺序、定时开关和摇晃开关。
 */
bool NVS_Set_Album_Schedule(const album_schedule_t *schedule)
{
	nvs_handle_t handle;
	esp_err_t ret = nvs_open("eink_schedule", NVS_READWRITE, &handle);

	if (ret == ESP_OK)
	{
		ret = nvs_set_blob(handle, "settings_v2", schedule, sizeof(*schedule));
		if (ret == ESP_OK)
		{
			ret = nvs_commit(handle);
		}
		nvs_close(handle);
	}
	if (ret != ESP_OK)
	{
		ESP_LOGE("NVS", "轮播设置保存失败：%s", esp_err_to_name(ret));
	}
	return ret == ESP_OK;
}
