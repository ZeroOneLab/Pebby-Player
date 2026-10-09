/**
 * @file    nvs_svc.h
 * @brief   NVS 存储服务 —— FlashDB 薄封装层（类型安全 KV）
 *
 * 对 FlashDB 做项目级适配：
 *   - 类型安全的键值存取（u32 / i32 / float / string / blob）
 *   - 内置默认值支持（key 不存在时返回默认值）
 *   - 不透明句柄支持多个 FlashDB 实例（不同 FAL 分区）
 *   - 对外 API 不暴露任何 FlashDB 类型
 *
 * 使用示例：
 *   #include "nvs_svc.h"
 *
 *   nvs_store_t *store = nvs_svc_store_open("param", "kv");
 *   // open 幂等：其他模块直接按名 open 即可拿到同一句柄；
 *   // 单库场景也可用便捷接口：
 *   //   nvs_store_t *s = nvs_svc_store_get_default();
 *
 *   uint32_t volume;
 *   nvs_svc_get_u32(store, "volume", &volume, 50);
 *   nvs_svc_set_u32(store, "volume", 80);
 *
 *   nvs_svc_store_close(store);
 */

#ifndef NVS_SVC_H
#define NVS_SVC_H

#include <stddef.h>
#include <stdint.h>

/* ================================================================
 *  不透明句柄
 * ================================================================ */

typedef struct nvs_store nvs_store_t;

/* ================================================================
 *  生命周期
 * ================================================================ */

/**
 * @brief   打开存储（初始化 FlashDB KVDB）
 * @param   [in] db_name:   FlashDB 数据库名称（如 "param"），全局唯一标识一个库
 * @param   [in] partition: FAL 分区名（如 "kv"）
 * @retval  非 NULL  存储句柄
 * @retval  NULL     初始化失败（分区不存在 / IO 错误 / 内存不足）
 * @note    幂等：同名库已打开时直接返回已有句柄（引用计数 +1）；
 *          常驻库可一直不关，close 与 open 配对用于释放 / 重载场景
 * @note    第一个成功打开的 store 自动成为"默认 store"
 */
nvs_store_t *nvs_svc_store_open(const char *db_name, const char *partition);

/**
 * @brief   关闭存储（与 open 配对，引用计数归零时才真正释放）
 * @param   [in] store: 存储句柄（NULL 时无操作）
 */
void nvs_svc_store_close(nvs_store_t *store);

/**
 * @brief   获取默认存储句柄
 * @param   无
 * @retval  默认句柄；无已打开 store 时返回 NULL
 * @note    大多数场景只有一个 store，使用此函数可避免跨模块传递句柄
 */
nvs_store_t *nvs_svc_store_get_default(void);

/**
 * @brief   按名称查找已打开的存储句柄
 * @param   [in] db_name: FlashDB 数据库名称（与 nvs_svc_store_open 第一个参数一致）
 * @retval  非 NULL  找到的句柄
 * @retval  NULL     未找到
 * @note    配合宏使用实现编译期 store 选择：
 *          #define NVS_STORE_USER "user"
 *          nvs_store_t *s = nvs_svc_store_find(NVS_STORE_USER);
 */
nvs_store_t *nvs_svc_store_find(const char *db_name);

/* ================================================================
 *  无符号 32 位整数
 * ================================================================ */

int nvs_svc_get_u32(nvs_store_t *store, const char *key, uint32_t *val, uint32_t def);
int nvs_svc_set_u32(nvs_store_t *store, const char *key, uint32_t val);

/* ================================================================
 *  有符号 32 位整数
 * ================================================================ */

int nvs_svc_get_i32(nvs_store_t *store, const char *key, int32_t *val, int32_t def);
int nvs_svc_set_i32(nvs_store_t *store, const char *key, int32_t val);

/* ================================================================
 *  浮点数（以 uint32_t 位模式存储，避免类型双关）
 * ================================================================ */

int nvs_svc_get_float(nvs_store_t *store, const char *key, float *val, float def);
int nvs_svc_set_float(nvs_store_t *store, const char *key, float val);

/* ================================================================
 *  字符串
 * ================================================================ */

int nvs_svc_get_str(nvs_store_t *store, const char *key, char *buf, uint32_t size, const char *def);
int nvs_svc_set_str(nvs_store_t *store, const char *key, const char *val);

/* ================================================================
 *  二进制数据块
 * ================================================================ */

int nvs_svc_get_blob(nvs_store_t *store, const char *key, void *buf, uint32_t size);
int nvs_svc_set_blob(nvs_store_t *store, const char *key, const void *data, uint32_t size);

/* ================================================================
 *  Key 管理
 * ================================================================ */

int nvs_svc_del   (nvs_store_t *store, const char *key);
int nvs_svc_exists(nvs_store_t *store, const char *key);
int nvs_svc_count (nvs_store_t *store);

/**
 * @brief   遍历所有 key 的回调类型
 * @param   [in] key:        键名
 * @param   [in] value_len:  值长度（字节）
 * @param   [in] arg:        用户自定义参数
 * @note    回调在 mutex 保护下执行，可安全调用 nvs_svc_get_xxx
 */
typedef void (*nvs_visitor_t)(const char *key, size_t value_len, void *arg);

/**
 * @brief   遍历所有 key
 * @param   [in] store:   存储句柄
 * @param   [in] visitor: 回调函数
 * @param   [in] arg:     透传参数
 * @retval  ERR_OK       遍历成功
 * @retval  ERR_PARAM    参数无效
 */
int nvs_svc_foreach(nvs_store_t *store, nvs_visitor_t visitor, void *arg);

#endif /* NVS_SVC_H */
