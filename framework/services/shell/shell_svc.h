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

#endif /* SHELL_SVC_H */
