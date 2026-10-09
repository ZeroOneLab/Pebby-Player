/**
 * @file    wdt_svc.h
 * @brief   独立看门狗服务 —— IWDG 硬件初始化 + 监督式喂狗任务
 *
 * 职责：
 *   - 启动 IWDG 硬件（超时后不可软件停止）
 *   - 创建 OS 任务，按 bsp 查询超时的一半间隔喂狗
 *   - 监督式喂狗：注册任务须在各自期限内签到，全部按期才喂狗；
 *     未注册任何任务时保持无条件喂狗
 *
 * 安全设计：
 *   - OS_PRIO_NORMAL，与其他业务任务同级
 *   - 任一注册任务超期 → 停止喂狗 → 硬件复位，复位原因日志可定位任务
 *   - IWDG 一旦启动无法软件停止，超时 → 硬件复位 → Bootloader 接管
 */

#ifndef WDT_SVC_H
#define WDT_SVC_H

#include <stdint.h>

/**
 * @brief   初始化看门狗服务：启动 IWDG + 创建喂狗任务
 * @param   无
 * @retval  ERR_OK:      成功
 * @retval  ERR_PARAM:   看门狗超时配置错误
 * @retval  ERR_NO_MEM:  任务创建失败
 * @note    重复调用安全。IWDG 一旦启动无法软件停止，仅应在系统初始化早期调用一次。
 */
int wdt_svc_init(void);

/**
 * @brief   注册一个需要监督的任务
 * @param   [in]  name:       任务名（静态字符串，仅引用不复制，用于超期日志）
 * @param   [in]  timeout_ms: 签到期限（任务须在期限内至少调用一次签到）
 * @param   [out] out_id:     注册句柄（供签到使用）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效（name 为空 / 期限为 0 / 输出指针为空）
 * @retval  ERR_FULL     注册表已满
 * @note    建议在任务创建前（初始化期）注册；注册即开始计时，首个期限自注册时刻起算。
 */
int wdt_svc_register(const char *name, uint32_t timeout_ms, uint8_t *out_id);

/**
 * @brief   任务签到（在自身期限内周期调用）
 * @param   [in] id: 注册句柄
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    句柄无效
 */
int wdt_svc_checkin(uint8_t id);

#endif /* WDT_SVC_H */
