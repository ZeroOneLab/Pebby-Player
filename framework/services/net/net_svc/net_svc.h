/**
 * @file    net_svc.h
 * @brief   网络链路服务 —— 物理链路真相源 + 变化通知 + 恢复入口
 *
 * 只对物理链路负责，不碰协议会话：
 *   1) 按周期向驱动查链路真实状态，并归一成 net_svc_link_t
 *   2) 链路判定变化时回调通知上层
 *   3) 提供唯一的恢复入口 net_svc_request_recover()
 *
 * 所有权：
 *   - 单实例；链路状态只有本模块写，上层只读 net_svc_get_info() 快照
 *   - 上层的链路判定一律问 net_svc_is_linked()，不读驱动结构体
 *   - MQTT / HTTP 等协议服务不进本模块：会话是否在线由各自查询
 *
 * 线程模型：
 *   - init / start 在装配点调用，start 立即返回，状态由回调上报
 *   - 回调在服务任务上下文执行，实现不得阻塞
 *   - 快照查询接口可在任意任务调用
 */

#ifndef NET_SVC_H
#define NET_SVC_H

#include <stdint.h>

#include "net_dev.h"

/* ================================================================
 *  容量概念
 * ================================================================ */

#define NET_SVC_TASK_STACK_WORDS    256u    /**< 服务任务栈深度（字）      */
#define NET_SVC_STOP_WAIT_MS        3000u   /**< stop 等待任务收尾上限（ms）*/
#define NET_SVC_RECOVER_SETTLE_MS   200u    /**< 重入网后等待链路稳定的时间 */

/* ================================================================
 *  枚举
 * ================================================================ */

/** @brief 链路语义（对上层暴露的唯一链路判定）
 *  @note  驱动原始状态不出本模块：需要区分的情形都归到这里 */
typedef enum {
    NET_SVC_LINK_DOWN = 0,  /**< 未入网 / 已掉线：不可联网            */
    NET_SVC_LINK_NO_IP,     /**< 已关联但未取得 IP：仍不可联网        */
    NET_SVC_LINK_READY,     /**< 链路就绪：有 IP，可建协议会话        */
    NET_SVC_LINK_MODEM_ERR, /**< 模组无响应：AT 通讯失败，查硬件       */
} net_svc_link_t;

/** @brief 链路变化事件（仅在判定结果变化时回调） */
typedef enum {
    NET_SVC_EV_LINK_UP = 0, /**< 变为就绪                            */
    NET_SVC_EV_LINK_DOWN,   /**< 变为不可用（断开或无 IP）            */
} net_svc_ev_t;

/* ================================================================
 *  类型
 * ================================================================ */

/** @brief 链路快照（一次取全，避免多个 getter） */
typedef struct {
    net_svc_link_t  link;       /**< 链路语义（唯一判定依据）         */
    char            ip[16];     /**< 本机 IP；无则空串                */
    int16_t         rssi_dbm;   /**< 信号强度(dBm)；0 = 未取到        */
} net_svc_info_t;

/** @brief 链路变化通知
 *  @param  [in] ev:   新链路事件
 *  @param  [in] user: 透传
 *  @note   在服务任务上下文执行，不得阻塞
 */
typedef void (*net_svc_event_fn)(net_svc_ev_t ev, void *user);

/** @brief 初始化配置 */
typedef struct {
    net_dev_base_t  *dev;       /**< 已创建的设备实例（静态生命周期）   */
    uint32_t         period_ms; /**< 巡检周期（ms），0 = 取缺省值       */
    net_svc_event_fn on_event;  /**< 链路变化回调，可 NULL             */
    void            *user;      /**< 回调透传                          */
} net_svc_cfg_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   初始化网络服务（不创建任务，不产生 I/O）
 * @param   [in] cfg: 配置（dev / period_ms / 回调）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    cfg 或 dev 为空
 * @retval  ERR_EXIST    已初始化（单实例）
 */
int net_svc_init(const net_svc_cfg_t *cfg);

/**
 * @brief   启动巡检任务（幂等，立即返回）
 * @retval  ERR_OK       已启动或本就在运行
 * @retval  ERR_NOT_READY 未初始化
 * @retval  ERR_NO_MEM   任务创建失败
 */
int net_svc_start(void);

/**
 * @brief   停止巡检任务（幂等）
 * @retval  ERR_OK       成功
 * @retval  ERR_NOT_READY 未初始化
 * @retval  ERR_TIMEOUT  等待任务退出超上限
 */
int net_svc_stop(void);

/**
 * @brief   查询链路是否就绪（任意任务可调，只读快照）
 * @retval  1 = 就绪（有 IP，可建协议会话）/ 0 = 不可用
 */
uint8_t net_svc_is_linked(void);

/**
 * @brief   取链路快照（任意任务可调）
 * @param   [out] out: 接收快照，非 NULL
 * @note    未初始化时填 DOWN / 空 IP / 0 强度
 */
void net_svc_get_info(net_svc_info_t *out);

/**
 * @brief   请求重新入网（幂等，非阻塞）
 * @retval  ERR_OK        请求已受理，由服务任务执行
 * @retval  ERR_NOT_READY 未初始化或任务未运行
 * @note    链路已就绪时不重复动作；这是链路异常时唯一的自愈入口
 */
int net_svc_request_recover(void);

#endif /* NET_SVC_H */
