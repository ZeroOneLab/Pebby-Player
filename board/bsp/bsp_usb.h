/**
 * @file    bsp_usb.h
 * @brief   USB 外设 BSP 接口（语义层：上电待命 / 断开 / 主机在线 / 设备状态）
 *
 * 对外只暴露语义接口：设备栈与寄存器细节收敛在实现内；
 * 换芯片仅替换实现，本接口不变；平台无对应能力时按“未支持/默认态”降级。
 */

#ifndef BSP_USB_H
#define BSP_USB_H

#include "error_code.h"

/**
 * @brief USB 设备协议状态（项目语义，与具体设备栈无关）
 */
typedef enum {
    BSP_USB_STATE_DISCONNECTED = 0, /**< 未连接（未枚举 / 已断开） */
    BSP_USB_STATE_ATTACHED     = 1, /**< 已连接（已收到总线复位）  */
    BSP_USB_STATE_POWERED      = 2, /**< 已上电                    */
    BSP_USB_STATE_SUSPENDED    = 3, /**< 总线挂起                  */
    BSP_USB_STATE_ADDRESSED    = 4, /**< 已分配地址                */
    BSP_USB_STATE_CONFIGURED   = 5, /**< 已配置（可正常通信）      */
} bsp_usb_state_t;

/**
 * @brief   初始化 USB 外设时钟和中断
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_BUSY     已初始化
 */
int bsp_usb_init(void);

/**
 * @brief   设备上电待命：接入总线并可被主机枚举（含强制重新枚举）
 * @param   无
 * @retval  ERR_OK       成功
 * @note    须在 bsp_usb_init 之后调用；开机已连线时主机也会重新枚举
 */
int bsp_usb_power_on(void);

/**
 * @brief   断电并从主机侧断开
 * @param   无
 * @retval  无
 * @note    主机侧设备消失；重新连接用 bsp_usb_power_on
 */
void bsp_usb_power_off(void);

/**
 * @brief   查询主机是否在总线上
 * @param   无
 * @retval  ERR_OK         主机在总线上（已枚举且未挂起）
 * @retval  ERR_NOT_READY  不在（未枚举或总线挂起）
 */
int bsp_usb_host_on_bus(void);

/**
 * @brief   查询 USB 设备协议状态
 * @param   [out] out_state: 设备协议状态（见 bsp_usb_state_t）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 */
int bsp_usb_get_device_state(bsp_usb_state_t *out_state);

#endif /* BSP_USB_H */
