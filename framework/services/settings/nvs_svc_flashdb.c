/**
 * @file    nvs_svc_flashdb.c
 * @brief   NVS 存储服务 —— FlashDB 实现
 */

#include "nvs_svc.h"

#define LOG_TAG "nvs_svc"

#include <string.h>

#include "common.h"
#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"

#include "flashdb.h"

/* ================================================================
 *  存储实例结构
 * ================================================================ */

struct nvs_store {
    struct fdb_kvdb     kvdb;                     /**< FlashDB 实例      */
    os_mutex_handle_t   mutex;                    /**< 访问互斥（递归）   */
    char                db_name[FDB_KV_NAME_MAX]; /**< 数据库名副本（find 用） */
    uint8_t             ref_cnt;                  /**< 打开引用计数       */
    uint8_t             initialized;              /**< 初始化完成标志     */
    struct nvs_store   *next;                     /**< 内部链表指针       */
};

/* ================================================================
 *  全局状态
 * ================================================================ */

static nvs_store_t *s_default_store;   /**< 第一个打开的 store       */
static nvs_store_t *s_store_list;      /**< 全部 store 链表头       */

/* ================================================================
 *  FlashDB 锁回调（复用 store 的递归互斥锁）
 *
 * 不使用 taskENTER_CRITICAL：擦 16KB 扇区可能几十毫秒，关中断会
 * 拖住 SysTick / 音频中断。这里只串行化 FlashDB 访问任务。
 * ================================================================ */

static void nvs_lock(fdb_db_t db)
{
    nvs_store_t *store = (nvs_store_t *)db->user_data;
    if (store && store->mutex) {
        os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    }
}

static void nvs_unlock(fdb_db_t db)
{
    nvs_store_t *store = (nvs_store_t *)db->user_data;
    if (store && store->mutex) {
        os_svc_mutex_unlock_recursive(store->mutex);
    }
}

/* ================================================================
 *  fdb_err_t → err_code_t 翻译
 * ================================================================ */

static int fdb_to_err(fdb_err_t ferr)
{
    switch (ferr) {
    case FDB_NO_ERR:          return ERR_OK;
    case FDB_SAVED_FULL:      return ERR_FS_FULL;
    case FDB_WRITE_ERR:       return ERR_IO;
    case FDB_READ_ERR:        return ERR_IO;
    case FDB_PART_NOT_FOUND:  return ERR_NOT_FOUND;
    case FDB_KV_NAME_ERR:     return ERR_NOT_FOUND;
    case FDB_INIT_FAILED:     return ERR_FAIL;
    default:                  return ERR_FAIL;
    }
}

/* ================================================================
 *  生命周期
 * ================================================================ */

nvs_store_t *nvs_svc_store_open(const char *db_name, const char *partition)
{
    fdb_err_t ferr;
    nvs_store_t *store;

    /* 名字超长会在副本中截断，造成 find 与注册名不一致，直接拒绝 */
    if (!db_name || !partition || strlen(db_name) >= FDB_KV_NAME_MAX) {
        LOG_E("nvs_svc_store_open: invalid db_name or partition");
        return NULL;
    }

    /* 同名库已打开：直接复用（幂等），引用计数 +1 */
    store = nvs_svc_store_find(db_name);
    if (store) {
        store->ref_cnt++;
        return store;
    }

    store = (nvs_store_t *)os_svc_malloc(sizeof(*store));
    if (!store) {
        LOG_E("nvs_svc_store_open: malloc failed");
        return NULL;
    }
    memset(store, 0, sizeof(*store));

    strncpy(store->db_name, db_name, sizeof(store->db_name) - 1u);

    store->mutex = os_svc_mutex_create_recursive();
    if (!store->mutex) {
        LOG_E("nvs_svc_store_open: mutex create failed");
        os_svc_free(store);
        return NULL;
    }

    /* lock/unlock 回调必须在 fdb_kvdb_init 之前设置 */
    fdb_kvdb_control(&store->kvdb, FDB_KVDB_CTRL_SET_LOCK,   (void *)nvs_lock);
    fdb_kvdb_control(&store->kvdb, FDB_KVDB_CTRL_SET_UNLOCK, (void *)nvs_unlock);

    /* user_data 指向 store，锁回调据此复用 store->mutex */
    ferr = fdb_kvdb_init(&store->kvdb, db_name, partition, NULL, store);
    if (ferr != FDB_NO_ERR) {
        LOG_E("nvs_svc_store_open: kvdb init \"%s\" failed (%d)", db_name, (int)ferr);
        os_svc_mutex_delete(store->mutex);
        os_svc_free(store);
        return NULL;
    }

    store->initialized = 1;
    store->ref_cnt = 1;

    /* 加入内部链表 */
    store->next = s_store_list;
    s_store_list = store;

    /* 第一个成功的 store 自动成为默认 */
    if (!s_default_store) {
        s_default_store = store;
    }

    LOG_I("nvs_svc_store_open: \"%s\" @ \"%s\" ready", db_name, partition);
    return store;
}

void nvs_svc_store_close(nvs_store_t *store)
{
    nvs_store_t **pp;

    if (!store) return;

    /* 与 open 一一配对：仍有使用者时只递减引用计数 */
    if (--store->ref_cnt > 0) {
        return;
    }

    fdb_kvdb_deinit(&store->kvdb);
    store->initialized = 0;

    /* 从链表中移除 */
    for (pp = &s_store_list; *pp; pp = &(*pp)->next) {
        if (*pp == store) {
            *pp = store->next;
            break;
        }
    }

    /* 如果关闭的恰好是默认 store，选链表第一个替代 */
    if (s_default_store == store) {
        s_default_store = s_store_list;
    }

    os_svc_mutex_delete(store->mutex);
    os_svc_free(store);
}

nvs_store_t *nvs_svc_store_get_default(void)
{
    return s_default_store;
}

nvs_store_t *nvs_svc_store_find(const char *db_name)
{
    nvs_store_t *p;

    if (!db_name) return NULL;

    for (p = s_store_list; p; p = p->next) {
        if (strcmp(p->db_name, db_name) == 0) {
            return p;
        }
    }
    return NULL;
}

/* ================================================================
 *  核心存取
 * ================================================================ */

/* 读取任意长度记录：out_len 返回记录长度（无记录为 0）；
   记录超过 size 时只拷贝前 size 字节 */
static int kv_read_any(nvs_store_t *store, const char *key,
                       void *buf, uint32_t size, size_t *out_len)
{
    struct fdb_blob blob;

    if (!store || !key || !buf || size == 0 || !out_len) return ERR_PARAM;

    os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    fdb_kv_get_blob(&store->kvdb, key, fdb_blob_make(&blob, buf, size));
    os_svc_mutex_unlock_recursive(store->mutex);

    *out_len = blob.saved.len;
    return ERR_OK;
}

/* 定长读取：记录长度与请求一致才算命中（缓冲内容可安全使用） */
static int kv_read(nvs_store_t *store, const char *key, void *buf, uint32_t size)
{
    size_t len;

    if (kv_read_any(store, key, buf, size, &len) != ERR_OK) return ERR_PARAM;

    return (len == size) ? ERR_OK : ERR_NOT_FOUND;
}

/* 写入记录（变长，整体覆盖同 key 旧值） */
static int kv_write(nvs_store_t *store, const char *key, const void *data, uint32_t size)
{
    struct fdb_blob blob;
    fdb_err_t ferr;

    if (!store || !key || !data || size == 0) return ERR_PARAM;

    os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    ferr = fdb_kv_set_blob(&store->kvdb, key, fdb_blob_make(&blob, data, size));
    os_svc_mutex_unlock_recursive(store->mutex);

    return fdb_to_err(ferr);
}

/* ================================================================
 *  无符号 32 位整数
 * ================================================================ */

int nvs_svc_get_u32(nvs_store_t *store, const char *key, uint32_t *val, uint32_t def)
{
    int ret = kv_read(store, key, val, sizeof(*val));

    if (ret == ERR_NOT_FOUND) {
        *val = def;   /* 无记录 / 长度不符：回退默认值 */
    }
    return ret;
}

int nvs_svc_set_u32(nvs_store_t *store, const char *key, uint32_t val)
{
    return kv_write(store, key, &val, sizeof(val));
}

/* ================================================================
 *  有符号 32 位整数
 * ================================================================ */

int nvs_svc_get_i32(nvs_store_t *store, const char *key, int32_t *val, int32_t def)
{
    int ret = kv_read(store, key, val, sizeof(*val));

    if (ret == ERR_NOT_FOUND) {
        *val = def;   /* 无记录 / 长度不符：回退默认值 */
    }
    return ret;
}

int nvs_svc_set_i32(nvs_store_t *store, const char *key, int32_t val)
{
    return kv_write(store, key, &val, sizeof(val));
}

/* ================================================================
 *  浮点数
 * ================================================================ */

int nvs_svc_get_float(nvs_store_t *store, const char *key, float *val, float def)
{
    uint32_t raw;
    int ret;

    if (!val) return ERR_PARAM;

    ret = kv_read(store, key, &raw, sizeof(raw));
    if (ret == ERR_OK) {
        memcpy(val, &raw, sizeof(*val));
    } else if (ret == ERR_NOT_FOUND) {
        *val = def;   /* 无记录 / 长度不符：回退默认值 */
    }
    return ret;
}

int nvs_svc_set_float(nvs_store_t *store, const char *key, float val)
{
    uint32_t raw;

    memcpy(&raw, &val, sizeof(raw));
    return kv_write(store, key, &raw, sizeof(raw));
}

/* ================================================================
 *  字符串
 * ================================================================ */

int nvs_svc_get_str(nvs_store_t *store, const char *key, char *buf, uint32_t size, const char *def)
{
    size_t len;

    if (kv_read_any(store, key, buf, size, &len) != ERR_OK) return ERR_PARAM;

    if (len == 0) {
        /* 无记录：回退默认串 */
        if (def) {
            strncpy(buf, def, size - 1u);
            buf[size - 1u] = '\0';
        } else {
            buf[0] = '\0';
        }
        return ERR_NOT_FOUND;
    }

    /* 记录可能不含终止符或被截断，确保以 '\0' 结尾 */
    if (len >= size) {
        buf[size - 1u] = '\0';
    } else if (buf[len - 1u] != '\0') {
        buf[len] = '\0';
    }
    return ERR_OK;
}

int nvs_svc_set_str(nvs_store_t *store, const char *key, const char *val)
{
    if (!val) return ERR_PARAM;

    return kv_write(store, key, val, (uint32_t)strlen(val) + 1u);
}

/* ================================================================
 *  二进制数据块
 * ================================================================ */

int nvs_svc_get_blob(nvs_store_t *store, const char *key, void *buf, uint32_t size)
{
    size_t len;

    if (kv_read_any(store, key, buf, size, &len) != ERR_OK) return ERR_PARAM;

    return (len > 0) ? ERR_OK : ERR_NOT_FOUND;
}

int nvs_svc_set_blob(nvs_store_t *store, const char *key, const void *data, uint32_t size)
{
    return kv_write(store, key, data, size);
}

/* ================================================================
 *  Key 管理
 * ================================================================ */

int nvs_svc_del(nvs_store_t *store, const char *key)
{
    fdb_err_t ferr;

    if (!store || !key) return ERR_PARAM;

    os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    ferr = fdb_kv_del(&store->kvdb, key);
    os_svc_mutex_unlock_recursive(store->mutex);

    if (ferr == FDB_KV_NAME_ERR) return ERR_NOT_FOUND;
    return fdb_to_err(ferr);
}

int nvs_svc_exists(nvs_store_t *store, const char *key)
{
    uint8_t dummy;
    size_t len;

    if (kv_read_any(store, key, &dummy, sizeof(dummy), &len) != ERR_OK) return 0;

    return (len > 0) ? 1 : 0;
}

int nvs_svc_count(nvs_store_t *store)
{
    int count = 0;

    if (!store || !store->initialized) return 0;

    os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    {
        struct fdb_kv_iterator itr;
        fdb_kv_iterator_init(&store->kvdb, &itr);
        while (fdb_kv_iterate(&store->kvdb, &itr)) {
            count++;
        }
    }
    os_svc_mutex_unlock_recursive(store->mutex);

    return count;
}

int nvs_svc_foreach(nvs_store_t *store, nvs_visitor_t visitor, void *arg)
{
    if (!store || !store->initialized || !visitor) return ERR_PARAM;

    os_svc_mutex_lock_recursive(store->mutex, OS_WAIT_FOREVER);
    {
        struct fdb_kv_iterator itr;
        fdb_kv_iterator_init(&store->kvdb, &itr);
        while (fdb_kv_iterate(&store->kvdb, &itr)) {
            visitor(itr.curr_kv.name, itr.curr_kv.value_len, arg);
        }
    }
    os_svc_mutex_unlock_recursive(store->mutex);

    return ERR_OK;
}
