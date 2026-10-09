/**
 * @file    net_dev.h
 * @brief   网络设备抽象 —— 模组入网（net_dev）+ 原生 MQTT（net_dev_mqtt）
 *
 * 网络驱动提供两类能力，按"设备具备什么"挂到基类上，缺省为空即不支持：
 *   1) 入网（net_dev_ops_t）：net_dev_init 把模组带到可联网的状态
 *   2) 原生 MQTT（net_dev_mqtt_ops_t）：用模组 AT 固件自带的 MQTT 客户端收发，
 *      协议栈、TCP 连接与心跳都由模组维护，主控只下 AT 指令
 *
 * 契约：
 *   - net_dev_init 成功返回即表示已入网，重复调用须幂等
 *   - 本层只做参数校验与虚表转发，**不持锁**：设备独占由各驱动按自己的资源
 *     粒度保证（AT 模组经 at_session_lock 按通道串行），故多设备互不牵连
 *   - net_dev_mqtt_recv_msg 返回的 topic/payload 指向驱动内部 AT 缓存，
 *     只读且仅本次调用到下次调用之间有效（见该接口注释）
 */

#ifndef NET_DEV_H
#define NET_DEV_H

#include <stdint.h>
#include <stddef.h>
#include "common.h"

/* ================================================================
 *  前向声明
 * ================================================================ */
typedef struct net_dev_base          net_dev_base_t;
typedef struct net_dev_ops           net_dev_ops_t;
typedef struct net_dev_mqtt_ops      net_dev_mqtt_ops_t;

/* ════════════════════════════════════════════════════════════════
 *  原生 MQTT（模组 AT 固件自带 MQTT 客户端）
 *
 *  协议本身交给模组，主控只面对 MQTT 语义（connect / subscribe / publish /
 *  recv），TCP 连接、报文收发、心跳 PINGREQ 全由模组固件维护。
 *
 *  连接档不入结构体：参数直接平铺在 connect 上，调用方按 MQTT 标准概念填。
 * ════════════════════════════════════════════════════════════════ */

/** @brief 收信等待上限：永久等待（其余取值 = 毫秒数，0 = 只查一次不等待） */
#define NET_DEV_MQTT_WAIT_FOREVER   0xFFFFFFFFu

/** @brief MQTT 会话状态（对上层只暴露三态，由驱动向模组查询后归一） */
typedef enum {
    NET_DEV_MQTT_STATE_UNINIT = 0,   /**< 模组侧无 MQTT 配置（尚未下发任何配置） */
    NET_DEV_MQTT_STATE_DISCONNECTED, /**< 未连接（含已配置未连、已断开）        */
    NET_DEV_MQTT_STATE_CONNECTED,    /**< 已连接，可收发                       */
    NET_DEV_MQTT_STATE_UNKNOWN,      /**< 查询失败（模组无响应 / 应答不符）      */
} net_dev_mqtt_state_t;

/** @brief 原生 MQTT 能力虚表（设备驱动实现，挂 net_dev_base_t.mqtt_ops）
 *  @note  入口不加锁，实现方按自己的资源粒度保证串行（AT 模组用会话锁），
 *         驱动内部不得再建任务 */
typedef struct net_dev_mqtt_ops {
    /**< 连接 broker（内部完成"配置 + 建连"，重复调用须幂等）
     *   参数即 MQTT CONNECT 的标准概念，字符串指针由调用方持有、驱动只读。
     *   @param [in] host:          broker 地址
     *   @param [in] port:          broker 端口
     *   @param [in] client_id:     Client ID
     *   @param [in] username:      用户名（身份三元组之一，不可省略）
     *   @param [in] password:      密码 / Token（身份三元组之一，不可省略）
     *   @param [in] keepalive_s:   保活秒数，0 = 用模组缺省
     *   @param [in] clean_session: 1 = 清除会话
     *   @retval ERR_OK / ERR_PARAM / ERR_TIMEOUT / ERR_NET_DOWN / ERR_NET_AUTH / ERR_NOT_SUPPORT */
    int (*connect)(net_dev_base_t *dev, const char *host, uint16_t port,
                   const char *client_id, const char *username,
                   const char *password, uint16_t keepalive_s,
                   uint8_t clean_session);

    /**< 断开并释放会话（幂等；未连接时同样返回 ERR_OK）
     *   @retval ERR_OK / ERR_PARAM / ERR_HW */
    int (*disconnect)(net_dev_base_t *dev);

    /**< 订阅主题（支持 '+' / '#' 通配串，语义由 broker 决定）
     *   重复订阅同一主题不算错误（模组会回"已订阅"，驱动归一为成功）
     *   @retval ERR_OK / ERR_PARAM / ERR_RANGE / ERR_NET_DOWN */
    int (*subscribe)(net_dev_base_t *dev, const char *topic_filter, uint8_t qos);

    /**< 取消订阅（未订阅过不算错误，归一为成功）
     *   @retval ERR_OK / ERR_PARAM / ERR_RANGE / ERR_NET_DOWN */
    int (*unsubscribe)(net_dev_base_t *dev, const char *topic_filter);

    /**< 发布消息（同步：返回时已交给模组发出）
     *   @param [in] topic:       目标主题（空串立即返回 ERR_PARAM）
     *   @param [in] payload:     负载，len = 0 时可 NULL
     *   @param [in] len:         负载长度（二进制安全）
     *   @param [in] qos:         0/1/2
     *   @param [in] retain:      retain 标志
     *   @param [in] timeout_ms:  本次可占用的等待上限（原样使用，不做兜底）
     *   @retval ERR_OK / ERR_PARAM / ERR_RANGE（超模组单帧上限）/ ERR_TIMEOUT / ERR_NET_DOWN
     *   @note   payload 只需在本次调用期间有效 */
    int (*publish)(net_dev_base_t *dev, const char *topic,
                   const uint8_t *payload, uint16_t len,
                   uint8_t qos, uint8_t retain, uint32_t timeout_ms);

    /**< 取一条已到达的下行消息（模组 URC 已被驱动摘出 AT 缓冲）
     *   @param [out] topic:   主题（NUL 结尾）
     *   @param [out] payload: 负载视图（非 NUL 结尾，长度见 *len）
     *   @param [out] len:     负载字节数
     *   @param [in]  timeout_ms: 等待上限，见 NET_DEV_MQTT_WAIT_FOREVER
     *   @retval ERR_OK:        取到一条，topic / payload / len 三个出参有效
     *   @retval ERR_TIMEOUT:   等待期内无消息（可重试）
     *   @retval ERR_RANGE:     消息超过驱动缓存，已丢弃（丢弃原因见驱动日志）
     *   @retval 其他负值:      会话级错误（模组无响应等）
     *   @warning  *topic / *payload 指向驱动内部缓存：**只读**，
     *             不得写入、不得保存指针；有效期为本次调用到下一次
     *             net_dev_mqtt_recv_msg 调用之间（回调内消费完即可，
     *             回调里发布消息是安全的） */
    int (*recv_msg)(net_dev_base_t *dev, const char **topic,
                    const uint8_t **payload, uint16_t *len, uint32_t timeout_ms);

    /**< 查询 MQTT 会话状态（每次调用都与模组做一次 AT 往返，勿高频调用）
     *   @retval net_dev_mqtt_state_t；查询失败返回 NET_DEV_MQTT_STATE_UNKNOWN
     *   @note   **不依赖 URC**：状态以模组当前应答为准，故掉线发现延迟
     *          只取决于调用周期 */
    int (*get_state)(net_dev_base_t *dev);
} net_dev_mqtt_ops_t;


/* ================================================================
 *  枚举
 * ================================================================ */

/** @brief 网络设备静态信息（厂商/型号/类型/接口） */
typedef struct {
    const char *vendor;  /**< 模组厂商                    */
    const char *model;   /**< 模组型号（如 "ESP8266"）    */
    const char *type;    /**< 网络类型描述（如 "WiFi"/"Cellular"） */
    const char *iface;   /**< 物理接口（如 "UART"）       */
} net_dev_info_t;

/** @brief 网络链路状态 */
typedef enum {
    NET_DEV_STATE_UNKNOWN = 0, /**< 尚未初始化 / 无法判定            */
    NET_DEV_STATE_DOWN,        /**< 模组在线但未入网（未关联 / 无 IP）*/
    NET_DEV_STATE_UP,          /**< 已入网且已获得 IP                */
    NET_DEV_STATE_ERR,         /**< 模组无响应（AT 通讯失败）        */
} net_dev_state_t;

/* ================================================================
 *  核心虚表——所有网络设备必须实现
 * ================================================================ */

typedef struct net_dev_ops {
    /**< 模组初始化并入网（幂等，可作为链路异常时的恢复动作）
     *   @retval ERR_OK / ERR_PARAM / ERR_HW / ERR_NET_DOWN / ERR_NET_AUTH */
    int (*init)(net_dev_base_t *dev);

    /**< 退网并去初始化
     *   @retval ERR_OK / ERR_PARAM */
    int (*deinit)(net_dev_base_t *dev);

    /**< 可选：主动查询链路状态（NULL=设备不支持）
     *   与 init 的返回值不同，本接口反映"此刻"的真实状态：
     *   模组掉电、AP 关闭、远端断开都应在下一次查询中体现。
     *   实现须顺手刷新 dev->state，使状态查询有落地值。
     *   @retval ERR_OK / ERR_PARAM / ERR_HW / 驱动错误码
     *   @note   实现须短超时，避免阻塞调用者（UI/状态轮询会周期调用） */
    int (*get_status)(net_dev_base_t *dev);

    /**< 可选：读取本机 IP（NULL=设备不支持）
     *   有值即写入调用方缓冲；链路不在或无 IP 时置空串并返回错误。
     *   @param [out] buf:  调用方缓冲
     *   @param [in]  size: 缓冲字节数
     *   @retval ERR_OK / ERR_PARAM / ERR_NET_DOWN / ERR_NOT_SUPPORT */
    int (*get_ip)(net_dev_base_t *dev, char *buf, uint16_t size);

    /**< 可选：读取信号强度（NULL=设备不支持）
     *   数值直接给出：本层不做格式化，显示成字符串是上层的决定。
     *   @param [out] rssi_dbm: 信号强度，负数（dBm）
     *   @retval ERR_OK / ERR_PARAM / ERR_NET_DOWN / ERR_NOT_SUPPORT */
    int (*get_rssi)(net_dev_base_t *dev, int16_t *rssi_dbm);

    /**< 可选：读取网络时间（NULL=设备不支持）
     *   首次调用内部自行配置 SNTP 并等待同步；
     *   @param [in]  server: 首选 NTP 服务器，非空（如 "cn.ntp.org.cn"）
     *   @param [in]  tz_hours: 时区（整小时，0 = UTC）
     *   @param [out] out_epoch: Unix 时间戳（UTC 秒）
     *   @retval ERR_OK / ERR_PARAM / ERR_AGAIN / ERR_NET_DOWN / ERR_NOT_SUPPORT */
    int (*get_time)(net_dev_base_t *dev, const char *server, int8_t tz_hours,
                    uint32_t *out_epoch);
} net_dev_ops_t;

/* ================================================================
 *  基类——所有网络设备的公共字段
 * ================================================================ */

typedef struct net_dev_base {
    const char           *name;     /**< 设备名称（功能逻辑名）          */
    net_dev_info_t        info;     /**< 设备静态信息（厂商/型号/类型/接口）*/
    const net_dev_ops_t  *ops;      /**< 核心操作虚表（模组入网）         */

    /* 原生 MQTT 能力：模组 AT 固件自带 MQTT 客户端（NULL=不支持）
     * 协议栈由模组承担，上层经 net_dev_mqtt_* 使用它收发，不再自持 TCP 会话。 */
    const net_dev_mqtt_ops_t *mqtt_ops; /**< 原生 MQTT 能力（NULL=不支持） */

    net_dev_state_t       state;    /**< 最近一次链路状态（驱动维护）     */
} net_dev_base_t;

/* ================================================================
 *  核心 dispatch API（虚表转发 + 参数校验）
 * ================================================================ */

/** @brief 模组初始化并入网（幂等）
 *  @retval ERR_OK:          已入网，可连 MQTT / 使用模组协议能力
 *  @retval ERR_PARAM:       参数无效
 *  @retval ERR_HW:          模组无法通信
 *  @retval ERR_NET_DOWN:    入网失败（AP 不可达 / 注册失败）
 *  @retval ERR_NET_AUTH:    认证失败（WiFi 密码 / SIM PIN） */
int net_dev_init(net_dev_base_t *dev);

/** @brief 退网并去初始化
 *  @retval ERR_OK / ERR_PARAM */
int net_dev_deinit(net_dev_base_t *dev);

/** @brief 主动查询网络链路状态（结果落在 dev->state）
 *  @param [in] dev: 网络设备
 *  @retval ERR_OK:          查询成功，dev->state 已刷新
 *  @retval ERR_PARAM:       参数无效
 *  @retval ERR_NOT_SUPPORT: 设备未实现该查询（状态置 UNKNOWN）
 *  @retval 其他负值:        驱动上报的错误（状态置 ERR）
 *  @note  本接口会与模组交互（AT 往返），**请勿高频调用**。 */
int net_dev_get_status(net_dev_base_t *dev);

/** @brief 主动读取本机 IP（写入调用方缓冲）
 *  @param [in]  dev:  网络设备
 *  @param [out] buf:  接收缓冲，返回 NUL 结尾的 IP 串
 *  @param [in]  size: 缓冲字节数
 *  @retval ERR_OK:          读取成功，buf 已填
 *  @retval ERR_PARAM:       参数无效
 *  @retval ERR_NOT_SUPPORT: 设备未实现 IP 读取（buf 置空串）
 *  @retval 其他负值:        驱动上报的错误（buf 置空串）
 *  @note  与 net_dev_get_status 一样会与模组做 AT 往返，勿高频调用。 */
int net_dev_get_ip(net_dev_base_t *dev, char *buf, uint16_t size);

/** @brief 主动读取信号强度
 *  @param [in]  dev:      网络设备
 *  @param [out] rssi_dbm: 信号强度（dBm，负值）
 *  @retval ERR_OK:          读取成功，出参已填
 *  @retval ERR_PARAM:       参数无效
 *  @retval ERR_NOT_SUPPORT: 设备未实现信号强度读取（出参置 0）
 *  @retval 其他负值:        驱动上报的错误（出参置 0）
 *  @note  同上会与模组做 AT 往返，勿高频调用。 */
int net_dev_get_rssi(net_dev_base_t *dev, int16_t *rssi_dbm);

/** @brief 读取网络时间（首次调用内部自行配置 SNTP）
 *  @param [in]  dev:       网络设备（须已入网）
 *  @param [in]  server:    首选 NTP 服务器，非空
 *  @param [in]  tz_hours:  时区（整小时，0 = UTC）
 *  @param [out] out_epoch: Unix 时间戳（UTC 秒）
 *  @retval ERR_OK:          已同步，out_epoch 有效
 *  @retval ERR_AGAIN:       尚未同步完成（模组给的仍是无效时间），稍后重试
 *  @retval ERR_PARAM / ERR_NET_DOWN / ERR_NOT_SUPPORT
 *  @note  刚配置完 SNTP 需要数秒才同步上，调用方应轮询到 ERR_OK 为止。 */
int net_dev_get_time(net_dev_base_t *dev, const char *server, int8_t tz_hours,
                     uint32_t *out_epoch);

/* ================================================================
 *  原生 MQTT dispatch API（虚表转发 + 参数校验）
 *
 *  只做校验与转发，语义全在驱动的 ops 实现里。
 * ================================================================ */

/** @brief 连接 MQTT broker（内部完成配置 + 建连，幂等）
 *  @param [in] dev:           已入网的网络设备（须提供 mqtt_ops）
 *  @param [in] host:          broker 地址（非空）
 *  @param [in] port:          broker 端口（非 0）
 *  @param [in] client_id:     Client ID（非空）
 *  @param [in] username:      用户名（身份三元组之一，不可省略）
 *  @param [in] password:      密码 / Token（身份三元组之一，不可省略）
 *  @param [in] keepalive_s:   保活秒数，0 = 用模组缺省
 *  @param [in] clean_session: 1 = 清除会话
 *  @retval ERR_OK:            已连接（驱动侧已确认模组状态）
 *  @retval ERR_PARAM:         参数无效或身份三元组不完整
 *  @retval ERR_NOT_SUPPORT:   设备不支持原生 MQTT（mqtt_ops 为空）
 *  @retval ERR_NET_AUTH:      broker 拒绝凭据
 *  @retval 其他负值:          驱动错误码 */
int net_dev_mqtt_connect(net_dev_base_t *dev, const char *host, uint16_t port,
                         const char *client_id, const char *username,
                         const char *password, uint16_t keepalive_s,
                         uint8_t clean_session);

/** @brief 断开 MQTT 会话（幂等）
 *  @retval ERR_OK / ERR_PARAM / ERR_NOT_SUPPORT */
int net_dev_mqtt_disconnect(net_dev_base_t *dev);

/** @brief 订阅主题
 *  @param [in] topic_filter: 主题过滤串（内容由调用方持有，驱动只读）
 *  @param [in] qos:          0/1/2
 *  @retval ERR_OK / ERR_PARAM / ERR_RANGE / ERR_NET_DOWN / ERR_NOT_SUPPORT */
int net_dev_mqtt_subscribe(net_dev_base_t *dev, const char *topic_filter,
                           uint8_t qos);

/** @brief 取消订阅
 *  @retval ERR_OK / ERR_PARAM / ERR_RANGE / ERR_NET_DOWN / ERR_NOT_SUPPORT */
int net_dev_mqtt_unsubscribe(net_dev_base_t *dev, const char *topic_filter);

/** @brief 发布消息（同步）
 *  @param [in] topic:      目标主题
 *  @param [in] payload:    负载，len = 0 时可 NULL
 *  @param [in] len:        负载长度
 *  @param [in] qos:        0/1/2
 *  @param [in] retain:     retain 标志
 *  @param [in] timeout_ms: 本次可占用的等待上限（原样使用，不做兜底）
 *  @retval ERR_OK / ERR_PARAM / ERR_RANGE / ERR_TIMEOUT / ERR_NET_DOWN / ERR_NOT_SUPPORT */
int net_dev_mqtt_publish(net_dev_base_t *dev, const char *topic,
                         const uint8_t *payload, uint16_t len,
                         uint8_t qos, uint8_t retain, uint32_t timeout_ms);

/** @brief 取一条下行消息（调用方循环调用直到 ERR_TIMEOUT 即收空）
 *  @param [out] topic:      主题（NUL 结尾，指向驱动内部缓存）
 *  @param [out] payload:    负载视图（指向驱动内部缓存）
 *  @param [out] len:        负载字节数
 *  @param [in]  timeout_ms: 等待上限（0 = 只查一次；NET_DEV_MQTT_WAIT_FOREVER = 永久等）
 *  @retval ERR_OK:        取到一条
 *  @retval ERR_TIMEOUT:   等待期内无消息
 *  @retval ERR_RANGE:     消息超过驱动缓存，已丢弃
 *  @retval 其他负值:      会话级错误
 *  @warning topic/payload 只读，且在下次调用本接口后失效 */
int net_dev_mqtt_recv_msg(net_dev_base_t *dev, const char **topic,
                          const uint8_t **payload, uint16_t *len,
                          uint32_t timeout_ms);

/** @brief 查询 MQTT 会话状态（每次调用与模组做一次 AT 往返，勿高频调用）
 *  @retval net_dev_mqtt_state_t；设备不支持时返回 NET_DEV_MQTT_STATE_UNINIT
 *  @note   不依赖 URC：状态以模组当前应答为准。
 *          查询类豁免：本接口直返枚举，不走"错误码 + 出参"，查询失败归为 UNKNOWN */
net_dev_mqtt_state_t net_dev_mqtt_get_state(net_dev_base_t *dev);

/* ================================================================
 *  便捷查询
 * ================================================================ */

static inline int net_dev_has_mqtt(net_dev_base_t *dev)
{
    return (dev != 0 && dev->mqtt_ops != 0) ? 1 : 0;
}

/* ================================================================
 *  设备注册表（增/删/查/遍历）
 * ================================================================ */

/** @brief 注册网络设备 */
int net_dev_registry_add(net_dev_base_t *dev);

/** @brief 移除网络设备 */
int net_dev_registry_remove(const char *name);

/** @brief 已注册数量 */
uint8_t net_dev_registry_get_count(void);

/** @brief 按名称查找 */
net_dev_base_t* net_dev_registry_find(const char *name);

/** @brief 按索引获取（0-based） */
net_dev_base_t* net_dev_registry_get_by_index(uint8_t index);

#endif /* NET_DEV_H */
