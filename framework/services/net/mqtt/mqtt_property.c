/**
 * @file    mqtt_property.c
 * @brief   属性表（物模型）实现 —— 上行取值 + 下行写入 + 表级上报计时
 */

#include "mqtt_property.h"

#include <string.h>

#include "cJSON.h"
#include "error_code.h"
#include "os_svc.h"

#define LOG_TAG "mqtt_prop"
#include "log_svc.h"

/* 取表的状态，并校验状态确属本表（防串表计时） */
static mqtt_prop_state_t *prop_state(const mqtt_prop_table_t *tbl)
{
    if (tbl == NULL || tbl->state == NULL || tbl->state->tbl != tbl)
        return NULL;
    return tbl->state;
}

/* 按标识符查描述符 */
static const mqtt_property_t *prop_find(const mqtt_prop_table_t *tbl,
                                        const char *identifier)
{
    if (tbl == NULL || tbl->props == NULL || identifier == NULL)
        return NULL;

    for (uint16_t i = 0; i < tbl->count; i++) {
        if (tbl->props[i].identifier != NULL &&
            strcmp(tbl->props[i].identifier, identifier) == 0)
            return &tbl->props[i];
    }
    return NULL;
}

/* 从 JSON 节点取值到载体（按描述符类型校验） */
static int json_to_val(mqtt_data_type_t type, const cJSON *item, mqtt_val_t *out)
{
    if (item == NULL || out == NULL)
        return ERR_PARAM;

    switch (type) {
    case MQTT_DATA_TYPE_BOOL:
        if (!cJSON_IsBool(item))
            return ERR_FAIL;
        out->type         = MQTT_DATA_TYPE_BOOL;
        out->value.bool_val = cJSON_IsTrue(item) ? true : false;
        return ERR_OK;

    case MQTT_DATA_TYPE_U32:
        if (!cJSON_IsNumber(item))
            return ERR_FAIL;
        out->type        = MQTT_DATA_TYPE_U32;
        out->value.u32_val = (uint32_t)item->valuedouble;
        return ERR_OK;

    case MQTT_DATA_TYPE_S32:
        if (!cJSON_IsNumber(item))
            return ERR_FAIL;
        out->type        = MQTT_DATA_TYPE_S32;
        out->value.s32_val = (int32_t)item->valuedouble;
        return ERR_OK;

    case MQTT_DATA_TYPE_F32:
        if (!cJSON_IsNumber(item))
            return ERR_FAIL;
        out->type        = MQTT_DATA_TYPE_F32;
        out->value.f32_val = (float)item->valuedouble;
        return ERR_OK;

    case MQTT_DATA_TYPE_STR:
        if (!cJSON_IsString(item))
            return ERR_FAIL;
        out->type         = MQTT_DATA_TYPE_STR;
        out->value.str_val = (item->valuestring != NULL) ? item->valuestring : "";
        return ERR_OK;

    default:
        return ERR_FAIL;
    }
}

int mqtt_prop_set_by_identifier(const mqtt_prop_table_t *tbl,
                                const void *json_item, const char *identifier)
{
    const mqtt_property_t *prop;
    const cJSON           *item = (const cJSON *)json_item;
    const cJSON           *val;
    mqtt_val_t             v;

    if (identifier == NULL || item == NULL)
        return ERR_PARAM;

    prop = prop_find(tbl, identifier);
    if (prop == NULL)
        return ERR_NOT_FOUND;           /* 表中无此属性 */
    if (!(prop->flags & MQTT_PROP_SETABLE) || prop->set == NULL)
        return ERR_NOT_FOUND;           /* 非可写属性：不接受下行写入 */

    /* 取值支持裸值与物模型形态 {"value":..} 两种 */
    val = cJSON_GetObjectItem(item, "value");
    if (val == NULL)
        val = item;

    if (json_to_val(prop->type, val, &v) != ERR_OK)
        return ERR_FAIL;                /* 类型不符 */

    return prop->set(prop->arg, &v);
}

/* ================================================================
 *  上行读取
 * ================================================================ */

/* 读一个属性：类型按描述符填，值由 get 回调填 */
int mqtt_prop_read(const mqtt_prop_table_t *tbl, uint16_t index, mqtt_val_t *out)
{
    const mqtt_property_t *p;

    if (tbl == NULL || out == NULL || tbl->props == NULL || index >= tbl->count)
        return ERR_PARAM;

    p = &tbl->props[index];
    if (p->get == NULL)
        return ERR_NOT_FOUND;

    out->type = p->type;
    return p->get(p->arg, out);
}

/* ================================================================
 *  上报计时
 * ================================================================ */

/* 到期判定：到期即记录本次上报时刻 */
int mqtt_prop_report_due(const mqtt_prop_table_t *tbl)
{
    mqtt_prop_state_t *st = prop_state(tbl);
    uint32_t           now;

    if (st == NULL)
        return 0;

    if (st->period_ms == MQTT_PROP_PERIOD_NEVER)
        return 0;

    now = os_svc_get_tick_ms();

    if (st->period_ms == 0u ||          /* 周期 0：每拍都到期       */
        st->last_ms == 0u ||            /* 从未上报：首拍立即报一次 */
        (uint32_t)(now - st->last_ms) >= st->period_ms) {
        st->last_ms = now;
        return 1;
    }
    return 0;                           /* 无符号差值比较，天然处理回绕 */
}

/* 设置上报周期：归一后清零计时，使新周期下一拍生效 */
int mqtt_prop_set_period(const mqtt_prop_table_t *tbl, uint32_t period_ms)
{
    mqtt_prop_state_t *st = prop_state(tbl);
    uint32_t           eff;

    if (st == NULL)
        return ERR_PARAM;

    eff = MQTT_PROP_PERIOD_CLAMP(period_ms);
    if (eff != period_ms) {
        LOG_W("%s: period %ums too small, use %ums", tbl->name,
              (unsigned)period_ms, (unsigned)eff);
    }

    st->period_ms = eff;
    st->last_ms   = 0u;
    return ERR_OK;
}

/* 取当前生效周期 */
uint32_t mqtt_prop_get_period(const mqtt_prop_table_t *tbl)
{
    const mqtt_prop_state_t *st = prop_state(tbl);

    return (st != NULL) ? st->period_ms : 0u;
}
