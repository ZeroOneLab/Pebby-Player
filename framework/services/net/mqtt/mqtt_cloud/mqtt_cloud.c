/**
 * @file    mqtt_cloud.c
 * @brief   云平台契约的统一入口（纯转调，无平台知识、无全局状态）
 */

#include "mqtt_cloud.h"

#include "error_code.h"

int mqtt_cloud_init(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn)
{
    if (cloud == NULL || cloud->ops == NULL || cloud->ops->init == NULL ||
        conn == NULL)
        return ERR_PARAM;

    return cloud->ops->init(conn);
}

void mqtt_cloud_deinit(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn)
{
    if (cloud == NULL || cloud->ops == NULL || cloud->ops->deinit == NULL ||
        conn == NULL)
        return;

    cloud->ops->deinit(conn);
}

int mqtt_cloud_pack_report(const mqtt_cloud_t *cloud, mqtt_conn_cfg_t *conn,
                           const mqtt_prop_table_t *tbl, char *buf, uint16_t cap,
                           int *out_id, uint16_t *out_len)
{
    if (conn == NULL || tbl == NULL || buf == NULL || out_len == NULL)
        return ERR_PARAM;
    if (cloud == NULL || cloud->ops == NULL || cloud->ops->pack_report == NULL)
        return ERR_NOT_SUPPORT;

    return cloud->ops->pack_report(conn, tbl, buf, cap, out_id, out_len);
}

int mqtt_cloud_pack_reply(const mqtt_cloud_t *cloud, char *buf, uint16_t cap,
                          int id, int code, const char *msg, uint16_t *out_len)
{
    if (buf == NULL || out_len == NULL)
        return ERR_PARAM;
    if (cloud == NULL || cloud->ops == NULL || cloud->ops->pack_reply == NULL)
        return ERR_NOT_SUPPORT;

    return cloud->ops->pack_reply(buf, cap, id, code, msg, out_len);
}

int mqtt_cloud_handle_downlink(const mqtt_cloud_t *cloud,
                               const mqtt_prop_table_t *tbl, const char *json,
                               uint16_t len, int *out_id)
{
    if (tbl == NULL || json == NULL || len == 0u)
        return ERR_PARAM;
    if (cloud == NULL || cloud->ops == NULL ||
        cloud->ops->handle_downlink == NULL)
        return ERR_NOT_SUPPORT;

    return cloud->ops->handle_downlink(tbl, json, len, out_id);
}
