/**
 * @file    modbus_svc_nano.c
 * @brief   MODBUS RTU Master 服务 —— nanoMODBUS 实现（策略层）
 *
 * 职责：总线互斥、错误码映射、帧定时派生、寄存器读取 API。
 * 链路差异（收发时序 / DE 控制 / 链路速率）收敛在 modbus_transport_*.c（唯一硬件适配点），
 * 换链路（如 Modbus TCP）/ 换板只改适配文件，本文件零改动。
 */

#define LOG_TAG "modbus_svc_nano"
#include "log_svc.h"

#include "modbus_svc.h"

#include "common.h"
#include "error_code.h"
#include "os_svc.h"

#include "modbus_transport.h"

#include "nanomodbus.h"

/* ================================================================
 *  Modbus RTU 帧定时
 *  计算依据：
 *   - 1 字符 = 11 bit（1 起始 + 8 数据 + 1 校验 + 1 停止）→ 字符时间 = 11 / baud (s)；
 *   - Modbus RTU 规范要求帧间最小静默间隔 t3.5 = 3.5 字符时间；
 *   - 本层经整帧收包（阻塞收齐 count 字节），byte_timeout 同时充当
 *     「首字节等待」与「字节间隔上限」，取值覆盖「响应帧字节数 × 字符时间 + t3.5 + 余量」。
 *     FC03/04 读 qty 个寄存器响应帧 = 5 + 2×qty 字节（qty≤125 最坏 255 字节）；
 *     产品实际单帧 qty≤3（11 字节），按 64 字节帧留足余量。
 * ================================================================ */

#define MODBUS_CHAR_MS(baud)            (((11u * 1000u) + ((baud) - 1u)) / (baud))  /**< 1 字符时间（ms，向上取整；baud 须 >0） */
#define MODBUS_RESP_MAX_BYTES           64u     /**< 按 64 字节响应帧估算余量（FC03/04 读 ~30 寄存器；实际 ≤11 字节） */
#define MODBUS_READ_TIMEOUT_MS          200u    /**< 等待从机首字节（从机处理延迟）兜底超时 */
#define MODBUS_FRAME_TIMEOUT_MS         200u    /**< 帧内字节等待兜底（链路无速率概念时使用，如 TCP） */

/* ================================================================
 *  静态变量（单实例）
 * ================================================================ */

static nmbs_t             s_nmbs;            /**< nanoMODBUS 客户端实例            */
static os_mutex_handle_t  s_mutex;           /**< Modbus 总线互斥锁                */
static uint8_t            s_initialized;     /**< 初始化标记                       */
static uint32_t           s_byte_timeout_ms; /**< 帧内字节等待上限（由链路速率派生）*/

/* ================================================================
 *  nanoMODBUS 平台回调 → 传输适配层转发
 * ================================================================ */

/* MODBUS 写回调：转发传输适配层；返回写入字节数，负值表示传输错误 */
static int32_t modbus_write_cb(const uint8_t *buf, uint16_t count,
                               int32_t timeout_ms, void *arg)
{
    UNUSED(arg);
    return modbus_transport_write(buf, count, timeout_ms);
}

/* MODBUS 读回调：转发传输适配层；返回实际收到字节数，负值表示传输错误。
   nanoMODBUS 以 timeout_ms=0 调用 flush() 清空线路残帧，适配层按“不等待”处理 */
static int32_t modbus_read_cb(uint8_t *buf, uint16_t count,
                              int32_t timeout_ms, void *arg)
{
    UNUSED(arg);
    return modbus_transport_read(buf, count, timeout_ms);
}

/* ================================================================
 *  nanoMODBUS 错误码 → 项目错误码 映射
 * ================================================================ */

static int modbus_map_error(nmbs_error e)
{
    switch (e) {
    case NMBS_ERROR_NONE:             return ERR_OK;
    case NMBS_ERROR_TIMEOUT:          return ERR_TIMEOUT;
    case NMBS_ERROR_CRC:              return ERR_CRC;
    case NMBS_ERROR_TRANSPORT:        return ERR_IO;
    case NMBS_ERROR_INVALID_RESPONSE: return ERR_FRAME;
    case NMBS_ERROR_INVALID_ARGUMENT: return ERR_PARAM;
    default:                          return ERR_FAIL;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int modbus_svc_init(void)
{
    if (s_initialized) {
        LOG_W("already initialized");
        return ERR_EXIST;
    }

    /* 初始化链路（总线 / 引脚 / 方向默认态） */
    if (modbus_transport_init() != ERR_OK) {
        LOG_E("transport init failed");
        return ERR_HW;
    }

    /* 按链路速率派生帧内字节等待；无速率概念（返回 0）用固定兜底 */
    uint32_t baud = modbus_transport_baud();
    s_byte_timeout_ms = (baud > 0u)
                            ? MODBUS_CHAR_MS(baud) * (MODBUS_RESP_MAX_BYTES + 4u)
                            : MODBUS_FRAME_TIMEOUT_MS;

    /* 创建互斥锁 */
    s_mutex = os_svc_mutex_create();
    if (!s_mutex) {
        LOG_E("mutex create failed");
        return ERR_NO_MEM;
    }

    /* 配置 nanoMODBUS 平台：数据面转发传输适配层 */
    nmbs_platform_conf conf;
    nmbs_platform_conf_create(&conf);
    conf.transport = NMBS_TRANSPORT_RTU;
    conf.read      = modbus_read_cb;
    conf.write     = modbus_write_cb;
    /* conf.crc_calc 和 conf.flush 使用默认实现 */

    /* 创建 MODBUS 客户端 */
    nmbs_error err = nmbs_client_create(&s_nmbs, &conf);
    if (err != NMBS_ERROR_NONE) {
        LOG_E("client create failed: %d", (int)err);
        return ERR_FAIL;
    }

    /* 设置超时参数 —— 由链路速率派生 / 兜底 */
    nmbs_set_read_timeout(&s_nmbs, MODBUS_READ_TIMEOUT_MS);
    nmbs_set_byte_timeout(&s_nmbs, s_byte_timeout_ms);

    s_initialized = 1;
    LOG_I("MODBUS RTU master ready (baud=%lu)", (unsigned long)baud);

    return ERR_OK;
}

/* ── 寄存器读取 ── */

static int modbus_read_registers(uint8_t slave_id, uint8_t fc,
                                  uint16_t start_addr, uint16_t quantity,
                                  uint16_t *regs_out)
{
    if (!s_initialized) {
        return ERR_NOT_READY;
    }

    if (!regs_out || quantity == 0 || quantity > 125) {
        return ERR_PARAM;
    }

    if (slave_id == 0 || slave_id > 247) {
        return ERR_PARAM;
    }

    /* 获取总线互斥锁 */
    int lock_ret = os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);
    if (lock_ret != ERR_OK) {
        LOG_E("mutex lock failed: %d", lock_ret);
        return ERR_BUSY;
    }

    /* 设置目标从机地址 */
    nmbs_set_destination_rtu_address(&s_nmbs, slave_id);

    /* 执行 MODBUS 读取（阻塞等待从机响应） */
    nmbs_error err;
    if (fc == 3) {
        err = nmbs_read_holding_registers(&s_nmbs, start_addr, quantity, regs_out);
    } else {
        err = nmbs_read_input_registers(&s_nmbs, start_addr, quantity, regs_out);
    }

    os_svc_mutex_unlock(s_mutex);

    int ret = modbus_map_error(err);
    if (ret != ERR_OK) {
        LOG_W("read failed: slave=%d fc=%d addr=%d qty=%d err=%d",
              slave_id, fc, start_addr, quantity, ret);
    }

    return ret;
}

int modbus_svc_read_holding_registers(uint8_t slave_id, uint16_t start_addr,
                                       uint16_t quantity, uint16_t *regs_out)
{
    return modbus_read_registers(slave_id, 3, start_addr, quantity, regs_out);
}

int modbus_svc_read_input_registers(uint8_t slave_id, uint16_t start_addr,
                                     uint16_t quantity, uint16_t *regs_out)
{
    return modbus_read_registers(slave_id, 4, start_addr, quantity, regs_out);
}
