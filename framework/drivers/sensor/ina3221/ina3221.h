/**
 * @file    ina3221.h
 * @brief   INA3221 单通道电压/电流监测驱动（I2C）
 *
 * 设计（最小单元模型）：一个 INA3221 芯片拆解为 3 个独立通道实例，
 * 每个实例 = 一个「电压 + 电流」测量通道，注册为一个传感器。
 * 应用层只关心"第 N 个功率通道"，不感知芯片型号 —— 换芯片只改
 * 创建方式与驱动本身。
 *
 * INA3221 特性：
 *   - 总线电压测量范围：0 ~ 26 V，分辨率 8 mV
 *   - 分流电压测量范围：±163.8 mV，分辨率 40 μV
 *   - 电流 = 分流电压 / 采样电阻
 *   - 支持单次触发或连续转换模式
 *
 * 注意（同芯片多实例共享硬件）：
 *   - 各通道实例写同一配置寄存器（幂等，重复写无害）
 *   - deinit 不做整芯片掉电（会连带影响同芯片其他通道），保持连续转换
 *
 * 使用示例：
 *   ina3221_ch_t ch1, ch2, ch3;              // 同一颗芯片的三个通道
 *   ina3221_ch_create(&ch1, "power_ch1", 0, 0x40,
 *                     &(ina3221_ch_cfg_t){.phys_ch = 1, .shunt_mohm = 100.0f});
 *   ina3221_ch_create(&ch2, "power_ch2", 0, 0x40,
 *                     &(ina3221_ch_cfg_t){.phys_ch = 2, .shunt_mohm = 100.0f});
 *   ina3221_ch_create(&ch3, "power_ch3", 0, 0x40,
 *                     &(ina3221_ch_cfg_t){.phys_ch = 3, .shunt_mohm = 100.0f});
 *
 *   sensor_dev_read(&ch1.base);
 *   float v, i;
 *   sensor_dev_channel_get(&ch1.base, SENSOR_DEV_CHAN_VOLTAGE, &v);
 *   sensor_dev_channel_get(&ch1.base, SENSOR_DEV_CHAN_CURRENT, &i);
 */

#ifndef INA3221_H
#define INA3221_H

#include "sensor_dev.h"

/** @brief INA3221 可用的 I2C 地址（7 位） */
#define INA3221_ADDR_0      0x40    /**< A0 = GND                     */
#define INA3221_ADDR_1      0x41    /**< A0 = VS                      */
#define INA3221_ADDR_2      0x42    /**< A0 = SDA                     */
#define INA3221_ADDR_3      0x43    /**< A0 = SCL                     */

/** @brief INA3221 配置寄存器位定义（寄存器 0x00，与 TI 手册 SBOS576C 一致）    */
#define INA3221_CONFIG_RST          0x8000  /**< bit15   软件复位（自清除）              */

/* 通道使能 [14:12] */
#define INA3221_CH1_EN              0x4000  /**< bit14   通道 1 使能                     */
#define INA3221_CH2_EN              0x2000  /**< bit13   通道 2 使能                     */
#define INA3221_CH3_EN              0x1000  /**< bit12   通道 3 使能                     */
#define INA3221_CH_ALL              (INA3221_CH1_EN | INA3221_CH2_EN | INA3221_CH3_EN)

/* 平均模式 [11:9] */
#define INA3221_AVG_1               0x0000  /**< 000     1 次采样                       */
#define INA3221_AVG_4               0x0200  /**< 001     4 次平均                       */
#define INA3221_AVG_16              0x0400  /**< 010     16 次平均                      */
#define INA3221_AVG_64              0x0600  /**< 011     64 次平均                      */
#define INA3221_AVG_128             0x0800  /**< 100     128 次平均                     */
#define INA3221_AVG_256             0x0A00  /**< 101     256 次平均                     */
#define INA3221_AVG_512             0x0C00  /**< 110     512 次平均                     */
#define INA3221_AVG_1024            0x0E00  /**< 111     1024 次平均                    */

/* 总线电压转换时间 [8:6] */
#define INA3221_VBUS_CT_140US       0x0000  /**< 000     140 μs                         */
#define INA3221_VBUS_CT_204US       0x0040  /**< 001     204 μs                         */
#define INA3221_VBUS_CT_332US       0x0080  /**< 010     332 μs                         */
#define INA3221_VBUS_CT_588US       0x00C0  /**< 011     588 μs                         */
#define INA3221_VBUS_CT_1100US      0x0100  /**< 100     1.1 ms                         */
#define INA3221_VBUS_CT_2116US      0x0140  /**< 101     2.116 ms                       */
#define INA3221_VBUS_CT_4156US      0x0180  /**< 110     4.156 ms                       */
#define INA3221_VBUS_CT_8244US      0x01C0  /**< 111     8.244 ms                       */

/* 分流电压转换时间 [5:3] */
#define INA3221_SHUNT_CT_140US      0x0000  /**< 000     140 μs                         */
#define INA3221_SHUNT_CT_204US      0x0008  /**< 001     204 μs                         */
#define INA3221_SHUNT_CT_332US      0x0010  /**< 010     332 μs                         */
#define INA3221_SHUNT_CT_588US      0x0018  /**< 011     588 μs                         */
#define INA3221_SHUNT_CT_1100US     0x0020  /**< 100     1.1 ms                         */
#define INA3221_SHUNT_CT_2116US     0x0028  /**< 101     2.116 ms                       */
#define INA3221_SHUNT_CT_4156US     0x0030  /**< 110     4.156 ms                       */
#define INA3221_SHUNT_CT_8244US     0x0038  /**< 111     8.244 ms                       */

/* 工作模式 [2:0] */
#define INA3221_MODE_POWERDOWN      0x0000  /**< 000     掉电                           */
#define INA3221_MODE_SHUNT_TRIG     0x0001  /**< 001     分流电压，单次触发              */
#define INA3221_MODE_BUS_TRIG       0x0002  /**< 010     总线电压，单次触发              */
#define INA3221_MODE_SHUNT_BUS_TRIG 0x0003  /**< 011     分流+总线，单次触发             */
#define INA3221_MODE_POWERDOWN2     0x0004  /**< 100     掉电（保留）                    */
#define INA3221_MODE_SHUNT_CONT     0x0005  /**< 101     分流电压，连续转换              */
#define INA3221_MODE_BUS_CONT       0x0006  /**< 110     总线电压，连续转换              */
#define INA3221_MODE_SHUNT_BUS_CONT 0x0007  /**< 111     分流+总线，连续转换             */

/** @brief 单通道创建配置（外部可控，不再驱动内部写死） */
typedef struct {
    uint8_t  phys_ch;     /**< 物理通道 1~3                              */
    uint16_t config;      /**< 配置寄存器值；0 = 使用 INA3221_CONFIG_DEFAULT */
    float    shunt_mohm;  /**< 本通道采样电阻（mΩ）                        */
} ina3221_ch_cfg_t;

typedef struct {
    sensor_dev_base_t base;       /**< 传感器基类（虚表） */
    uint8_t           i2c_ch;     /**< I2C 通道号         */
    uint8_t           addr;       /**< 7 位 I2C 地址      */
    uint8_t           phys_ch;    /**< 物理通道 1~3       */
    uint16_t          config;     /**< 配置寄存器值        */
    float             shunt_mohm; /**< 本通道采样电阻（mΩ） */
    float             voltage;    /**< 最近总线电压（V）   */
    float             current;    /**< 最近电流（mA）      */
} ina3221_ch_t;

/**
 * @brief   创建 INA3221 单通道传感器实例（一个实例 = 一个电压/电流通道）
 * @param   [out] dev:   实例指针
 * @param   [in]  name:  传感器注册名（建议通用名，如 "power_ch1"）
 * @param   [in]  i2c_ch: I2C 通道号
 * @param   [in]  addr:   7 位 I2C 地址（0x40 ~ 0x43）
 * @param   [in]  cfg:    单通道配置；NULL = 使用 INA3221_CH_CFG_DEFAULT，
 *                        其中 config 为 0 时回退 INA3221_CONFIG_DEFAULT
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（phys_ch 越界等）
 * @retval  ERR_FULL:   注册表已满
 * @note    同一颗芯片的多个通道实例写同一配置寄存器（幂等，末次生效）；
 *          实际使用中各通道应传同一 config 值。deinit 不掉电，
 *          避免连带影响同芯片其他通道实例。
 */
int ina3221_ch_create(ina3221_ch_t *dev, const char *name,
                      uint8_t i2c_ch, uint8_t addr,
                      const ina3221_ch_cfg_t *cfg);

#endif
