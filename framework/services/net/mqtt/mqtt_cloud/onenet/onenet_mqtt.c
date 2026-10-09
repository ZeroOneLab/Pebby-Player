/**
 * @file    onenet_mqtt.c
 * @brief   OneNET 物模型 MQTT 适配实现
 */

#include "onenet_mqtt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base64.h"
#include "cJSON.h"
#include "hmac_sha1.h"
#include "url_encode.h"
#include "error_code.h"
#include "os_svc.h"
#include "time_svc.h"

#define LOG_TAG "onenet"
#include "log_svc.h"

/** OneNET Token 的 API 版本 */
#define ONENET_API_VERSION      "2018-10-31"

/* 上报报文 id 计数 */
static uint32_t s_report_seq;

/* 主题模板：按语义枚举展开（%s = username，%s = client_id） */
static const char *const s_topic_fmt[MQTT_TOPIC_COUNT] = {
    [MQTT_TOPIC_PROPERTY_POST]       = "$sys/%s/%s/thing/property/post",
    [MQTT_TOPIC_PROPERTY_POST_REPLY] = "$sys/%s/%s/thing/property/post/reply",
    [MQTT_TOPIC_PROPERTY_SET]        = "$sys/%s/%s/thing/property/set",
    [MQTT_TOPIC_PROPERTY_SET_REPLY]  = "$sys/%s/%s/thing/property/set_reply",
};

/* Token 计算：各缓冲容量按最坏输入推算（资源串 82 B、签名原文 115 B、Base64 28 B） */
static int onenet_token(const char *product_id, const char *dev_name,
                        const char *secret, uint32_t et,
                        char *out, size_t size)
{
    char               res[96];             /* 82 B 上限      */
    char               url_res[128];        /* 86 B 上限      */
    char               et_str[16];          /* 10 位时间戳    */
    char               sign_src[160];       /* 115 B 上限     */
    char               sign_b64[48];        /* 28 B 上限      */
    char               url_sign[64];        /* 32 B 上限      */
    uint8_t            key_raw[96];         /* 128 B Base64 → 96 B */
    uint8_t            digest[HMAC_SHA1_DIGEST_SIZE];
    base64_decodestate ds;
    base64_encodestate es;
    int                ret = ERR_OK;
    int                n;
    int                key_len;
    int                b64_len;

    if (out == NULL || size == 0u || product_id == NULL || dev_name == NULL ||
        secret == NULL || secret[0] == '\0' || et == 0u)
        return ERR_PARAM;

    n = snprintf(res, sizeof(res), "products/%s/devices/%s", product_id, dev_name);
    if (n < 0 || n >= (int)sizeof(res))
        return ERR_RANGE;

    n = snprintf(et_str, sizeof(et_str), "%lu", (unsigned long)et);
    if (n < 0 || n >= (int)sizeof(et_str))
        return ERR_RANGE;

    /* 签名原文：et \n sha1 \n res \n version */
    n = snprintf(sign_src, sizeof(sign_src), "%s\nsha1\n%s\n%s",
                 et_str, res, ONENET_API_VERSION);
    if (n < 0 || n >= (int)sizeof(sign_src))
        return ERR_RANGE;

    /* 设备密钥是 Base64 文本：先解码，再作 HMAC 的 key */
    base64_init_decodestate(&ds);
    key_len = base64_decode_block(secret, (int)strlen(secret),
                                  (char *)key_raw, &ds);
    if (key_len <= 0 || (unsigned)key_len > sizeof(key_raw)) {
        ret = ERR_FAULT;
        goto wipe;
    }

    hmac_sha1(key_raw, (uint32_t)key_len, (const uint8_t *)sign_src,
              (uint32_t)strlen(sign_src), digest);

    base64_init_encodestate(&es);
    b64_len  = base64_encode_block((const char *)digest, HMAC_SHA1_DIGEST_SIZE,
                                   sign_b64, &es);
    b64_len += base64_encode_blockend(sign_b64 + b64_len, &es);
    if (b64_len > 0 && sign_b64[b64_len - 1] == '\n')   /* libb64 末尾带换行 */
        sign_b64[--b64_len] = '\0';
    else
        sign_b64[b64_len] = '\0';

    if (url_encode(res, url_res, sizeof(url_res)) < 0 ||
        url_encode(sign_b64, url_sign, sizeof(url_sign)) < 0) {
        ret = ERR_RANGE;
        goto wipe;
    }

    n = snprintf(out, size, "version=%s&res=%s&et=%s&method=sha1&sign=%s",
                 ONENET_API_VERSION, url_res, et_str, url_sign);
    ret = (n >= 0 && n < (int)size) ? ERR_OK : ERR_RANGE;

wipe:
    /* 密钥与摘要不留栈：本函数是设备密钥唯一的落地处 */
    memset(key_raw, 0, sizeof(key_raw));
    memset(digest, 0, sizeof(digest));
    memset(sign_b64, 0, sizeof(sign_b64));
    return ret;
}

/* ================================================================
 *  平台实现：init / deinit
 * ================================================================ */

static int onenet_init(mqtt_conn_cfg_t *conn)
{
    uint32_t et = 0;
    int      ret;

    if (conn == NULL)
        return ERR_PARAM;

    (void)snprintf(conn->host, sizeof(conn->host), "%s", "mqtts.heclouds.com");
    conn->port = 1883u;

    /* 主题：按语义枚举一次性生成（模板为空的槽位写空串） */
    for (unsigned i = 0; i < (unsigned)MQTT_TOPIC_COUNT; i++) {
        if (s_topic_fmt[i] == NULL) {
            conn->topic[i][0] = '\0';
            continue;
        }
        if (snprintf(conn->topic[i], sizeof(conn->topic[0]), s_topic_fmt[i],
                     conn->username, conn->client_id) >=
            (int)sizeof(conn->topic[0])) {
            LOG_E("topic[%u] too long", i);
            return ERR_RANGE;
        }
    }

    /* 凭据：Token = f(身份, 密钥, 当前时间 + 有效期)，每次调用都重算 */
    if (conn->secret[0] == '\0' || conn->credential_valid_s == 0u) {
        LOG_E("secret / credential_valid_s not set by application");
        return ERR_PARAM;
    }
    if (time_svc_get_epoch(&et) != ERR_OK || et == 0u) {
        LOG_W("token deferred: trusted time not ready");
        return ERR_AGAIN;               /* 时间源未就绪：调用方稍后重试 */
    }

    ret = onenet_token(conn->username, conn->client_id, conn->secret,
                       et + conn->credential_valid_s,
                       conn->password, sizeof(conn->password));
    if (ret != ERR_OK) {
        LOG_E("token build failed: %s", err_code_name(ret));
        return ret;
    }

    LOG_I("onenet ready: pid=%s dev=%s", conn->username, conn->client_id);
    return ERR_OK;
}

static void onenet_deinit(mqtt_conn_cfg_t *conn)
{
    if (conn == NULL)
        return;

    memset(conn->password, 0, sizeof(conn->password));
    for (unsigned i = 0; i < (unsigned)MQTT_TOPIC_COUNT; i++)
        conn->topic[i][0] = '\0';
}

/* ================================================================
 *  上报组包：{"id":"N","version":"1.0","params":{"<属性>":{"value":V},...}}
 * ================================================================ */

/* 组包：按报文顺序一路 snprintf 写下去，装不下返回 ERR_RANGE */
static int onenet_pack_report(mqtt_conn_cfg_t *conn, const mqtt_prop_table_t *tbl,
                              char *buf, uint16_t cap, int *out_id,
                              uint16_t *out_len)
{
    int     size;
    int     pos = 0;
    int     n;
    int     id;
    uint8_t written = 0u;

    if (conn == NULL || tbl == NULL || tbl->props == NULL ||
        buf == NULL || out_len == NULL)
        return ERR_PARAM;

    size = (int)cap;
    id   = (int)++s_report_seq;

    /* 报文头：id 每次上报自增，平台按它对上应答 */
    n = snprintf(buf + pos, (size_t)(size - pos),
                 "{\"id\":\"%d\",\"version\":\"1.0\",\"params\":{", id);
    if (n < 0 || n >= size - pos)
        return ERR_RANGE;
    pos += n;

    for (uint16_t i = 0u; i < tbl->count; i++) {
        const mqtt_property_t *p = &tbl->props[i];
        mqtt_val_t             v;

        if (!(p->flags & MQTT_PROP_REPORT))
            continue;                               /* 不上报的属性跳过 */
        if (mqtt_prop_read(tbl, i, &v) != ERR_OK)
            continue;                               /* 采样失败跳过（类型由描述符定） */

        n = snprintf(buf + pos, (size_t)(size - pos), "%s\"%s\":{\"value\":",
                     written ? "," : "", p->identifier);
        if (n < 0 || n >= size - pos)
            return ERR_RANGE;
        pos += n;

        switch (p->type) {
        case MQTT_DATA_TYPE_BOOL:
            n = snprintf(buf + pos, (size_t)(size - pos), "%s",
                         v.value.bool_val ? "true" : "false");
            break;

        case MQTT_DATA_TYPE_U32:
            n = snprintf(buf + pos, (size_t)(size - pos), "%lu",
                         (unsigned long)v.value.u32_val);
            break;

        case MQTT_DATA_TYPE_S32:
            n = snprintf(buf + pos, (size_t)(size - pos), "%ld",
                         (long)v.value.s32_val);
            break;

        case MQTT_DATA_TYPE_F32: {
            /* 小数位由描述符给，缺省 2 位，上限 6 位 */
            int dec = (p->dec >= 0) ? p->dec : 2;

            if (dec > 6)
                dec = 6;
            n = snprintf(buf + pos, (size_t)(size - pos), "%.*f", dec,
                         (double)v.value.f32_val);
            break;
        }

        case MQTT_DATA_TYPE_STR:
            /* 属性串都是本层常量标识符，不做转义 */
            n = snprintf(buf + pos, (size_t)(size - pos), "\"%s\"",
                         (v.value.str_val != NULL) ? v.value.str_val : "");
            break;

        default:
            return ERR_PARAM;
        }
        if (n < 0 || n >= size - pos)
            return ERR_RANGE;
        pos += n;

        n = snprintf(buf + pos, (size_t)(size - pos), "}");
        if (n < 0 || n >= size - pos)
            return ERR_RANGE;
        pos += n;

        written++;
    }

    if (written == 0u)
        return ERR_EMPTY;                           /* 无属性可报 */

    n = snprintf(buf + pos, (size_t)(size - pos), "}}");
    if (n < 0 || n >= size - pos)
        return ERR_RANGE;
    pos += n;

    if (out_id != NULL)
        *out_id = id;
    *out_len = (uint16_t)pos;

    return ERR_OK;
}

/* ================================================================
 *  应答组包：{"id":"N","code":C,"msg":"M"}
 * ================================================================ */

static int onenet_pack_reply(char *buf, uint16_t cap, int id, int code,
                             const char *msg, uint16_t *out_len)
{
    int n;

    if (buf == NULL || out_len == NULL)
        return ERR_PARAM;

    n = snprintf(buf, cap, "{\"id\":\"%d\",\"code\":%d,\"msg\":\"%s\"}",
                 id, code, (msg != NULL) ? msg : "");
    if (n < 0 || n >= (int)cap)
        return ERR_RANGE;

    *out_len = (uint16_t)n;
    return ERR_OK;
}

/* ================================================================
 *  下行处理：解 {"id","params"} → 逐属性写表
 * ================================================================ */

static int onenet_handle_downlink(const mqtt_prop_table_t *tbl, const char *json,
                                  uint16_t len, int *out_id)
{
    cJSON *root;
    cJSON *params;
    cJSON *item;
    int    applied = 0;
    int    ret     = ERR_OK;

    if (tbl == NULL || json == NULL || len == 0u)
        return ERR_PARAM;

    root = cJSON_ParseWithLength(json, len);
    if (root == NULL)
        return ERR_FRAME;

    /* id：OneNET 用字符串承载（内容为数字），也兼容数字型 */
    item = cJSON_GetObjectItem(root, "id");
    if (out_id != NULL) {
        if (cJSON_IsString(item) && item->valuestring != NULL)
            *out_id = atoi(item->valuestring);
        else if (cJSON_IsNumber(item))
            *out_id = item->valueint;
        else
            *out_id = 0;
    }

    params = cJSON_GetObjectItem(root, "params");
    if (!cJSON_IsObject(params)) {
        cJSON_Delete(root);
        return ERR_FRAME;
    }

    for (item = params->child; item != NULL; item = item->next) {
        int r;

        if (item->string == NULL)
            continue;
        r = mqtt_prop_set_by_identifier(tbl, item, item->string);
        if (r == ERR_OK)
            applied++;
        else if (r == ERR_FAIL)
            ret = ERR_FAIL;         /* 类型不符 / set 失败：继续写其余属性 */
        /* ERR_NOT_FOUND：本表不认识的属性，跳过 */
    }

    cJSON_Delete(root);

    if (applied == 0)
        return (ret == ERR_FAIL) ? ERR_FAIL : ERR_NOT_FOUND;
    return ret;
}

/* ================================================================
 *  平台实例
 * ================================================================ */

static const mqtt_cloud_ops_t s_onenet_ops = {
    .name            = "onenet",
    .init            = onenet_init,
    .deinit          = onenet_deinit,
    .pack_report     = onenet_pack_report,
    .pack_reply      = onenet_pack_reply,
    .handle_downlink = onenet_handle_downlink,
};

const mqtt_cloud_t mqtt_cloud_onenet = {
    .ops  = &s_onenet_ops,
    .name = "onenet",
};
