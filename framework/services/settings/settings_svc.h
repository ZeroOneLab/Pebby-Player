/**
 * @file    settings_svc.h
 * @brief   参数设置管理服务 —— 表驱动的参数持久化（多组）
 *
 * 在 nvs_svc（KV 存储）之上提供"参数组"管理能力：
 *   - 组 = 一张静态参数表 + 绑定的存储；应用为每组静态定义 settings_group_t
 *   - 参数以静态表声明（宏构造）：绑定业务变量 / 默认值 / 取值范围 / 应用钩子
 *   - 掉电保存：修改后显式调用 save；恢复由所属模块在自身初始化时机 load
 *   - 记录缺失或存储值越界：自动回退默认值
 *   - 恢复出厂：reset 删除存储记录并恢复默认值
 *   - 底层存储不可用（store == NULL）时降级运行：只使用默认值
 *
 * 约定（重要）：
 *   - "记录缺失 = 默认值"：load 不会把默认值写回存储；reset 删除记录而非写默认值
 *   - save 跳过未变化的值（减少 Flash 磨损）；拒绝写出越界值（返回 ERR_RANGE）
 *   - apply 钩子在 load / reset 时逐项调用，用于把参数值推送到具体模块
 *   - reset 先删除存储记录、成功后才恢复默认值：删除失败时不做任何变更
 *   - 组由应用静态持有（生命周期覆盖整个运行期）；各模块在自己的初始化时机
 *     注册并加载自己的组，加载时机互不影响
 *   - 不同组自行约定存储键前缀（如 "sys." / "net."），服务不跨组查重
 *   - 线程模型：本服务不加内部锁；同一个组的 save / reset 建议由单一方串行
 *     调用（存储访问本身由 nvs_svc 内部互斥保护）
 *
 * 使用示例：
 *   static uint8_t s_brightness;
 *
 *   static void bright_apply(const param_item_t *item)
 *   {
 *       lcd_set_bright(*(uint8_t *)item->var);
 *   }
 *
 *   static const param_item_t s_table[] = {
 *       PARAM_U8("sys.brightness", s_brightness, 207, 0, 255, bright_apply),
 *   };
 *
 *   static settings_group_t s_group;   // 组由应用静态持有
 *
 *   settings_svc_register(&s_group, nvs_svc_store_open("param", "kv"), s_table,
 *                         (uint16_t)(sizeof(s_table) / sizeof(s_table[0])));
 *   settings_svc_load(&s_group);        // 在所属模块初始化时调用
 *
 *   settings_svc_save(&s_group, 0);     // 用户确认修改后保存
 *   settings_svc_reset_all(&s_group);   // 恢复本组出厂设置
 */

#ifndef SETTINGS_SVC_H
#define SETTINGS_SVC_H

#include <stdint.h>

#include "nvs_svc.h"

/* ================================================================
 *  参数值类型 / 数值联合体
 * ================================================================ */

typedef enum {
    PARAM_TYPE_NONE = 0,    /**< 未初始化（register 校验会拦截） */
    PARAM_TYPE_U8,          /**< uint8_t  */
    PARAM_TYPE_U16,         /**< uint16_t */
    PARAM_TYPE_U32,         /**< uint32_t */
    PARAM_TYPE_I16,         /**< int16_t  */
    PARAM_TYPE_I32,         /**< int32_t  */
    PARAM_TYPE_FLOAT,       /**< float    */
    PARAM_TYPE_STR,         /**< 字符串（var 为 char 数组，size 为容量） */
} param_type_t;

/**
 * @brief   参数值（按 param_type_t 取对应成员）
 */
typedef union {
    uint8_t     u8;
    uint16_t    u16;
    uint32_t    u32;
    int16_t     i16;
    int32_t     i32;
    float       f32;
    const char *str;        /**< 仅 PARAM_TYPE_STR 的默认值使用 */
} param_val_t;

/* ================================================================
 *  参数表项
 * ================================================================ */

struct param_item;

/**
 * @brief   参数应用钩子 —— load / reset 后调用，把参数值推送到具体模块
 * @param   [in] item: 参数项（按 item->type 读取 *(item->var) 得到当前值）
 */
typedef void (*param_apply_t)(const struct param_item *item);

/**
 * @brief   参数表项（建议用 PARAM_xxx 宏构造）
 */
typedef struct param_item {
    const char   *key;      /**< 存储键（如 "sys.brightness"） */
    param_type_t  type;     /**< 值类型 */
    void         *var;      /**< 绑定的业务变量（STR 为 char 数组） */
    uint16_t      size;     /**< 变量字节数（宏自动填充；STR 为缓冲区容量） */
    param_val_t   def;      /**< 默认值（STR 使用 def.str） */
    param_val_t   min;      /**< 最小值（仅数值类型有效） */
    param_val_t   max;      /**< 最大值（仅数值类型有效） */
    param_apply_t apply;    /**< 应用钩子（可为 NULL） */
} param_item_t;

/* ================================================================
 *  参数表项构造宏
 *
 *  注意：
 *    - 参数表必须为静态存储（static / 全局）
 *    - key 长度受底层存储限制（当前 FlashDB FDB_KV_NAME_MAX）
 * ================================================================ */

/** uint8_t 参数项：键 / 变量 / 默认值 / 最小值 / 最大值 / 应用钩子 */
#define PARAM_U8(_key, _var, _def, _min, _max, _apply)              \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_U8, .var = &(_var),       \
        .size = (uint16_t)sizeof(_var),                             \
        .def.u8 = (uint8_t)(_def),                                  \
        .min.u8 = (uint8_t)(_min),                                  \
        .max.u8 = (uint8_t)(_max),                                  \
        .apply = (_apply)                                           \
    }

/** uint16_t 参数项 */
#define PARAM_U16(_key, _var, _def, _min, _max, _apply)             \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_U16, .var = &(_var),      \
        .size = (uint16_t)sizeof(_var),                             \
        .def.u16 = (uint16_t)(_def),                                \
        .min.u16 = (uint16_t)(_min),                                \
        .max.u16 = (uint16_t)(_max),                                \
        .apply = (_apply)                                           \
    }

/** uint32_t 参数项 */
#define PARAM_U32(_key, _var, _def, _min, _max, _apply)             \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_U32, .var = &(_var),      \
        .size = (uint16_t)sizeof(_var),                             \
        .def.u32 = (uint32_t)(_def),                                \
        .min.u32 = (uint32_t)(_min),                                \
        .max.u32 = (uint32_t)(_max),                                \
        .apply = (_apply)                                           \
    }

/** int16_t 参数项 */
#define PARAM_I16(_key, _var, _def, _min, _max, _apply)             \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_I16, .var = &(_var),      \
        .size = (uint16_t)sizeof(_var),                             \
        .def.i16 = (int16_t)(_def),                                 \
        .min.i16 = (int16_t)(_min),                                 \
        .max.i16 = (int16_t)(_max),                                 \
        .apply = (_apply)                                           \
    }

/** int32_t 参数项 */
#define PARAM_I32(_key, _var, _def, _min, _max, _apply)             \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_I32, .var = &(_var),      \
        .size = (uint16_t)sizeof(_var),                             \
        .def.i32 = (int32_t)(_def),                                 \
        .min.i32 = (int32_t)(_min),                                 \
        .max.i32 = (int32_t)(_max),                                 \
        .apply = (_apply)                                           \
    }

/** float 参数项 */
#define PARAM_FLOAT(_key, _var, _def, _min, _max, _apply)           \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_FLOAT, .var = &(_var),    \
        .size = (uint16_t)sizeof(_var),                             \
        .def.f32 = (float)(_def),                                   \
        .min.f32 = (float)(_min),                                   \
        .max.f32 = (float)(_max),                                   \
        .apply = (_apply)                                           \
    }

/**
 * 字符串参数项：键 / 缓冲区（必须为 char 数组，容量由 sizeof 推导）/
 *               默认串 / 应用钩子
 */
#define PARAM_STR(_key, _buf, _def, _apply)                         \
    {                                                               \
        .key = (_key), .type = PARAM_TYPE_STR, .var = (_buf),       \
        .size = (uint16_t)sizeof(_buf),                             \
        .def.str = (_def),                                          \
        .min.u8 = 0, .max.u8 = 0,                                   \
        .apply = (_apply)                                           \
    }

/* ================================================================
 *  参数组
 * ================================================================ */

/**
 * @brief   参数组 —— 一张参数表 + 绑定的存储（由应用静态定义）
 * @note    表只描述参数，组保存 store/table/count 绑定，不复制参数值。
 *          settings_svc_register 成功后由服务填写字段，应用勿手动修改
 */
typedef struct settings_group {
    nvs_store_t        *store;   /**< 绑定的存储；NULL = 仅默认值模式 */
    const param_item_t *table;   /**< 参数表（静态存储） */
    uint16_t            count;   /**< 表项数量 */
} settings_group_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   注册参数组并校验（不访问存储）
 * @param   [out] group: 组对象（静态存储；成功后由服务填写）
 * @param   [in]  store: 存储句柄；为 NULL 时降级为"仅默认值"模式
 * @param   [in]  table: 参数表（必须为静态存储）
 * @param   [in]  count: 表项数量
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数非法（空指针 / 类型与变量大小不匹配 / 范围或默认值
 *                      非法 / 表内键重复）
 * @note    不建立全局组注册表、不分配内存、不自动 load；由模块初始化时调用一次。
 *          重复注册同一组会覆盖其绑定
 */
int settings_svc_register(settings_group_t *group, nvs_store_t *store,
                          const param_item_t *table, uint16_t count);

/**
 * @brief   加载整组参数（存储 → 变量 → 应用钩子）
 * @param   [in] group: 已注册的参数组
 * @retval  ERR_OK        成功（缺记录 / 越界已回退默认值，属正常降级）
 * @retval  ERR_NOT_READY 组未注册
 * @note    不会把默认值写回存储（"缺失 = 默认"不变式）；
 *          由所属模块在自己的初始化时机调用
 */
int settings_svc_load(settings_group_t *group);

/**
 * @brief   保存单个参数（变量 → 存储）
 * @param   [in] group: 已注册的参数组
 * @param   [in] index: 表项下标（建议用应用侧枚举）
 * @retval  ERR_OK        成功（含"值未变化，已跳过"）
 * @retval  ERR_NOT_READY 组未注册，或无可用存储
 * @retval  ERR_RANGE     下标越界，或当前值超出 [min, max]
 * @retval  其他          底层写入错误
 */
int settings_svc_save(settings_group_t *group, uint16_t index);

/**
 * @brief   保存整组参数（逐项 save，继续执行并返回首个错误）
 * @param   [in] group: 已注册的参数组
 * @retval  ERR_OK        全部成功
 * @retval  ERR_NOT_READY 组未注册
 * @retval  其他          首个失败项的错误码
 */
int settings_svc_save_all(settings_group_t *group);

/**
 * @brief   恢复单个参数出厂值（先删除存储记录，成功后再回默认值并执行钩子）
 * @param   [in] group: 已注册的参数组
 * @param   [in] index: 表项下标
 * @retval  ERR_OK        成功（记录本就不存在时同样视为成功）
 * @retval  ERR_NOT_READY 组未注册
 * @retval  ERR_RANGE     下标越界
 * @retval  其他          底层删除失败（此时不做任何变更，保持原状态）
 */
int settings_svc_reset(settings_group_t *group, uint16_t index);

/**
 * @brief   恢复整组参数出厂值
 * @param   [in] group: 已注册的参数组
 * @retval  ERR_OK        全部成功
 * @retval  ERR_NOT_READY 组未注册
 * @retval  其他          首个失败项的错误码
 */
int settings_svc_reset_all(settings_group_t *group);

#endif /* SETTINGS_SVC_H */
