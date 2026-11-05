#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdint.h>

/**
 * @brief   创建应用主任务并启动 RTOS 调度器（通常不返回）
 * @param   无
 * @retval  无
 */
void app_main(void);

/**
 * @brief   串行化 UI 读卡器开关与 USB 启停
 * @param   [in] enabled: 0=关闭读卡器，非 0=打开
 * @retval  ERR_OK/ERR_NOT_READY/ERR_BUSY，或 usb_msc_svc_set_enabled 的错误
 * @note    仅在 APP_USB_MSC_EN 下有效；USB 未启动或主机未配置时拒绝打开。
 */
int app_usb_reader_set(uint8_t enabled);

#endif
