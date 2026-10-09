/**
 * @file    eg800ak_gnss.h
 * @brief   EG800AK 模组内置 GNSS 定位传感器驱动
 *
 * 设计要点：
 *   - GNSS 是蜂窝模组的内置功能（AT 指令控制），因此复用同模组网络驱动
 *     已注册的 AT 通道（uart_ch），本驱动不重复注册新通道。
 *   - 所有 GNSS 操作（打开 → 等待定位 → 读取 → 关闭）在 read() 内一次性完成，
 *     init/deinit 为空实现 —— 避免 GNSS 常开耗电（传感器服务层只在 init 时
 *     打开、错误恢复时才 deinit，若把打开/关闭拆到 init/deinit 会导致 GNSS 常开）。
 *   - 定位为低频业务（默认周期 2 小时），read() 最长阻塞 FIX_TIMEOUT 等待定位，
 *     期间会阻塞传感器服务任务中其他传感器的读取（低频业务下可接受的取舍）。
 *
 * 使用示例：
 *   eg800ak_gnss_t gnss;
 *   eg800ak_gnss_create(&gnss, "eg800ak_gnss", <uart_ch>);
 *   sensor_dev_read(&gnss.base);
 *
 *   LOG_I("pos: %s, %s", gnss.latitude, gnss.longitude);
 *
 * @note    依赖蜂窝模组在线（编译期已约束）。
 *          定位成功才更新 latitude/longitude 字符串；失败保留上次成功值，
 *          从未定位则为空串（create 时已清零）。
 */

#ifndef EG800AK_GNSS_H
#define EG800AK_GNSS_H

#include "sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;        /**< 传感器基类                          */
    uint8_t           uart_ch;     /**< 复用网络驱动的 AT 通道号（不注册新通道） */
    char              latitude[16];  /**< 纬度字符串（十进制，如 "22.59401"） */
    char              longitude[16]; /**< 经度字符串（十进制，如 "113.86637"） */
} eg800ak_gnss_t;

/**
 * @brief   创建 GNSS 定位传感器实例并注册到设备表
 * @param   [out] dev:      实例指针
 * @param   [in]  name:     设备名称
 * @param   [in]  uart_ch:  AT 通道号（须与 LTE 驱动一致，复用其通道）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 * @note    不注册新 AT 通道；通道由 eg800ak_lte_create 完成初始化。
 *          DTR 休眠引脚由 LTE 驱动 _net_init 配置，本驱动仅复用。
 */
int eg800ak_gnss_create(eg800ak_gnss_t *dev, const char *name, uint8_t uart_ch);

#endif /* EG800AK_GNSS_H */
