#include "BAT.h"

/* 聚合物电池电量表。2.90 V 对应 0%，4.15 V 对应 100% */
/* 淘宝参考页为2.75V 和 4.25V 这里留一定的余量 可根据不通电池放电曲线拟定电压表*/
/* 表项为电池端电压，单位 mV。相邻标定点相差 20 个百分点。 */
static const uint16_t BAT_Curve[] = {
	2900, // 0%
	3650, // 20%
	3750, // 40%
	3850, // 60%
	4000, // 80%
	4150, // 100%
};

/**
 * @brief 按电池端电压查表并分段线性插值。
 *
 * @param[in] voltage_mv 电池端电压，单位 mV。
 *
 * @return 估算电量，范围 0～100%。
 * @note 由于开源版未做USB插入检测，故不作充电只增不减操作。
 */
uint8_t BAT_Calculate_Percent(int voltage_mv)
{

	float percent; // 按电压差折算的电量增量，单位百分点

	/**防止超出上限 下限 没接电池情况**/
	if (voltage_mv <= BAT_Curve[0])
	{
		return 0;
	}
	if (voltage_mv >= BAT_Curve[5])
	{
		return 100;
	}

	for (uint8_t i = 0; i < 5; i++) // 6 个标定点划分为 5 个区间
	{
		if (voltage_mv <= BAT_Curve[i + 1]) // 电压落在当前区间
		{
			percent = (float)(voltage_mv - BAT_Curve[i]) / (BAT_Curve[i + 1] - BAT_Curve[i]); // 计算分段内的百分比，电池向下取整更合理。故不用四舍五入
			return 20 * (percent + i);														  // 计算总量程的百分比
		}
	}

	return 100; // 高于表上限，按 100% 返回
}

/**
 * @brief 采样 GPIO0，按板上电阻分压还原电池电压并估算电量。
 *
 * @param[out] voltage_mv 电池端电压的有效输出地址，单位 mV。采样失败时保留原值。
 * @param[out] percent 估算电量的有效输出地址，单位 %。采样失败时保留原值。
 *
 * @note 在 ADC_Init 后由单一任务调用。
 */
void BAT_Read(int *voltage_mv, uint8_t *percent)
{
	int adc_mv = -1; // GPIO0 分压电压，单位 mV。负值表示未取得读数
	int battery_mv;	 // 分压还原后的电池端电压，单位 mV

	ADC_ReadVoltage(&adc_mv);
	if (adc_mv < 0) // 等到有效采样后再更新电压和电量
	{
		return;
	}

	/* 上臂 1000 kΩ，下臂 330 kΩ，ADC 前的 1 kΩ 串联电阻不参与分压。 */
	battery_mv = (adc_mv * (1000 + 330) + 330 / 2) / 330; // 四舍五入

	*voltage_mv = battery_mv;
	*percent = BAT_Calculate_Percent(battery_mv);
}
