/**
 * @file    ir_remote.c
 * @brief   红外遥控接收驱动实现 —— 边沿钩子 → NEC 解码 → 事件槽
 *
 * 数据流：bsp_exti 边沿中断 → ir_edge_hook 换算段电平/时长 →
 *         ir_nec_feed 状态机 → 完成帧写入事件槽（last + pending）。
 */

#include "ir_remote.h"

#include <string.h>

#include "common.h"
#include "error_code.h"

#include "bsp_exti.h"

#define LOG_TAG "ir_remote"
#include "log_svc.h"

/* ================================================================
 *  全局注册表
 * ================================================================ */

#define IR_REMOTE_REGISTRY_MAX  4u   /**< 注册表容量 */

static ir_remote_dev_t *s_registry[IR_REMOTE_REGISTRY_MAX];

/* 注册设备到全局注册表 */
int ir_remote_registry_add(ir_remote_dev_t *dev)
{
    if (!dev) return ERR_PARAM;

    for (uint8_t i = 0; i < IR_REMOTE_REGISTRY_MAX; i++) {
        if (s_registry[i] == NULL) {
            s_registry[i] = dev;
            return ERR_OK;
        }
    }
    return ERR_FULL;
}

/* 统计已注册设备数量 */
uint8_t ir_remote_registry_get_count(void)
{
    uint8_t count = 0;

    for (uint8_t i = 0; i < IR_REMOTE_REGISTRY_MAX; i++) {
        if (s_registry[i]) count++;
    }
    return count;
}

/* 按名称查找设备 */
ir_remote_dev_t *ir_remote_registry_find(const char *name)
{
    if (!name) return NULL;

    for (uint8_t i = 0; i < IR_REMOTE_REGISTRY_MAX; i++) {
        if (s_registry[i] && strcmp(s_registry[i]->name, name) == 0)
            return s_registry[i];
    }
    return NULL;
}

/* 按索引取设备 */
ir_remote_dev_t *ir_remote_registry_get_by_index(uint8_t index)
{
    if (index >= IR_REMOTE_REGISTRY_MAX) return NULL;
    return s_registry[index];
}

/* ================================================================
 *  边沿回调（EXTI 中断上下文）
 * ================================================================ */

static void ir_edge_hook(uint8_t idx, uint8_t level, uint32_t duration_us, void *arg)
{
    ir_remote_dev_t *dev = (ir_remote_dev_t *)arg;
    ir_nec_frame_t   frame;

    UNUSED(idx);

    /* BSP 报"边沿后的新电平"，解码器吃"边沿前段"的电平（相反） */
    if (ir_nec_feed(&dev->dec, (uint8_t)(level == 0u ? 1u : 0u),
                    duration_us, &frame) == ERR_OK) {
        dev->last.addr   = frame.addr;    /* 先填内容，后置标志（查询侧相反） */
        dev->last.cmd    = frame.cmd;
        dev->last.repeat = frame.repeat;
        dev->pending     = 1u;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 创建设备：初始化捕获通道并注册边沿回调 */
int ir_remote_create(ir_remote_dev_t *dev, const char *name, uint8_t exti_idx)
{
    if (!dev || !name) return ERR_PARAM;

    memset(dev, 0, sizeof(*dev));
    dev->name     = name;
    dev->exti_idx = exti_idx;
    ir_nec_reset(&dev->dec);

    int ret = bsp_exti_init(exti_idx, BSP_EXTI_EDGE_BOTH);
    if (ret != ERR_OK) return ret;

    /* 引脚模式由 bsp_exti 配置表决定（接收头输出需要上拉输入） */
    ret = bsp_exti_set_hook(exti_idx, ir_edge_hook, dev);
    if (ret != ERR_OK) return ret;

    ir_remote_registry_add(dev);

    LOG_I("ir_remote '%s' created", name);
    return ERR_OK;
}

/* 获取并清除最新遥控事件（读取即清） */
int ir_remote_get_event(ir_remote_dev_t *dev, ir_remote_event_t *out)
{
    if (!dev || !out) return ERR_PARAM;
    if (!dev->pending) return ERR_EMPTY;

    /* 单生产者（ISR）/ 单消费者：标志先读后清，窗口极短，最坏丢相邻一帧 */
    out->addr    = dev->last.addr;
    out->cmd     = dev->last.cmd;
    out->repeat  = dev->last.repeat;
    dev->pending = 0u;

    return ERR_OK;
}
