/**
 * @file    mpu6500.h
 * @brief   MPU6500 六轴惯性测量单元驱动（I2C）
 *
 * 支持 3 轴加速度计 + 3 轴陀螺仪同步读取。
 * 每次 sensor_dev_read() 触发一次 14 字节寄存器突发读取。
 *
 * MPU6500 特性：
 *   - 加速度计量程：±2/4/8/16 g
 *   - 陀螺仪量程：±250/500/1000/2000 °/s
 *   - 内置 16 位 ADC
 *   - 可配置 DLPF 数字低通滤波
 *
 * 使用示例（默认配置）：
 *   mpu6500_t imu;
 *   mpu6500_create(&imu, "mpu6500", 0, 0x68, NULL);
 *   sensor_dev_read(&imu.base);
 *
 *   float ax, ay, az, gx, gy, gz;
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_ACCEL_X, &ax);
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_ACCEL_Y, &ay);
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_ACCEL_Z, &az);
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_GYRO_X,  &gx);
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_GYRO_Y,  &gy);
 *   sensor_dev_channel_get(&imu.base, SENSOR_DEV_CHAN_GYRO_Z,  &gz);
 */

#ifndef MPU6500_H
#define MPU6500_H

#include "sensor_dev.h"

/** @brief MPU6500 I2C 地址（7 位） */
#define MPU6500_ADDR_0      0x68    /**< AD0 = GND */
#define MPU6500_ADDR_1      0x69    /**< AD0 = VCC */

/** @brief 加速度计满量程选择（ACCEL_CONFIG [4:3]） */
#define MPU6500_ACCEL_FS_2G     0   /**< ±2g,  灵敏度 16384 LSB/g */
#define MPU6500_ACCEL_FS_4G     1   /**< ±4g,  灵敏度 8192 LSB/g  */
#define MPU6500_ACCEL_FS_8G     2   /**< ±8g,  灵敏度 4096 LSB/g  */
#define MPU6500_ACCEL_FS_16G    3   /**< ±16g, 灵敏度 2048 LSB/g  */

/** @brief 陀螺仪满量程选择（GYRO_CONFIG [4:3]） */
#define MPU6500_GYRO_FS_250     0   /**< ±250°/s,  灵敏度 131.0 LSB/°/s */
#define MPU6500_GYRO_FS_500     1   /**< ±500°/s,  灵敏度 65.5 LSB/°/s  */
#define MPU6500_GYRO_FS_1000    2   /**< ±1000°/s, 灵敏度 32.8 LSB/°/s  */
#define MPU6500_GYRO_FS_2000    3   /**< ±2000°/s, 灵敏度 16.4 LSB/°/s  */

/** @brief DLPF 低通滤波配置（CONFIG [2:0]，带宽 = 陀螺仪 / 加速度计）
 *
 * 选型原则：DLPF 带宽应 ≤ 输出速率的 1/2（奈奎斯特），防止混叠。
 *           例：50Hz 输出 → 选 MPU6500_DLPF_20HZ（20Hz ≤ 25Hz）
 */
#define MPU6500_DLPF_250HZ      0   /**< 陀螺 256Hz / 加计 260Hz，延迟 0.97ms    */
#define MPU6500_DLPF_184HZ      1   /**< 陀螺 188Hz / 加计 184Hz，延迟 2.9ms     */
#define MPU6500_DLPF_92HZ       2   /**< 陀螺 98Hz  / 加计 94Hz， 延迟 3.9ms     */
#define MPU6500_DLPF_41HZ       3   /**< 陀螺 42Hz  / 加计 44Hz， 延迟 5.9ms     */
#define MPU6500_DLPF_20HZ       4   /**< 陀螺 20Hz  / 加计 21Hz， 延迟 9.9ms     */
#define MPU6500_DLPF_10HZ       5   /**< 陀螺 10Hz  / 加计 10Hz， 延迟 17.85ms   */
#define MPU6500_DLPF_5HZ        6   /**< 陀螺 5Hz   / 加计 5Hz，  延迟 33.48ms   */

typedef struct {
    uint8_t accel_fs;     /**< 加速度计量程，见 MPU6500_ACCEL_FS_xx    */
    uint8_t gyro_fs;      /**< 陀螺仪量程，见 MPU6500_GYRO_FS_xx      */
    uint8_t dlpf_cfg;     /**< DLPF 配置，见 MPU6500_DLPF_xx          */
    uint8_t smplrt_div;   /**< 采样率分频器，输出 = 1kHz/(1+div)       */
} mpu6500_config_t;

typedef struct {
    sensor_dev_base_t base;
    uint8_t           i2c_ch;       /**< I2C 通道号                       */
    uint8_t           addr;         /**< 7 位 I2C 地址                    */
    uint8_t           accel_fs;     /**< 加速度计量程配置                  */
    uint8_t           gyro_fs;      /**< 陀螺仪量程配置                    */
    uint8_t           dlpf_cfg;     /**< DLPF 配置                        */
    uint8_t           smplrt_div;   /**< 采样率分频器                      */
    float             accel[3];     /**< 加速度 X/Y/Z（m/s²）             */
    float             gyro[3];      /**< 角速度 X/Y/Z（°/s）              */
    float             accel_sens;   /**< 加速度灵敏度（LSB/g）             */
    float             gyro_sens;    /**< 陀螺仪灵敏度（LSB/°/s）           */
} mpu6500_t;

/** @brief 默认配置：±8g、±1000°/s、DLPF 20Hz、输出 50Hz（SMPLRT_DIV=19）
 *
 *   输出速率 = 1kHz / (1 + 19) = 50Hz
 *   DLPF 20Hz ≤ 25Hz（50Hz 的奈奎斯特频率），无混叠。
 */
#define MPU6500_CONFIG_DEFAULT { \
    .accel_fs   = MPU6500_ACCEL_FS_8G,   \
    .gyro_fs    = MPU6500_GYRO_FS_1000,  \
    .dlpf_cfg   = MPU6500_DLPF_20HZ,    \
    .smplrt_div = 19,                    \
}

/**
 * @brief   创建 MPU6500 传感器实例
 * @param   [out] dev:   实例指针
 * @param   [in]  name:  设备名称
 * @param   [in]  i2c_ch: I2C 通道号
 * @param   [in]  addr:   7 位 I2C 地址（0x68 或 0x69）
 * @param   [in]  cfg:   传感器配置，传 NULL 使用默认值
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int mpu6500_create(mpu6500_t *dev, const char *name,
                   uint8_t i2c_ch, uint8_t addr,
                   const mpu6500_config_t *cfg);

#endif
