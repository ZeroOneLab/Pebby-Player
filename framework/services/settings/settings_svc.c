/**
 * @file    settings_svc.c
 * @brief   参数设置管理服务 —— 表驱动实现
 */

#include "settings_svc.h"

#define LOG_TAG "settings_svc"

#include <string.h>

#include "error_code.h"
#include "log_svc.h"

/* ================================================================
 *  内部常量
 * ================================================================ */

#define SETTINGS_STR_CMP_MAX    64u     /**< 字符串"值未变化"比较缓冲上限 */

/* ================================================================
 *  内部工具
 * ================================================================ */

/** 数值类型对应的变量字节数（STR 返回 0，容量由表项指定） */
static uint16_t type_size(param_type_t type)
{
    switch (type) {
    case PARAM_TYPE_U8:    return (uint16_t)sizeof(uint8_t);
    case PARAM_TYPE_U16:   return (uint16_t)sizeof(uint16_t);
    case PARAM_TYPE_U32:   return (uint16_t)sizeof(uint32_t);
    case PARAM_TYPE_I16:   return (uint16_t)sizeof(int16_t);
    case PARAM_TYPE_I32:   return (uint16_t)sizeof(int32_t);
    case PARAM_TYPE_FLOAT: return (uint16_t)sizeof(float);
    default:               return 0;
    }
}

/** 参数值 → double（用于范围校验；仅数值类型） */
static double num_to_double(param_type_t type, const param_val_t *n)
{
    switch (type) {
    case PARAM_TYPE_U8:    return (double)n->u8;
    case PARAM_TYPE_U16:   return (double)n->u16;
    case PARAM_TYPE_U32:   return (double)n->u32;
    case PARAM_TYPE_I16:   return (double)n->i16;
    case PARAM_TYPE_I32:   return (double)n->i32;
    case PARAM_TYPE_FLOAT: return (double)n->f32;
    default:               return 0.0;
    }
}

/** 绑定变量当前值 → double（仅数值类型） */
static double var_to_double(const param_item_t *it)
{
    switch (it->type) {
    case PARAM_TYPE_U8:    return (double)(*(uint8_t  *)it->var);
    case PARAM_TYPE_U16:   return (double)(*(uint16_t *)it->var);
    case PARAM_TYPE_U32:   return (double)(*(uint32_t *)it->var);
    case PARAM_TYPE_I16:   return (double)(*(int16_t  *)it->var);
    case PARAM_TYPE_I32:   return (double)(*(int32_t  *)it->var);
    case PARAM_TYPE_FLOAT: return (double)(*(float    *)it->var);
    default:               return 0.0;
    }
}

/** 默认值 → double（仅数值类型） */
static double def_to_double(const param_item_t *it)
{
    return num_to_double(it->type, &it->def);
}

/** double → 绑定变量（仅数值类型；截断到对应宽度） */
static void var_store_double(const param_item_t *it, double v)
{
    switch (it->type) {
    case PARAM_TYPE_U8:    *(uint8_t  *)it->var = (uint8_t)v;  break;
    case PARAM_TYPE_U16:   *(uint16_t *)it->var = (uint16_t)v; break;
    case PARAM_TYPE_U32:   *(uint32_t *)it->var = (uint32_t)v; break;
    case PARAM_TYPE_I16:   *(int16_t  *)it->var = (int16_t)v;  break;
    case PARAM_TYPE_I32:   *(int32_t  *)it->var = (int32_t)v;  break;
    case PARAM_TYPE_FLOAT: *(float    *)it->var = (float)v;    break;
    default:               break;
    }
}

/** 某个数值是否落在 [min, max]（仅数值类型；NaN 不满足，视为越界） */
static uint8_t num_in_range(const param_item_t *it, double v)
{
    return (uint8_t)((v >= num_to_double(it->type, &it->min)) &&
                     (v <= num_to_double(it->type, &it->max)));
}

/** 当前值是否落在 [min, max]（字符串无范围概念，恒为真） */
static uint8_t item_in_range(const param_item_t *it)
{
    if (it->type == PARAM_TYPE_STR) {
        return 1;
    }
    return num_in_range(it, var_to_double(it));
}

/** 把绑定变量恢复为默认值 */
static void item_set_default(const param_item_t *it)
{
    if (it->type == PARAM_TYPE_STR) {
        char *buf = (char *)it->var;
        strncpy(buf, it->def.str, (size_t)it->size - 1u);
        buf[it->size - 1u] = '\0';
        return;
    }
    var_store_double(it, def_to_double(it));
}

/* 从存储读取数值参数（按类型分类读取，统一转 double）；
   读到有效记录返回 1，否则返回 0（无记录 / 长度不符 / 存储不可用） */
static uint8_t store_read_num(nvs_store_t *store, const param_item_t *it, double *out)
{
    switch (it->type) {
    case PARAM_TYPE_U8:
    case PARAM_TYPE_U16:
    case PARAM_TYPE_U32: {
        uint32_t v;
        if (nvs_svc_get_u32(store, it->key, &v, 0) != ERR_OK) return 0;
        *out = (double)v;
        return 1;
    }
    case PARAM_TYPE_I16:
    case PARAM_TYPE_I32: {
        int32_t v;
        if (nvs_svc_get_i32(store, it->key, &v, 0) != ERR_OK) return 0;
        *out = (double)v;
        return 1;
    }
    case PARAM_TYPE_FLOAT: {
        float v;
        if (nvs_svc_get_float(store, it->key, &v, 0.0f) != ERR_OK) return 0;
        *out = (double)v;
        return 1;
    }
    default:
        return 0;
    }
}

/* 读取单个参数：存储 → 变量（缺记录 / 长度不符 / 越界 → 默认值，不写存储） */
static void item_read(nvs_store_t *store, const param_item_t *it)
{
    double v;

    if (it->type == PARAM_TYPE_STR) {
        char *buf = (char *)it->var;
        if (store) {
            (void)nvs_svc_get_str(store, it->key, buf, it->size, it->def.str);
        } else {
            strncpy(buf, it->def.str, (size_t)it->size - 1u);
        }
        buf[it->size - 1u] = '\0';
        return;
    }

    if (!store || !store_read_num(store, it, &v)) {
        v = def_to_double(it);
    } else if (!num_in_range(it, v)) {
        LOG_W("load \"%s\": out of range, fallback to default", it->key);
        v = def_to_double(it);
    }
    var_store_double(it, v);
}

/* 数值参数写入存储（按类型截断到对应宽度后存储） */
static int store_write_num(nvs_store_t *store, const param_item_t *it, double v)
{
    switch (it->type) {
    case PARAM_TYPE_U8:    return nvs_svc_set_u32(store, it->key, (uint32_t)(uint8_t)v);
    case PARAM_TYPE_U16:   return nvs_svc_set_u32(store, it->key, (uint32_t)(uint16_t)v);
    case PARAM_TYPE_U32:   return nvs_svc_set_u32(store, it->key, (uint32_t)v);
    case PARAM_TYPE_I16:   return nvs_svc_set_i32(store, it->key, (int32_t)(int16_t)v);
    case PARAM_TYPE_I32:   return nvs_svc_set_i32(store, it->key, (int32_t)v);
    case PARAM_TYPE_FLOAT: return nvs_svc_set_float(store, it->key, (float)v);
    default:               return ERR_NOT_SUPPORT;
    }
}

/* 写入单个参数：变量 → 存储（值未变化时跳过，保护 Flash）；
   调用前保证 store 非 NULL 且当前值在范围内 */
static int item_write(nvs_store_t *store, const param_item_t *it)
{
    double cur, old;

    if (it->type == PARAM_TYPE_STR) {
        const char *str = (const char *)it->var;
        char tmp[SETTINGS_STR_CMP_MAX];
        /* 缓冲区容量大于比较上限时不做"值未变化"判断，直接写入 */
        if ((uint32_t)it->size <= SETTINGS_STR_CMP_MAX) {
            int r = nvs_svc_get_str(store, it->key, tmp, SETTINGS_STR_CMP_MAX, NULL);
            tmp[SETTINGS_STR_CMP_MAX - 1u] = '\0';   /* 异常超长记录兜底，保证可安全比较 */
            if (r == ERR_OK && strcmp(tmp, str) == 0) {
                return ERR_OK;
            }
        }
        return nvs_svc_set_str(store, it->key, str);
    }

    /* 数值类型：当前值与存储值同为 double，可直接比较（同一来源，无运算误差） */
    cur = var_to_double(it);
    if (store_read_num(store, it, &old) && old == cur) {
        return ERR_OK;      /* 值未变化：跳过写入，保护 Flash */
    }
    return store_write_num(store, it, cur);
}

/** 参数表项合法性校验（register 时逐项检查） */
static int item_check(const param_item_t *it)
{
    if (!it->key || !it->var) {
        return ERR_PARAM;
    }

    switch (it->type) {
    case PARAM_TYPE_U8:
    case PARAM_TYPE_U16:
    case PARAM_TYPE_U32:
    case PARAM_TYPE_I16:
    case PARAM_TYPE_I32:
    case PARAM_TYPE_FLOAT: {
        double lo, hi, dv;
        if (it->size != type_size(it->type)) {
            return ERR_PARAM;   /* 宏类型与绑定变量大小不匹配 */
        }
        lo = num_to_double(it->type, &it->min);
        hi = num_to_double(it->type, &it->max);
        dv = num_to_double(it->type, &it->def);
        if (!(lo <= hi) || !(dv >= lo && dv <= hi)) {
            return ERR_PARAM;   /* 范围非法，或默认值不在范围内 */
        }
        break;
    }
    case PARAM_TYPE_STR:
        if (!it->def.str || it->size == 0 ||
            strlen(it->def.str) >= (size_t)it->size) {
            return ERR_PARAM;   /* 默认串缺失或超出缓冲区容量 */
        }
        break;
    default:
        return ERR_PARAM;       /* PARAM_TYPE_NONE：未按宏构造 */
    }
    return ERR_OK;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 注册参数组：校验表项并绑定 store / 表 / 数量 */
int settings_svc_register(settings_group_t *group, nvs_store_t *store,
                          const param_item_t *table, uint16_t count)
{
    uint16_t i, j;

    if (!group || !table || count == 0) {
        LOG_E("register: invalid group or table");
        return ERR_PARAM;
    }

    for (i = 0; i < count; i++) {
        if (item_check(&table[i]) != ERR_OK) {
            LOG_E("register: item[%u] \"%s\" invalid", (unsigned)i,
                  table[i].key ? table[i].key : "(null)");
            return ERR_PARAM;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(table[i].key, table[j].key) == 0) {
                LOG_E("register: duplicated key \"%s\" (item[%u])",
                      table[i].key, (unsigned)i);
                return ERR_PARAM;
            }
        }
    }

    group->store = store;
    group->table = table;
    group->count = count;

    LOG_I("register: %u param(s), store %s", (unsigned)count, store ? "ready" : "absent");
    return ERR_OK;
}

/* 加载整组参数：存储 → 变量 → 应用钩子 */
int settings_svc_load(settings_group_t *group)
{
    uint16_t i;

    if (!group || !group->table || group->count == 0) {
        return ERR_NOT_READY;
    }

    for (i = 0; i < group->count; i++) {
        item_read(group->store, &group->table[i]);
        if (group->table[i].apply) {
            group->table[i].apply(&group->table[i]);
        }
    }

    LOG_I("load: %u param(s) applied", (unsigned)group->count);
    return ERR_OK;
}

/* 保存单个参数：变量 → 存储 */
int settings_svc_save(settings_group_t *group, uint16_t index)
{
    const param_item_t *it;

    if (!group || !group->table || group->count == 0) {
        return ERR_NOT_READY;
    }
    if (index >= group->count) {
        return ERR_RANGE;
    }
    if (!group->store) {
        LOG_W("save \"%s\": no store, skipped", group->table[index].key);
        return ERR_NOT_READY;
    }

    it = &group->table[index];
    if (!item_in_range(it)) {
        LOG_E("save \"%s\": value out of range, rejected", it->key);
        return ERR_RANGE;
    }
    return item_write(group->store, it);
}

/* 保存整组参数：逐项 save */
int settings_svc_save_all(settings_group_t *group)
{
    uint16_t i;
    int ret = ERR_OK;

    if (!group || !group->table || group->count == 0) {
        return ERR_NOT_READY;
    }

    for (i = 0; i < group->count; i++) {
        int r = settings_svc_save(group, i);
        if (r != ERR_OK && ret == ERR_OK) {
            ret = r;    /* 记录首个失败，继续处理其余项 */
        }
    }
    return ret;
}

/* 恢复单个参数出厂值：删记录 → 回默认值 → 应用钩子 */
int settings_svc_reset(settings_group_t *group, uint16_t index)
{
    const param_item_t *it;

    if (!group || !group->table || group->count == 0) {
        return ERR_NOT_READY;
    }
    if (index >= group->count) {
        return ERR_RANGE;
    }

    it = &group->table[index];

    /* 先清除存储记录：删除失败则不做任何变更，保持"存储与当前状态一致" */
    if (group->store) {
        int r = nvs_svc_del(group->store, it->key);
        if (r != ERR_OK && r != ERR_NOT_FOUND) {
            LOG_E("reset \"%s\": del failed (%d)", it->key, r);
            return r;
        }
    }

    item_set_default(it);
    if (it->apply) {
        it->apply(it);
    }
    return ERR_OK;
}

/* 恢复整组参数出厂值 */
int settings_svc_reset_all(settings_group_t *group)
{
    uint16_t i;
    int ret = ERR_OK;

    if (!group || !group->table || group->count == 0) {
        return ERR_NOT_READY;
    }

    for (i = 0; i < group->count; i++) {
        int r = settings_svc_reset(group, i);
        if (r != ERR_OK && ret == ERR_OK) {
            ret = r;
        }
    }
    if (ret == ERR_OK) {
        LOG_I("reset_all: %u param(s) restored to default", (unsigned)group->count);
    } else {
        LOG_W("reset_all: failed (%d)", ret);
    }
    return ret;
}
