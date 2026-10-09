/**
 * @file    mqtt_client.h
 * @brief   MQTT 客户端 —— 会话管理 / 订阅路由 / 发布 / 收信（纯 MQTT 语义）
 *
 * 底层是网络设备的**原生 MQTT 能力**（net_dev.h 的 net_dev_mqtt_ops_t）：
 * 协议栈、TCP 连接与心跳 PINGREQ 都由模组 AT 固件承担，本模块只做会话管理与
 * 主题路由。本文件不认识任何云平台：主题串、身份、凭据都由平台适配在
 * mqtt_cloud_init() 里写进 mqtt_conn_cfg_t，本模块只按字符串收发。
 *
 * 设计模式：单实例（内部任务）+ 调用方持有连接档。
 *   1) 连接：按连接档建连，失败每 30 s 重试；模组退网则先收掉会话
 *   2) 收信：任务轮询原生 MQTT 下行，按登记的订阅串精确匹配后交给回调
 *   3) 补订：掉线重连后把已登记订阅重新下发
 *   4) 状态：每 10 s 向模组真发一次 AT+MQTTCONN? 检测会话，掉线即时收敛并上报事件
 *
 * 线程模型：
 *   - init / deinit / publish / subscribe / unsubscribe：任意任务可调（内部递归锁）
 *   - on_event / on_msg 回调：投递时**不持锁**，可以调 publish / subscribe；
 *     不得阻塞（客户端任务每拍 100 ms，阻塞会拖慢收发）
 *   - is_connected / get_topic：只读快照，任意任务可调
 *
 * 生命周期约束：
 *   - conn 由调用方持有（静态/全局），客户端只存指针不拷贝；平台适配在运行期
 *     覆盖 password，客户端每次建连前重读，故刷新凭据只需覆盖 conn->password，
 *     不必重新 init 客户端。
 *
 * 使用示例：
 *   static mqtt_conn_cfg_t conn;
 *   snprintf(conn.client_id, sizeof(conn.client_id), "%s", dev_name);
 *   snprintf(conn.secret,    sizeof(conn.secret),    "%s", device_secret);
 *   mqtt_cloud_init(APP_CLOUD, &conn);                 // 平台填 broker / 主题 / 身份 / 凭据
 *   mqtt_client_init(&conn, &cfg);                     // 内部建任务并开始建链
 *
 *   mqtt_client_subscribe(mqtt_client_get_topic(&conn, MQTT_TOPIC_PROPERTY_SET),
 *                         0, on_property_set, NULL);
 *   mqtt_client_publish(mqtt_client_get_topic(&conn, MQTT_TOPIC_PROPERTY_POST),
 *                       buf, len, 0, 0, 5000);
 */

#ifndef MQTT_CLIENT_H
#define MQTT_CLIENT_H

#include <stdint.h>

#include "net_dev.h"

/* ================================================================
 *  主题语义（本期固定 4 个，所有平台按这 4 个填串）
 * ================================================================ */

/**
 * @brief 主题语义枚举（不是主题串本身）
 * @note  串由平台适配在 mqtt_cloud_init() 里按本枚举填进 conn->topic[]；
 *        未配置的槽位保持空串，取串返回 NULL。
 * @note  本枚举与订阅登记槽位数无关：其中 POST / SET_REPLY 为发布专用，从不订阅。
 */
typedef enum {
    MQTT_TOPIC_PROPERTY_POST = 0,   /**< 属性上报（上行发布）      */
    MQTT_TOPIC_PROPERTY_POST_REPLY, /**< 上报应答（下行订阅）      */
    MQTT_TOPIC_PROPERTY_SET,        /**< 属性设置（下行订阅）      */
    MQTT_TOPIC_PROPERTY_SET_REPLY,  /**< 设置应答（上行发布）      */
    MQTT_TOPIC_COUNT,               /**< 槽位数量（哨兵）          */
} mqtt_topic_t;

/** @brief 订阅登记槽位上限，超出返回 ERR_FULL（与主题槽位数无关，可自由调整） */
#define MQTT_MAX_SUBSCRIPTIONS      3u

/** @brief 订阅主题串在本模块内的存储长度，超出返回 ERR_RANGE（不截断） */
#define MQTT_SUB_FILTER_LEN         128u

/* ================================================================
 *  类型
 * ================================================================ */

/**
 * @brief 连接档（MQTT 标准字段；调用方持有，客户端只存指针）
 * @note  字段含义就是 MQTT 规范里的同名概念。不同云平台的控制台叫法不同
 *        （如 OneNET 的"设备名"即 client_id、"产品 ID"即 username），
 *        但语义不变，填的时候按 MQTT 语义对号入座即可。
 * @note  填写分工：host / port / topic[] 由平台适配填（平台固定）；
 *        client_id / username / secret / keepalive_s / clean_session / credential_valid_s
 *        由应用填；password 由平台适配按 secret 算出。
 *        字段均为实体数组，不得借临时缓冲。
 */
typedef struct {
    char        host[64];                        /**< broker 地址（平台填）    */
    uint16_t    port;                            /**< broker 端口（平台填）    */
    uint16_t    keepalive_s;                     /**< 保活秒数，0 = 用模组缺省 */
    uint8_t     clean_session;                   /**< 1 = 清除会话           */

    char        client_id[32];                   /**< Client ID（应用填）      */
    char        secret[64];                      /**< 动态密码原料，可空（应用填）*/
    char        username[32];                    /**< Username（应用填）      */
    uint32_t    credential_valid_s;              /**< 凭据有效期（秒）         */
    char        password[256];                   /**< 密码 / Token（平台填）  */
    char        topic[MQTT_TOPIC_COUNT][128];    /**< 主题串（平台填）        */
} mqtt_conn_cfg_t;

/** @brief 连接状态事件 */
typedef enum {
    MQTT_EV_CONNECTED = 0,      /**< 会话已建立（可收发）            */
    MQTT_EV_DISCONNECTED,       /**< 会话已断开（未连接或掉线）      */
} mqtt_event_t;

/** @brief 连接状态变化回调（仅在状态翻转的那一次执行；投递时不持锁，不得阻塞）
 *  @param [in] ev: 新状态 */
typedef void (*mqtt_event_cb_t)(mqtt_event_t ev);

/** @brief 订阅消息回调（投递时不持锁，不得阻塞；topic/payload 仅本次回调内有效）
 *  @param [in] topic:   到达的主题串（NUL 结尾）
 *  @param [in] payload: 负载视图（二进制，非 NUL 结尾，长度见 len）
 *  @param [in] len:     负载字节数 */
typedef void (*mqtt_msg_cb_t)(const char *topic, const uint8_t *payload,
                              uint16_t len);

/** @brief 客户端配置（只描述客户端自身行为，不含身份与主题） */
typedef struct {
    net_dev_base_t *dev;        /**< 已入网且提供 mqtt_ops 的设备（必填） */
    mqtt_event_cb_t on_event;   /**< 连接状态回调，可 NULL             */
} mqtt_client_cfg_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   初始化并启动客户端（内部建锁与任务，开始建链与自愈）
 * @param   [in] conn: 连接档（调用方持有，生命周期须覆盖运行期）
 * @param   [in] cfg:  客户端配置
 * @retval  ERR_OK          已启动
 * @retval  ERR_PARAM       参数无效 / 设备不支持原生 MQTT（无 mqtt_ops）
 * @retval  ERR_EXIST       已初始化
 * @retval  ERR_NO_MEM      锁或任务创建失败
 * @note    凭据（username / password）为空时建连会被推迟，等平台算好后再连；
 *          建连失败固定每 30 s 重试一次。
 */
int mqtt_client_init(mqtt_conn_cfg_t *conn, const mqtt_client_cfg_t *cfg);

/**
 * @brief   停止客户端并断开连接（幂等）
 * @param   无
 * @retval  ERR_OK          已停止
 * @retval  ERR_NOT_READY   未初始化
 * @retval  ERR_TIMEOUT     等待任务退出超时
 */
int mqtt_client_deinit(void);

/**
 * @brief   发布消息（任意任务可调；同步：返回时模组已确认写出）
 * @param   [in] topic:      目标主题（空串立即返回 ERR_PARAM）
 * @param   [in] payload:    负载，len = 0 时可 NULL
 * @param   [in] len:        负载长度
 * @param   [in] qos:        0/1/2
 * @param   [in] retain:     retain 标志
 * @param   [in] timeout_ms: 本次 AT 事务的等待上限（原样传给驱动，0 = 不等）
 * @retval  ERR_OK           已写出（模组确认）
 * @retval  ERR_PARAM        主题为空 / QoS 越界 / 负载指针为空
 * @retval  ERR_NOT_READY    未初始化
 * @retval  ERR_NET_DOWN     未连接 / 模组回发布失败（不缓存，由调用方决定重试策略）
 * @retval  ERR_TIMEOUT      模组未在预算内给出结果
 * @retval  ERR_RANGE        报文超过模组单帧上限（ESP-AT 默认 512 = 载荷 + 报文头 + 主题）
 * @note    payload 只需在本次调用期间有效。
 *          发布类失败时会查一次会话状态，确认会话已断才收会话，避免一次抖动拆链。
 */
int mqtt_client_publish(const char *topic, const uint8_t *payload, uint16_t len,
                        uint8_t qos, uint8_t retain, uint32_t timeout_ms);

/**
 * @brief   登记订阅（本地登记；连接态下发 SUBSCRIBE，重连后自动补订）
 * @param   [in] topic_filter: 主题过滤串
 * @param   [in] qos:          QoS（0/1/2）
 * @param   [in] on_msg:       消息回调，可 NULL（只订不处理）
 * @param   [in] user:         透传给 on_msg
 * @retval  ERR_OK           已登记
 * @retval  ERR_PARAM        过滤串为空 / QoS 越界
 * @retval  ERR_NOT_READY    未初始化
 * @retval  ERR_EXIST        同一过滤串已登记
 * @retval  ERR_FULL         订阅槽位用尽
 * @retval  ERR_RANGE        过滤串超过 MQTT_SUB_FILTER_LEN（不截断）
 * @note    断线重连后由客户端重新下发订阅。
 * @note    下行路由只做**精确匹配**，带 '+' / '#' 的过滤串不会收到回调。
 */
int mqtt_client_subscribe(const char *topic_filter, uint8_t qos,
                          mqtt_msg_cb_t on_msg, void *user);

/**
 * @brief   注销订阅（本地移除；连接态下发 UNSUBSCRIBE）
 * @param   [in] topic_filter: 已登记的主题过滤串
 * @retval  ERR_OK           已注销
 * @retval  ERR_PARAM        过滤串为空
 * @retval  ERR_NOT_READY    未初始化
 * @retval  ERR_NOT_FOUND    该过滤串未登记
 */
int mqtt_client_unsubscribe(const char *topic_filter);

/**
 * @brief   取语义主题串（发布 / 订阅的取串入口）
 * @param   [in] conn: 连接档
 * @param   [in] id:   主题语义
 * @retval  主题串（指向 conn->topic[]，只读，勿释放）
 * @retval  NULL      conn 为空 / id 越界 / 该槽位未配置（空串）
 */
const char *mqtt_client_get_topic(mqtt_conn_cfg_t *conn, mqtt_topic_t id);

/**
 * @brief   查询 MQTT 会话是否已建立（只读快照，任意任务可调）
 * @param   无
 * @retval  1    已连接（可收发）
 * @retval  0    未连接
 * @note    快照由客户端任务维护：建连成功即置位，之后每 10 s 查一次模组状态。
 */
int mqtt_client_is_connected(void);

#endif /* MQTT_CLIENT_H */
