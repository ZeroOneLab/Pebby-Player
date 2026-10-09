/**
 * @file    mqtt_cloud.h
 * @brief   云平台适配契约 —— 一个平台 = 本虚表的一份实现
 *
 * 分层：
 *   mqtt_client   只管 MQTT 协议（连接 / 订阅 / 发布），不认识平台
 *   mqtt_cloud    只管"平台差异"：broker、主题串、动态凭据、报文形状
 *   mqtt_property 只管"设备有哪些物理量"
 *   应用          决定何时上报、怎么应答（把上面三者接起来）
 *
 * 本文件不含实现、不持有存储；平台私有常量全部关在 <平台>/xxx_mqtt.* 内。
 *
 * 使用示例：
 *   static mqtt_conn_cfg_t conn;
 *   snprintf(conn.client_id, sizeof(conn.client_id), "%s", dev_name);
 *   snprintf(conn.secret,    sizeof(conn.secret),    "%s", device_secret);
 *
 *   mqtt_cloud_init(&mqtt_cloud_xxx, &conn);       // 填 broker / 主题 / 身份 / 凭据
 *
 *   mqtt_cloud_pack_report(&mqtt_cloud_xxx, &conn, table, buf, sizeof(buf),
 *                          &id, &len);            // 组包后自行 mqtt_client_publish()
 *   mqtt_cloud_handle_downlink(&mqtt_cloud_xxx, table, payload, len, &id);
 *   mqtt_cloud_pack_reply(&mqtt_cloud_xxx, buf, sizeof(buf), id, 200, "success",
 *                         &len);
 */
#ifndef MQTT_CLOUD_H
#define MQTT_CLOUD_H

#include <stdint.h>

#include "mqtt_client.h"
#include "mqtt_property.h"

/* ================================================================
 *  平台虚表
 * ================================================================ */

/**
 * @brief 平台实现（每个平台一份 const 实例）
 */
typedef struct {
    const char *name;               /**< 平台名（日志用，如 "onenet"） */

    /**
     * @brief   平台初始化：填 broker + 主题串 + 身份 + 动态凭据（幂等）
     * @param   [in,out] conn: 连接档；平台在此填 host / port / topic[] 
     * @retval  ERR_OK    可以建连
     * @retval  ERR_AGAIN 条件未就绪（如可信时间没取到）：调用方稍后重试，不必报错
     * @retval  其他负值   失败
     * @note    应用在任何需要"刷新凭据"的时机再调一次即可（认证失败、周期刷新）。
     */
    int (*init)(mqtt_conn_cfg_t *conn);

    /** @brief 平台去初始化（对称；可 NULL） */
    void (*deinit)(mqtt_conn_cfg_t *conn);

    /**
     * @brief   上报组包：遍历属性表 → 采样 → 拼平台报文（含 id 与外壳）
     * @param   [in]  conn:   连接档（平台私有常量 / 序号从平台自身取）
     * @param   [in]  tbl:    属性表
     * @param   [out] buf:    输出缓冲（调用方提供）
     * @param   [in]  cap:    缓冲容量
     * @param   [out] out_id: 本次报文 id（可 NULL）
     * @param   [out] out_len:报文长度
     * @retval  ERR_OK / ERR_EMPTY（无属性可报）/ ERR_RANGE（装不下）/ 其他负值
     * @note    跳过规则：无 MQTT_PROP_REPORT 标志、无 get 回调、get() 返回失败。
     *          报文形状完全由平台决定（裸值 / {"value":..} / 数组皆可）。
     */
    int (*pack_report)(mqtt_conn_cfg_t *conn, const mqtt_prop_table_t *tbl,
                       char *buf, uint16_t cap, int *out_id, uint16_t *out_len);

    /**
     * @brief   应答组包（上报回执 / 设置应答共用同一形状）
     * @param   [in]  id:  报文 id（下行解析得来，或本次上报的 id）
     * @param   [in]  code:业务码，由应用按执行结果决定
     * @param   [in]  msg: 文本说明，可 NULL
     */
    int (*pack_reply)(char *buf, uint16_t cap, int id, int code,
                      const char *msg, uint16_t *out_len);

    /**
     * @brief   下行处理：解平台外壳 + 逐属性写表（只解析执行，不组应答、不发布）
     * @param   [in]  tbl:    属性表
     * @param   [in]  json:   收到的负载（非 NUL 结尾，用 len 限定）
     * @param   [in]  len:    负载长度
     * @param   [out] out_id: 报文 id（应用组应答要用）
     * @retval  ERR_OK        至少一个属性写入成功
     * @retval  ERR_NOT_FOUND 报文里没有本表认识的属性
     * @retval  ERR_FAIL      有属性写入失败 / 类型不符
     * @retval  ERR_FRAME     报文非法，或不是本平台的下行报文
     */
    int (*handle_downlink)(const mqtt_prop_table_t *tbl, const char *json,
                           uint16_t len, int *out_id);
} mqtt_cloud_ops_t;

/** @brief 平台实例（应用持有；一个产品固定一个平台） */
typedef struct mqtt_cloud {
    const mqtt_cloud_ops_t *ops;    /**< 平台实现（必填） */
    const char             *name;   /**< 平台名（日志用） */
} mqtt_cloud_t;

/* ================================================================
 *  统一入口（转调到上面那张虚表；cloud 由应用持有并传入，无全局状态）
 * ================================================================ */

/** @brief 平台初始化（幂等，可重复调；`ERR_AGAIN` = 条件未就绪，稍后重试即可）
 *  @param  [in]     cloud: 平台实例
 *  @param  [in/out] conn:  连接档（平台填主题 / 身份 / 凭据）
 *  @retval ERR_OK / ERR_AGAIN / 其他负值（平台失败）/ ERR_PARAM（参数无效） */
int mqtt_cloud_init(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn);

/** @brief 平台去初始化（幂等；平台未实现时无操作）
 *  @param  [in]     cloud: 平台实例
 *  @param  [in/out] conn:  连接档
 *  @retval 无 */
void mqtt_cloud_deinit(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn);

/** @brief 上报组包（平台按自己的报文规范遍历属性表并套外壳）
 *  @param  [in]  cloud:   平台实例
 *  @param  [in]  conn:    连接档
 *  @param  [in]  tbl:     属性表
 *  @param  [out] buf:     输出缓冲（调用方提供）
 *  @param  [in]  cap:     缓冲容量
 *  @param  [out] out_id:  本次报文 id，可 NULL
 *  @param  [out] out_len: 报文长度
 *  @retval ERR_OK / ERR_EMPTY（无属性可报）/ ERR_RANGE（装不下）/ ERR_NOT_SUPPORT（平台未实现）
 *          / ERR_PARAM（参数无效）/ 其他负值（平台失败） */
int mqtt_cloud_pack_report(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn,
                           const mqtt_prop_table_t *tbl, char *buf, uint16_t cap,
                           int *out_id, uint16_t *out_len);

/** @brief 应答组包（上报回执与设置应答共用同一形状）
 *  @param  [in]  cloud:   平台实例
 *  @param  [out] buf:     输出缓冲（调用方提供）
 *  @param  [in]  cap:     缓冲容量
 *  @param  [in]  id:      报文 id
 *  @param  [in]  code:    业务码（由应用按执行结果决定）
 *  @param  [in]  msg:     文本说明，可 NULL
 *  @param  [out] out_len: 报文长度
 *  @retval ERR_OK / ERR_RANGE（装不下）/ ERR_NOT_SUPPORT（平台未实现）/ ERR_PARAM（参数无效） */
int mqtt_cloud_pack_reply(const mqtt_cloud_t *cloud, char *buf, uint16_t cap,
                          int id, int code, const char *msg, uint16_t *out_len);

/** @brief 下行处理：解平台外壳并逐属性写表（只解析执行，不组应答、不发布）
 *  @param  [in]  cloud:  平台实例
 *  @param  [in]  tbl:    属性表
 *  @param  [in]  json:   收到的负载（非 NUL 结尾，用 len 限定）
 *  @param  [in]  len:    负载长度
 *  @param  [out] out_id: 报文 id，可 NULL
 *  @retval ERR_OK（至少一个属性写入成功）/ ERR_NOT_FOUND（无本表认识的属性）
 *          / ERR_FAIL（有属性写入失败）/ ERR_FRAME（报文非法）
 *          / ERR_NOT_SUPPORT（平台未实现）/ ERR_PARAM（参数无效） */
int mqtt_cloud_handle_downlink(const mqtt_cloud_t *cloud,
                               const mqtt_prop_table_t *tbl, const char *json,
                               uint16_t len, int *out_id);

#endif /* MQTT_CLOUD_H */
