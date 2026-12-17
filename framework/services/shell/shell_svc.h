#ifndef SHELL_SVC_H
#define SHELL_SVC_H

#include <stdint.h>

/**
 * @brief   初始化 shell 服务
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_NO_MEM   互斥锁或任务创建失败
 */
int shell_svc_init(void);

/** 设置任务控制物理调试串口。USB 虚拟串口使用独立开关。 */
uint8_t shell_svc_uart_enabled(void);
int shell_svc_set_uart(uint8_t enabled);

#endif /* SHELL_SVC_H */
