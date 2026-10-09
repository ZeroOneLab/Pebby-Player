/**
 * @file    stepper_28byj48.c
 * @brief   28BYJ-48 步进电机驱动实现
 *
 * 设计说明：
 *   - 相线输出通过 bsp 层完成，不直接操作芯片寄存器；
 *   - 步进节奏由 os 层软件定时器驱动，回调内仅做相线切换 + 计数，保持轻量不阻塞；
 *   - 开环位置计数，回零/限位逻辑由应用层组合实现。
 */

#include "stepper_28byj48.h"

#define LOG_TAG "stepper_28byj48"

#include "log_svc.h"
#include "os_svc.h"
#include "bsp_gpio.h"
#include "error_code.h"

/* ================================================================
 *  步序表（位 0~3 对应 IN1~IN4，即 create 传入的第 1~4 组 GPIO）
 *
 *  相序前进方向 = 正转（物理方向经 default_dir 修正）
 * ================================================================ */

/* 单拍（wave）：每次仅通一相 */
static const uint8_t s_wave_seq[4] = {
    0x01, 0x02, 0x04, 0x08,   /* 0001,0010,0100,1000 */
};

/* 双拍（full）：每次通两相，扭矩大，默认 */
static const uint8_t s_full_seq[4] = {
    0x03, 0x06, 0x0C, 0x09,   /* 0011,0110,1100,1001 */
};

/* 半步（half）：单/双相交替，分辨率翻倍 */
static const uint8_t s_half_seq[8] = {
    0x01, 0x03, 0x02, 0x06,   /* 0001,0011,0010,0110 */
    0x04, 0x0C, 0x08, 0x09,   /* 0100,1100,1000,1001 */
};

/* ================================================================
 *  私有辅助
 * ================================================================ */

/* 按掩码写 4 根相线：位 i = 第 i 组 GPIO 电平 */
static void stepper_28byj48_write_phase(stepper_28byj48_t *dev, uint8_t mask)
{
    for (uint8_t i = 0; i < STEPPER_28BYJ48_PHASE_CNT; i++) {
        bsp_gpio_write(dev->gpio_idx[i], (mask >> i) & 1u);
    }
}

/* 步进节奏回调：每拍切一相，走完停止（Timer 服务任务上下文，保持轻量） */
static void stepper_28byj48_tick(os_timer_handle_t timer)
{
    stepper_28byj48_t *dev = (stepper_28byj48_t *)os_svc_timer_get_id(timer);

    /* 推进相序（seq_len=4/8 均为 2 的幂，位与实现回绕） */
    if (dev->phys_dir) {
        dev->seq_idx = (uint8_t)((dev->seq_idx + 1) & (dev->seq_len - 1));
    } else {
        dev->seq_idx = (uint8_t)((dev->seq_idx - 1) & (dev->seq_len - 1));
    }
    stepper_28byj48_write_phase(dev, dev->seq[dev->seq_idx]);

    dev->steps_left--;
    dev->base.position += dev->logical_dir ? 1 : -1;

    if (dev->steps_left == 0) {
        os_svc_timer_stop(dev->timer, 0);
        dev->base.state = STEPPER_STATE_IDLE;
        if (dev->release_on_stop) {
            stepper_28byj48_write_phase(dev, 0);   /* 全部断电，防发热 */
        }
    }
}

/* ================================================================
 *  ops 实现
 * ================================================================ */

static int stepper_28byj48_init(stepper_t *base)
{
    /* GPIO 输出在 create 时已初始化；保留虚表入口保持风格一致 */
    UNUSED(base);
    return ERR_OK;
}

static int stepper_28byj48_deinit(stepper_t *base)
{
    stepper_28byj48_t *dev = container_of(base, stepper_28byj48_t, base);

    if (dev->timer) {
        os_svc_timer_delete(dev->timer);
        dev->timer = NULL;
    }
    stepper_28byj48_write_phase(dev, 0);
    base->enabled = 0;
    base->state   = STEPPER_STATE_IDLE;
    return ERR_OK;
}

static int stepper_28byj48_enable(stepper_t *base)
{
    stepper_28byj48_t *dev = container_of(base, stepper_28byj48_t, base);

    /* 写回当前相序，建立保持扭矩 */
    stepper_28byj48_write_phase(dev, dev->seq[dev->seq_idx]);
    base->enabled = 1;
    return ERR_OK;
}

static int stepper_28byj48_disable(stepper_t *base)
{
    if (base->state == STEPPER_STATE_RUNNING) {
        LOG_W("disable while running, ignored");
        return ERR_BUSY;   /* 运行中禁止断电 */
    }

    stepper_28byj48_t *dev = container_of(base, stepper_28byj48_t, base);
    stepper_28byj48_write_phase(dev, 0);
    base->enabled = 0;
    return ERR_OK;
}

static int stepper_28byj48_step(stepper_t *base, int32_t steps)
{
    stepper_28byj48_t *dev = container_of(base, stepper_28byj48_t, base);

    if (steps == 0) return ERR_OK;
    if (base->state == STEPPER_STATE_RUNNING) {
        LOG_W("step while running, call stepper_dev_stop() first");
        return ERR_BUSY;
    }
    if (!base->enabled) {
        LOG_W("step before enable, call stepper_dev_enable() first");
        return ERR_NOT_READY;
    }

    dev->logical_dir = (steps > 0) ? 1 : 0;
    dev->phys_dir    = dev->logical_dir;
    if (dev->default_dir == 0) {
        dev->phys_dir = (uint8_t)!dev->phys_dir;   /* 接线方向修正 */
    }
    dev->steps_left = (steps > 0) ? steps : -steps;

    base->state = STEPPER_STATE_RUNNING;
    os_svc_timer_start(dev->timer, 0);
    return ERR_OK;
}

static int stepper_28byj48_stop(stepper_t *base)
{
    stepper_28byj48_t *dev = container_of(base, stepper_28byj48_t, base);

    os_svc_timer_stop(dev->timer, 0);
    dev->steps_left = 0;
    base->state = STEPPER_STATE_IDLE;
    if (dev->release_on_stop) {
        stepper_28byj48_write_phase(dev, 0);
    }
    return ERR_OK;
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const stepper_ops_t s_stepper_28byj48_ops = {
    .init    = stepper_28byj48_init,
    .deinit  = stepper_28byj48_deinit,
    .enable  = stepper_28byj48_enable,
    .disable = stepper_28byj48_disable,
    .step    = stepper_28byj48_step,
    .stop    = stepper_28byj48_stop,
};

/* ================================================================
 *  构造函数（组合根）
 * ================================================================ */

int stepper_28byj48_create(stepper_28byj48_t *dev, const char *name,
                           const stepper_28byj48_pin_t pins[STEPPER_28BYJ48_PHASE_CNT],
                           const stepper_28byj48_config_t *cfg)
{
    if (!dev || !name) return ERR_PARAM;
    if (!pins) return ERR_PARAM;

    if (!cfg)
        return ERR_PARAM;   

    const stepper_28byj48_config_t *c = cfg;

    /* 基类 */
    dev->base.name = name;
    dev->base.ops  = &s_stepper_28byj48_ops;
    dev->base.info = (stepper_info_t){
        .vendor = "XT",
        .model  = "28BYJ-48",
        .type   = "stepper",
        .iface  = STEPPER_IFACE_GPIO_4W,
    };
    dev->base.steps_per_rev = (c->drive_mode == STEPPER_28BYJ48_MODE_HALF)
                              ? STEPPER_28BYJ48_STEPS_HALF
                              : STEPPER_28BYJ48_STEPS_FULL;
    dev->base.state    = STEPPER_STATE_IDLE;
    dev->base.enabled  = 0;
    dev->base.position = 0;

    /* 硬件/运行时 */
    for (uint8_t i = 0; i < STEPPER_28BYJ48_PHASE_CNT; i++) {
        dev->gpio_idx[i] = pins[i].gpio_idx;
    }
    switch (c->drive_mode) {
    case STEPPER_28BYJ48_MODE_WAVE: dev->seq = s_wave_seq; dev->seq_len = 4; break;
    case STEPPER_28BYJ48_MODE_HALF: dev->seq = s_half_seq; dev->seq_len = 8; break;
    default:                        dev->seq = s_full_seq; dev->seq_len = 4; break;
    }
    dev->seq_idx         = 0;
    dev->logical_dir     = 1;
    dev->phys_dir        = 1;
    dev->steps_left      = 0;
    dev->default_dir     = (c->default_dir > 1) ? 1 : c->default_dir;
    dev->step_delay_ms   = (c->step_delay_ms == 0) ? 20 : c->step_delay_ms;
    dev->release_on_stop = c->release_on_stop;

    /* 初始化 GPIO 输出并全置 0（断电状态） */
    for (uint8_t i = 0; i < STEPPER_28BYJ48_PHASE_CNT; i++) {
        bsp_gpio_init(dev->gpio_idx[i]);
    }
    stepper_28byj48_write_phase(dev, 0);

    /* 步进节奏定时器（自动重载，dev 作为回调 ID） */
    dev->timer = os_svc_timer_create(name, dev->step_delay_ms, 1,
                                     dev, stepper_28byj48_tick);
    if (!dev->timer) {
        LOG_E("timer create failed");
        return ERR_NO_MEM;
    }

    /* 登记到全局注册表，供 stepper_dev_registry_find 按名查找 */
    int ret = stepper_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        return ret;
    }
    return ERR_OK;
}
