/**
 * @file    wdt_svc.h
 * @brief   独立看门狗服务 —— 硬件启动、周期喂狗与可选任务监督
 *
 * 无注册任务时由 OS_PRIO_NORMAL 的喂狗任务自行续期，不检查业务任务进度。
 * 注册任务后，全部未超期才喂狗；判定任一超期后锁存停喂，直到硬件复位。
 * 超期任务名仅作复位前尽力日志，不跨复位保存。
 */

#ifndef WDT_SVC_H
#define WDT_SVC_H

#include <stdint.h>

/**
 * @brief   启动独立看门狗并创建周期喂狗任务
 * @param   无
 * @retval  ERR_OK             硬件启动及任务创建成功
 * @retval  ERR_PARAM          看门狗超时预算不足
 * @retval  ERR_NO_MEM         喂狗任务创建失败
 * @retval  ERR_WRONG_CONTEXT  从中断调用
 * @retval  其他               BSP 返回的错误码
 * @note    由单一启动任务在调度器运行后调用，不支持并行初始化。
 *          成功后重复调用安全；硬件启动尝试后失败不再重试，返回原错误。
 *          失败时 IWDG 可能已经启动且不可停止，调用方须终止正常启动，
 *          不能忽略错误继续运行。初始化前的引导过程不在保护范围内。
 */
int wdt_svc_init(void);

/**
 * @brief   注册一个需要监督的任务（可选）
 * @param   [in]  name:       静态任务名，服务仅引用不复制
 * @param   [in]  timeout_ms: 签到期限（ms，非零）
 * @param   [out] out_id:     注册句柄，失败时不写入
 * @retval  ERR_OK             成功
 * @retval  ERR_PARAM          参数无效
 * @retval  ERR_FULL           注册表已满
 * @retval  ERR_NOT_READY      已锁存停喂
 * @retval  ERR_WRONG_CONTEXT  从中断调用
 * @note    仅任务上下文；注册即开始计时，首个期限自注册时刻起算。
 *          可在服务初始化前注册。注册持续到复位，不支持注销；不要注册
 *          可正常永久阻塞或主动退出的任务，除非调用方已安排完整签到生命周期。
 */
int wdt_svc_register(const char *name, uint32_t timeout_ms, uint8_t *out_id);

/**
 * @brief   任务签到，刷新自身期限起点
 * @param   [in] id: 注册句柄
 * @retval  ERR_OK             成功
 * @retval  ERR_PARAM          句柄无效
 * @retval  ERR_NOT_READY      已判定超期并锁存停喂，签到不能解除
 * @retval  ERR_WRONG_CONTEXT  从中断调用
 * @note    仅任务上下文；期限由监督任务按喂狗周期检查，不是精确复位时刻。
 */
int wdt_svc_checkin(uint8_t id);

#endif /* WDT_SVC_H */
