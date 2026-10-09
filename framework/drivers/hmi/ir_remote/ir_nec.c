/**
 * @file    ir_nec.c
 * @brief   NEC 红外遥控协议解码器实现 —— 电平段状态机
 *
 * 帧结构（接收头解调输出，空闲高电平）：
 *   引导码 9ms 低 + 4.5ms 高 → 32 位载荷（LSB 优先，A + ~A + C + ~C，
 *   位 = 560µs 低 + 560µs(0) / 1690µs(1) 高）→ 结束段 560µs 低；
 *   长按连发为重复帧：9ms 低 + 2.25ms 高（无载荷）。
 */

#include "ir_nec.h"

/* ================================================================
 *  时序窗口（µs，含容差）——非标遥控器可在此调整
 * ================================================================ */

#define IR_NEC_LEAD_LOW_MIN     8200u    /**< 引导码低段下限（标称 9000） */
#define IR_NEC_LEAD_LOW_MAX     10000u   /**< 引导码低段上限 */
#define IR_NEC_LEAD_HIGH_MIN    3800u    /**< 引导码高段下限（标称 4500） */
#define IR_NEC_LEAD_HIGH_MAX    5200u    /**< 引导码高段上限 */
#define IR_NEC_REPEAT_HIGH_MIN  1900u    /**< 重复帧高段下限（标称 2250） */
#define IR_NEC_REPEAT_HIGH_MAX  2700u    /**< 重复帧高段上限 */
#define IR_NEC_SHORT_MIN        400u     /**< 短段下限（标称 560：位起始 / 位0 / 结束段） */
#define IR_NEC_SHORT_MAX        800u     /**< 短段上限 */
#define IR_NEC_BIT1_MIN         1200u    /**< 位1 高段下限（标称 1690） */
#define IR_NEC_BIT1_MAX         2000u    /**< 位1 高段上限 */

#define IR_NEC_DATA_BITS        32u      /**< 一帧载荷位数（A + ~A + C + ~C） */

#define IR_NEC_CHECK_INVERSE    1        /**< 反码校验：1=校验（标准 NEC），0=兼容非标遥控器 */

/* ================================================================
 *  内部状态
 * ================================================================ */

typedef enum {
    IR_NEC_ST_IDLE = 0,     /**< 等待引导码低段 */
    IR_NEC_ST_LEADER,       /**< 已收引导码低段，等待高段（4.5ms 或 2.25ms） */
    IR_NEC_ST_DATA,         /**< 接收 32 位载荷 */
    IR_NEC_ST_STOP,         /**< 载荷收满，等待结束段 */
} ir_nec_st_t;

/** 区间判断 */
static int in_range(uint32_t v, uint32_t min, uint32_t max)
{
    return (v >= min) && (v <= max);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 复位解码器：状态机与统计清零 */
void ir_nec_reset(ir_nec_dec_t *dec)
{
    if (!dec) return;

    dec->state     = IR_NEC_ST_IDLE;
    dec->bit_cnt   = 0;
    dec->data      = 0;
    dec->last_addr = 0;
    dec->last_cmd  = 0;
    dec->frames    = 0;
    dec->errors    = 0;
}

/* 喂入一个电平段，产出完整帧时返回 ERR_OK 并经 out 输出 */
int ir_nec_feed(ir_nec_dec_t *dec, uint8_t level, uint32_t width_us,
                ir_nec_frame_t *out)
{
    if (!dec) return ERR_PARAM;

    switch (dec->state) {
    case IR_NEC_ST_IDLE:
        /* 只在引导码低段入帧，其余段（帧间空闲等）忽略 */
        if (level == 0u &&
            in_range(width_us, IR_NEC_LEAD_LOW_MIN, IR_NEC_LEAD_LOW_MAX))
            dec->state = IR_NEC_ST_LEADER;
        break;

    case IR_NEC_ST_LEADER:
        if (level == 1u &&
            in_range(width_us, IR_NEC_LEAD_HIGH_MIN, IR_NEC_LEAD_HIGH_MAX)) {
            /* 引导码高段 → 载荷开始 */
            dec->data    = 0;
            dec->bit_cnt = 0;
            dec->state   = IR_NEC_ST_DATA;
        } else if (level == 1u &&
                   in_range(width_us, IR_NEC_REPEAT_HIGH_MIN, IR_NEC_REPEAT_HIGH_MAX)) {
            /* 重复帧高段 → 长按连发（沿用上一帧键码） */
            if (out) {
                out->addr   = dec->last_addr;
                out->cmd    = dec->last_cmd;
                out->repeat = 1u;
            }
            dec->frames++;
            dec->state = IR_NEC_ST_IDLE;
            return ERR_OK;
        } else if (level == 0u &&
                   in_range(width_us, IR_NEC_LEAD_LOW_MIN, IR_NEC_LEAD_LOW_MAX)) {
            /* 再次出现引导码低段 → 重新同步，保持等待 */
        } else {
            dec->errors++;
            dec->state = IR_NEC_ST_IDLE;
        }
        break;

    case IR_NEC_ST_DATA:
        if (level == 0u) {
            /* 位起始低段应为 560µs 类短段 */
            if (!in_range(width_us, IR_NEC_SHORT_MIN, IR_NEC_SHORT_MAX)) {
                dec->errors++;
                dec->state = IR_NEC_ST_IDLE;
            }
        } else {
            uint8_t bit;

            if (in_range(width_us, IR_NEC_SHORT_MIN, IR_NEC_SHORT_MAX))
                bit = 0u;
            else if (in_range(width_us, IR_NEC_BIT1_MIN, IR_NEC_BIT1_MAX))
                bit = 1u;
            else {
                dec->errors++;
                dec->state = IR_NEC_ST_IDLE;
                break;
            }

            dec->data |= (uint32_t)bit << dec->bit_cnt;
            dec->bit_cnt++;
            if (dec->bit_cnt >= IR_NEC_DATA_BITS)
                dec->state = IR_NEC_ST_STOP;
        }
        break;

    case IR_NEC_ST_STOP:
        /* 结束段（560µs 低）到达后校验并出帧 */
        if (level == 0u &&
            in_range(width_us, IR_NEC_SHORT_MIN, IR_NEC_SHORT_MAX)) {
            uint8_t addr     = (uint8_t)(dec->data & 0xFFu);
            uint8_t addr_inv = (uint8_t)((dec->data >> 8) & 0xFFu);
            uint8_t cmd      = (uint8_t)((dec->data >> 16) & 0xFFu);
            uint8_t cmd_inv  = (uint8_t)((dec->data >> 24) & 0xFFu);
            int     valid    = 1;

#if IR_NEC_CHECK_INVERSE
            valid = ((addr ^ addr_inv) == 0xFFu) && ((cmd ^ cmd_inv) == 0xFFu);
#else
            (void)addr_inv;
            (void)cmd_inv;
#endif
            if (valid) {
                dec->last_addr = addr;
                dec->last_cmd  = cmd;
                if (out) {
                    out->addr   = addr;
                    out->cmd    = cmd;
                    out->repeat = 0u;
                }
                dec->frames++;
                dec->state = IR_NEC_ST_IDLE;
                return ERR_OK;
            }
        }
        dec->errors++;
        dec->state = IR_NEC_ST_IDLE;
        break;

    default:
        dec->state = IR_NEC_ST_IDLE;
        break;
    }

    return ERR_EMPTY;
}
