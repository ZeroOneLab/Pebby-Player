#ifndef SHELL_CFG_USER_H
#define SHELL_CFG_USER_H

#define SHELL_TASK_WHILE            1     /**< 使用 RTOS 任务轮询               */
#define SHELL_USING_CMD_EXPORT      1     /**< 使用 SHELL_EXPORT_CMD 导出命令   */
#define SHELL_USING_COMPANION       0     /**< 关闭伴生对象                     */
#define SHELL_USING_LOCK            1     /**< 启用锁（多任务安全）             */
#define SHELL_HISTORY_MAX_NUMBER    3     /**< 历史命令记录数量                 */
#define SHELL_PARAMETER_MAX_NUMBER  5     /**< 命令参数最大数量                 */
#define SHELL_PRINT_BUFFER          128   /**< 格式化输出缓冲大小（字节）       */
#define SHELL_SHOW_INFO             1     /**< 显示 banner 信息                 */
#define SHELL_CLS_WHEN_LOGIN        0     /**< 登录后清屏                       */
#define SHELL_QUICK_HELP            1     /**< 单击 Tab 直接出 help             */

/* ── 系统 tick（ms）── */
#include "os_svc.h"
#define SHELL_GET_TICK()            os_svc_get_tick_ms()

#endif /* SHELL_CFG_USER_H */
