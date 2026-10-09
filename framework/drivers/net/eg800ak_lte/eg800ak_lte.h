/**
 * @file    eg800ak_lte.h
 * @brief   EG800AK LTE 网络驱动
 */

#ifndef EG800AK_LTE_H
#define EG800AK_LTE_H

#include <stdint.h>
#include "net_dev.h"

/* ================================================================
 *  EG800AK LTE 设备结构体（继承 net_dev_base_t）
 * ================================================================ */

/** @brief EG800AK LTE 设备——继承 net_dev_base_t */
typedef struct {
    net_dev_base_t  base;       /**< 基类（必须为第一个成员）     */
    uint8_t         uart_ch;    /**< AT 串口通道号               */
    char            iccid[24];  /**< SIM 卡 ICCID               */

    /* ── 低功耗 PM（驱动私有，跨设备无公共语义）── */
    struct {
        uint8_t     sleeping;       /**< 当前是否已拉低 DTR 休眠       */
        uint8_t     busy_count;     /**< 正在使用模组的操作数          */
        uint32_t    last_active;    /**< 最近活跃 tick（ms）          */
        uint32_t    idle_timeout;   /**< 空闲休眠超时（ms），0=不自动休眠 */
    } pm;
} eg800ak_lte_t;

typedef net_dev_mqtt_msg_t eg800ak_lte_mqtt_msg_t;

/* ================================================================
 *  虚表实例导出（供 net.h 基类 dispatch 使用）
 * ================================================================ */

extern const net_dev_ops_t           g_eg800ak_lte_net_dev_ops; /**< LTE 核心操作虚表     */
extern const net_dev_mqtt_ops_t      g_eg800ak_lte_mqtt_ops;     /**< LTE MQTT 能力虚表    */
extern const net_dev_http_ops_t      g_eg800ak_lte_http_ops;     /**< LTE HTTP(S) 能力虚表 */
extern const net_dev_cellular_ops_t  g_eg800ak_lte_cellular_ops; /**< LTE 蜂窝身份虚表    */

/* ================================================================
 *  公共 API——net 层统一接口
 * ================================================================ */

/**
 * @brief   创建 EG800AK 4G 蜂窝模组网络设备实例
 * @param   [in] dev:            实例指针
 * @param   [in] name:           设备名称
 * @param   [in] uart_ch:        AT 指令 UART 通道
 * @param   [in] idle_timeout_ms: 空闲休眠超时（ms，0=不休眠）
 * @param   [in] recv_buf:       AT 接收缓冲区
 * @param   [in] recv_buf_size:   AT 接收缓冲区大小
 * @retval  ERR_OK:   成功
 * @retval  ERR_FULL: 注册表已满
 */
int eg800ak_lte_create(eg800ak_lte_t *dev, const char *name, uint8_t uart_ch,
                       uint32_t idle_timeout_ms,
                       uint8_t *recv_buf, uint16_t recv_buf_size);

#endif
