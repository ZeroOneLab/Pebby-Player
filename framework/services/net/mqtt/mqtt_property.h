/**
 * @file    mqtt_property.h
 * @brief   属性表（物模型）—— 设备侧"有哪些物理量、怎么读、怎么写"
 *
 * 设计模式：描述符表 + 表级状态 —— 表本身是编译期常量（只描述数据），
 *   每张表附带一份 RAM 状态（上报周期 + 上次上报时刻），由本模块持有与推进。
 *   平台组包时按描述符调 mqtt_prop_read() 取值，下行报文按标识符调 set() 写入。
 *
 * 使用示例：
 *   static int temp_get(const void *arg, mqtt_val_t *out)
 *   {
 *       out->value.f32_val = read_temperature();
 *       return ERR_OK;
 *   }
 *
 *   MQTT_PROP_TABLE_DEF(prop_xxx, 10000u,        // 表名 + 上报周期（ms）
 *       { .identifier = "temp", .type = MQTT_DATA_TYPE_F32, .dec = 1,
 *         .flags = MQTT_PROP_REPORT, .get = temp_get },
 *   );
 *
 *   if (mqtt_prop_report_due(&prop_xxx))
 *       platform_pack_report(&prop_xxx, buf, sizeof(buf));   // 平台组包
 */
#ifndef MQTT_PROPERTY_H
#define MQTT_PROPERTY_H

#include <stdint.h>
#include <stdbool.h>

/* ================================================================
 *  值类型与载体
 * ================================================================ */

/** @brief 属性数据类型（业务回调与平台编解码之间唯一的数据契约） */
typedef enum {
    MQTT_DATA_TYPE_BOOL = 0,    /**< 布尔值（value.bool_val）  */
    MQTT_DATA_TYPE_U32,         /**< 无符号整数（value.u32_val）*/
    MQTT_DATA_TYPE_S32,         /**< 有符号整数（value.s32_val）*/
    MQTT_DATA_TYPE_F32,         /**< 浮点数（value.f32_val）    */
    MQTT_DATA_TYPE_STR,         /**< 字符串（value.str_val）    */
} mqtt_data_type_t;

/**
 * @brief 属性值载体
 * @note  字符串值（str_val）只在回调期内有效，平台须在本次组包内消费完。
 */
typedef struct {
    mqtt_data_type_t type;      /**< 实际承载的类型                */
    union {
        bool        bool_val;
        uint32_t    u32_val;
        int32_t     s32_val;
        float       f32_val;
        const char *str_val;
    } value;
} mqtt_val_t;

/* ================================================================
 *  属性描述符与属性表
 * ================================================================ */

#define MQTT_PROP_REPORT    0x01u   /**< 参与上报（组包时才会读它）    */
#define MQTT_PROP_SETABLE   0x02u   /**< 允许下行写入（须提供 set）    */

/** @brief 属性描述符 */
typedef struct {
    const char       *identifier;   /**< 属性标识符（编译期字面量，如 "temp"）*/
    mqtt_data_type_t  type;         /**< 数据类型（平台编解码依据）          */
    uint8_t           flags;        /**< MQTT_PROP_REPORT / MQTT_PROP_SETABLE */
    int8_t            dec;          /**< F32 小数位；-1 = 由平台自定          */

    /** 采样回调：返回 ERR_OK 才参与本次上报，失败则跳过该属性 */
    int (*get)(const void *arg, mqtt_val_t *out);
    /** 写入回调：NULL = 只读属性（下行写入会被拒绝） */
    int (*set)(const void *arg, const mqtt_val_t *in);

    const void       *arg;          /**< 回调透传上下文，可用 NULL */
} mqtt_property_t;

typedef struct mqtt_prop_state {
    const struct mqtt_prop_table *tbl;  /**< 回指针：本状态属于哪张表      */
    uint32_t period_ms;                 /**< 上报周期（ms），运行期权威值   */
    uint32_t last_ms;                   /**< 上次上报时刻（0 = 从未上报）   */
} mqtt_prop_state_t;

/* ================================================================
 *  周期语义
 * ================================================================ */

/** @brief 周期语义：永不到期
 *  @note  period_ms 取值约定：0 = 每拍都到期，本宏 = 永不到期，其他 = 按该周期 */
#define MQTT_PROP_PERIOD_NEVER      0xFFFFFFFFu

/** @brief 周期下限（ms）：小于此值的周期折算为本值 */
#define MQTT_PROP_PERIOD_MIN_MS     1000u

/** @brief 周期归一：把裸周期折算成生效周期（0 与 PERIOD_NEVER 原样保留） */
#define MQTT_PROP_PERIOD_CLAMP(p)                                             \
    ((uint32_t)((p) < MQTT_PROP_PERIOD_MIN_MS                                \
                    ? MQTT_PROP_PERIOD_MIN_MS                                \
                    : ((p) > MQTT_PROP_PERIOD_NEVER ? MQTT_PROP_PERIOD_NEVER  \
                                                    : (p))))

/**
 * @brief 属性表（一张表 = 一个上报分组）
 * @note  表不含主题：主题由调用方在组包 / 发布时指定。
 */
typedef struct mqtt_prop_table {
    const char            *name;    /**< 表名（日志 / 查询用） */
    const mqtt_property_t *props;   /**< 属性数组              */
    uint16_t               count;   /**< 属性个数              */
    mqtt_prop_state_t     *state;   /**< 运行状态（周期 + 计时）*/
} mqtt_prop_table_t;

/** @brief 定义一张静态属性表（表实例生命周期须覆盖运行期）
 *  @param   var:    表变量名（同时用作状态变量名与日志名）
 *  @param   period: 上报周期（ms），语义见 mqtt_prop_set_period()
 *  @param   ...:    属性描述符列表（mqtt_property_t 的初始化式）
 *  @note  一个宏定义两个对象：常量表 + RAM 状态（周期与计时）。
 *         状态在宏内自初始化，故无需运行期 init。
 *         state 先声明、table 居中、state 末尾定义，是为了让 `.tbl = &var`
 *         这个地址常量能在文件作用域算出来。
 *  @note  只能定义在应用 / 驱动层（表由应用拥有，框架只读它） */
#define MQTT_PROP_TABLE_DEF(var, period, ...)                                 \
    static const mqtt_property_t var##_props[] = { __VA_ARGS__ };             \
    static mqtt_prop_state_t var##_state;                                     \
    static const mqtt_prop_table_t var = {                                    \
        .name  = #var,                                                        \
        .props = var##_props,                                                 \
        .count = (uint16_t)(sizeof(var##_props) / sizeof(var##_props[0])),    \
        .state = &var##_state,                                                \
    };                                                                        \
    static mqtt_prop_state_t var##_state = {                                  \
        .tbl       = &var,                                                    \
        .period_ms = MQTT_PROP_PERIOD_CLAMP(period),                          \
        .last_ms   = 0u,                                                      \
    }

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   到期判定，并在到期时记录本次上报时刻
 * @param   [in,out] tbl: 属性表（调用后计时被推进，无需再标记）
 * @retval  1=到期，可上报 / 0=未到期或参数非法
 * @note    时间由内部取 os_svc_get_tick_ms()；无符号差值比较，天然处理回绕。
 */
int mqtt_prop_report_due(const mqtt_prop_table_t *tbl);

/**
 * @brief   设置上报周期（改完清计时，下一拍按新周期判定）
 * @param   [in,out] tbl:       属性表
 * @param   [in]     period_ms: 周期（ms）
 *                              · 0                            每拍都到期
 *                              · MQTT_PROP_PERIOD_NEVER       永不到期
 *                              · 小于 MQTT_PROP_PERIOD_MIN_MS  折算为该下限
 *                              · 其他                         按该周期到期
 * @retval  ERR_OK / ERR_PARAM（tbl 或 tbl->state 为空）
 */
int mqtt_prop_set_period(const mqtt_prop_table_t *tbl, uint32_t period_ms);

/**
 * @brief   取当前生效周期
 * @param   [in] tbl: 属性表
 * @retval  生效周期（ms），语义同 mqtt_prop_set_period()
 * @retval  0        参数非法
 */
uint32_t mqtt_prop_get_period(const mqtt_prop_table_t *tbl);

/**
 * @brief   读一个属性（供平台组包遍历属性表时调用）
 * @param   [in]  tbl:   属性表
 * @param   [in]  index: 属性下标（0 .. tbl->count-1）
 * @param   [out] out:   值载体；type 按描述符填好，value 由 get 回调填
 * @retval  ERR_OK         取值成功
 * @retval  ERR_NOT_FOUND  该属性无 get 回调
 * @retval  ERR_PARAM      参数非法
 * @retval  其他负值       get 回调返回的失败码（调用方跳过该属性即可）
 * @note    out->type 先按描述符 .type 定死再调 get，故回调不得改写类型。
 * @note    字符串值只在本次调用返回后、下一次调用前有效。
 */
int mqtt_prop_read(const mqtt_prop_table_t *tbl, uint16_t index, mqtt_val_t *out);

/**
 * @brief   按标识符写一个属性（供平台解析下行报文后调用）
 * @param   [in] tbl:        属性表
 * @param   [in] json_item:  该属性对应的 JSON 节点（cJSON*，以 void* 传以免头文件引入 cJSON）
 * @param   [in] identifier: 报文里的属性名
 * @retval  ERR_OK         写入成功
 * @retval  ERR_NOT_FOUND  表中无此属性，或该属性为只读
 * @retval  ERR_FAIL       类型不符 / set 回调返回失败
 * @retval  ERR_PARAM      参数非法
 * @note    取值兼容两种形态：裸值 {"temp":25.5} 与物模型形态 {"temp":{"value":25.5}}。
 *          下行类型运行期从 JSON 判定，标签由本函数填给 set 回调。
 */
int mqtt_prop_set_by_identifier(const mqtt_prop_table_t *tbl,
                                const void *json_item, const char *identifier);

#endif /* MQTT_PROPERTY_H */
