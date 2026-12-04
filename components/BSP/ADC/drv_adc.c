#include "drv_adc.h"

static const char *TAG = "adc";
static adc_oneshot_unit_handle_t ADC_Handle;
static adc_cali_handle_t ADC_Cali_Handle;

/**
 * @brief 初始化 GPIO0 的 ADC1 单次采样及电压校准。
 *
 * @note 上电调用一次。
 */
void ADC_Init(void)
{
	adc_oneshot_unit_handle_t handle; // 初始化完成后交给采样接口的 ADC1 句柄
	esp_err_t ret;                     // SDK 资源创建返回值

	/* ADC1 单次采样资源。 */
	const adc_oneshot_unit_init_cfg_t unit_config = {
		.unit_id = ADC_UNIT_1,			  // GPIO0 属于 ADC1
		.ulp_mode = ADC_ULP_MODE_DISABLE, // 使用 CPU 发起单次采样
	};
	/* 电池电压 4.15 V 时，GPIO0 的分压约为 1.03 V。 */
	const adc_oneshot_chan_cfg_t channel_config = {
		.atten = ADC_ATTEN_DB_6,	 // 6 dB，覆盖 0～1300 mV 校准范围
		.bitwidth = ADC_BITWIDTH_12, // 原始码值范围为 0～4095
	};
	/* 使用芯片校准参数将原始码值换算为 mV。 */
	const adc_cali_curve_fitting_config_t cali_config = {
		.unit_id = ADC_UNIT_1,				 // 校准 ADC1
		.chan = ADC_BAT_CHANNEL,			 // GPIO0 电池采样通道
		.atten = channel_config.atten,		 // 与采样通道一致
		.bitwidth = channel_config.bitwidth, // 与采样通道一致
	};

	ret = adc_oneshot_new_unit(&unit_config, &handle);
	if (ret != ESP_OK) // 无法创建 ADC1 时停止初始化
	{
		ESP_LOGE(TAG, "ADC1 资源创建失败：%s", esp_err_to_name(ret));
		return;
	}

	adc_oneshot_config_channel(handle, ADC_BAT_CHANNEL, &channel_config);
	ret = adc_cali_create_scheme_curve_fitting(&cali_config, &ADC_Cali_Handle);
	if (ret != ESP_OK) // 校准资源不可用时保留未就绪状态
	{
		ESP_LOGE(TAG, "GPIO0 ADC 校准创建失败：%s", esp_err_to_name(ret));
		return;
	}
	ADC_Handle = handle; // 通道和校准均就绪后提供给采样接口
}

/**
 * @brief 多次采样取平均，换算为 GPIO0 上的校准电压。
 *
 * @param[out] voltage_mv 引脚电压的有效输出地址，单位 mV。失败时保留原值。
 *
 * @note 在 ADC_Init 后由单一任务调用。
 */
void ADC_ReadVoltage(int *voltage_mv)
{
	int raw;                    // 单次采样的 12 位原始码值
	int raw_sum = 0;            // 本组原始码值的累加和
	int raw_average;            // 四舍五入后的平均码值
	esp_err_t ret;               // SDK 单次采样返回值

	/**原始码值采样**/
	for (uint8_t i = 0; i < 16; i++) // 采集 16 次原始码值
	{
		ret = adc_oneshot_read(ADC_Handle, ADC_BAT_CHANNEL, &raw);
		if (ret != ESP_OK) // 采样失败时保留调用者原值
		{
			ESP_LOGW(TAG, "GPIO0 ADC 读取失败：%s", esp_err_to_name(ret));
			return;
		}
		raw_sum += raw;
	}

	/**校准电压换算**/
	raw_average = (raw_sum + 8) / 16; // 16 次采样取平均，加 8 做四舍五入
	adc_cali_raw_to_voltage(ADC_Cali_Handle, raw_average, voltage_mv);
}
