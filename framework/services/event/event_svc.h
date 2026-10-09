#ifndef EVENT_SVC_H
#define EVENT_SVC_H

#include <stdint.h>
#include "event_types.h"

/**
 * @brief   事件回调函数原型
 * @param   [in] type:      触发的事件类型
 * @param   [in] data:      事件数据指针（可为 NULL）
 * @param   [in] size:      事件数据长度（字节）
 * @param   [in] user_data: 订阅时传入的用户数据
 * @retval  无
 * @note    回调在事件分发任务上下文中执行，应尽快返回，避免长时间阻塞。
 *          回调中可安全调用 event_svc_subscribe / event_svc_unsubscribe / event_svc_publish
 */
typedef void (*event_callback_t)(event_type_t type, const void *data, uint32_t size, void *user_data);

/* ====================================================================
 *  生命周期
 * ==================================================================== */

/**
 * @brief   初始化事件系统
 * @param   无
 * @retval  ERR_OK (0):     成功
 * @retval  ERR_NO_MEM (-4): 互斥锁/队列/任务创建失败
 * @note    重复调用安全，仅首次执行初始化。
 *          创建内部消息队列和事件分发任务，调用前需确保调度器已启动。
 */
int event_svc_init(void);

/* ====================================================================
 *  订阅管理
 * ==================================================================== */

/**
 * @brief   订阅事件
 * @param   [in] type:      事件类型
 * @param   [in] callback:  回调函数指针
 * @param   [in] user_data: 用户自定义数据（回调时透传，可为 NULL）
 * @retval  ERR_OK (0):      成功
 * @retval  ERR_NOT_READY (-6): 事件系统未初始化
 * @retval  ERR_BUSY (-3):   互斥锁获取失败
 * @retval  ERR_EXIST (-10): 重复订阅（相同 type + callback 已存在）
 * @retval  ERR_FULL (-8):   订阅列表已满
 * @note    callback 为 NULL 将触发 ASSERT 断言
 */
int event_svc_subscribe(event_type_t type, event_callback_t callback, void *user_data);

/**
 * @brief   取消订阅事件
 * @param   [in] type:     事件类型
 * @param   [in] callback: 回调函数指针
 * @retval  ERR_OK (0):      成功
 * @retval  ERR_NOT_READY (-6): 事件系统未初始化
 * @retval  ERR_BUSY (-3):   互斥锁获取失败
 * @retval  ERR_NOT_FOUND (-7): 未找到匹配的订阅
 * @note    callback 为 NULL 将触发 ASSERT 断言
 */
int event_svc_unsubscribe(event_type_t type, event_callback_t callback);

/* ====================================================================
 *  事件发布
 * ==================================================================== */

/**
 * @brief   发布事件（任务上下文）
 * @param   [in] type: 事件类型
 * @param   [in] data: 事件数据指针（可为 NULL）
 * @param   [in] size: 事件数据长度（字节，超过 CONFIG_EVENT_DATA_MAX_SIZE 将截断）
 * @retval  ERR_OK (0):      成功
 * @retval  ERR_NOT_READY (-6): 事件系统未初始化
 * @retval  ERR_FULL (-8):   事件队列已满
 * @note    异步非阻塞：将事件投递到消息队列后立即返回，回调在事件分发任务中异步执行。
 *          事件数据采用值拷贝，发布后调用者可立即释放/复用 data 缓冲区。
 *          禁止在 ISR 中调用本函数，ISR 中请使用 event_svc_publish_isr
 */
int event_svc_publish(event_type_t type, const void *data, uint32_t size);

/**
 * @brief   发布事件（中断上下文）
 * @param   [in] type: 事件类型
 * @param   [in] data: 事件数据指针（可为 NULL）
 * @param   [in] size: 事件数据长度（字节，超过 CONFIG_EVENT_DATA_MAX_SIZE 将截断）
 * @retval  ERR_OK (0):      成功
 * @retval  ERR_NOT_READY (-6): 事件系统未初始化
 * @retval  ERR_FULL (-8):   事件队列已满
 * @note    ISR 安全版本，通过 FreeRTOS ISR 专用 API 投递。
 *          事件数据采用值拷贝，ISR 返回后调用者可立即释放/复用 data 缓冲区。
 *          回调在事件分发任务中执行，不在 ISR 上下文中运行。
 */
int event_svc_publish_isr(event_type_t type, const void *data, uint32_t size);

#endif /* EVENT_SVC_H */
