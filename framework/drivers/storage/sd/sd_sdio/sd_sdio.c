/**
 * @file    sd_sdio.c
 * @brief   SD 卡（SDIO 协议）驱动 —— sd_dev_ops_t 实现
 *
 * 本文件实现 SD 存储卡协议（识别 / CMD 序列 / 块读写 / CSD 解析）。
 */

#include "sd_sdio.h"

#define LOG_TAG "sd_sdio"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_sdio.h"
#include "bsp_gpio.h"
#include "bsp_delay.h"
#include "board_config.h"
#include "os_svc.h"

#include <string.h>

/* ================================================================
 *  SD 命令索引
 * ================================================================ */

#define SD_CMD_GO_IDLE_STATE       0u
#define SD_CMD_ALL_SEND_CID        2u   /* 读 CID */
#define SD_CMD_SEND_RELATIVE_ADDR  3u   /* 获取 RCA */
#define SD_CMD_SET_BUS_WIDTH       6u   /* 应用命令（ACMD6） */
#define SD_CMD_SELECT_CARD         7u   /* 选卡 */
#define SD_CMD_SEND_IF_COND        8u   /* 电压探测 */
#define SD_CMD_SEND_CSD            9u   /* 读 CSD */
#define SD_CMD_STOP_TRANSMISSION   12u  /* 停止多块传输 */
#define SD_CMD_SEND_STATUS         13u  /* 查询状态 */
#define SD_CMD_SET_BLOCKLEN        16u
#define SD_CMD_READ_SINGLE_BLOCK   17u
#define SD_CMD_READ_MULTI_BLOCK    18u
#define SD_CMD_WRITE_BLOCK         24u
#define SD_CMD_WRITE_MULTI_BLOCK   25u
#define SD_CMD_APP_CMD             55u
#define SD_ACMD_SET_BUS_WIDTH      6u
#define SD_ACMD_SEND_OP_COND       41u  /* 应用命令（ACMD41） */

/* ================================================================
 *  可调参数
 * ================================================================ */

#define SD_SDIO_CMD_TIMEOUT_MS     200u    /**< 单条命令超时（ms） */
#define SD_SDIO_BLOCK_TIMEOUT_MS   500u    /**< 单次块传输超时（ms） */
#define SD_SDIO_POWER_ON_DELAY_MS  2u      /**< 上电等待（ms） */
#define SD_SDIO_CARD_READY_RETRY   3000u   /**< 卡忙轮询上限（×100µs，约 300ms+；粒度越细，越少把等待凑整到毫秒） */
#define SD_SDIO_ACMD41_RETRY       1000u   /**< ACMD41 卡就绪轮询上限（×1ms） */
#define SD_SDIO_RD_CACHE_BLKS      4u      /**< 顺序读预读缓存块数（×512B；0=禁用）。单块读固定延迟 ~800µs，预读摊薄 */

/* ACMD41 参数 */
#define SD_ACMD41_ARG_VDD_WINDOW   0x80100000u  /**< 电压窗口 */
#define SD_ACMD41_ARG_HCS          (1u << 30)   /**< 高容量支持（SDHC） */
#define SD_ACMD41_ARG_S18R         (1u << 24)   /**< 1.8V 切换请求 */

/* R1 状态位 */
#define SD_R1_READY_FOR_DATA       (1u << 8)   /**< 卡已就绪可收发数据 */

/* ================================================================
 *  传输期调度保护
 * ================================================================ */

/* 传输期锁定调度器，防止任务抢占导致 SDIO FIFO 溢出；
   中断上下文内任务无法被调度，跳过任务级调度器 API */
static inline void sd_transfer_lock(void)
{
    if (!os_svc_in_isr()) os_svc_sched_lock();
}

static inline void sd_transfer_unlock(void)
{
    if (!os_svc_in_isr()) os_svc_sched_unlock();
}

/* ================================================================
 *  顺序读预读缓存
 *
 *  主机（USB MSC）挂载/扫描阶段以 512B 小块顺序读，单块 ~800µs 的
 *  固定延迟（卡内访问 ~400µs + 命令/软件开销）是主要成本。检测到
 *  连续顺序访问后一次多读 N 块入缓存，后续请求直接命中拷贝。
 *  写 / 识别 / 换卡时整体失效（写撤销覆盖全部写路径）。
 * ================================================================ */

#if SD_SDIO_RD_CACHE_BLKS > 0
static uint8_t  s_rd_cache[SD_SDIO_RD_CACHE_BLKS * 512u];
static uint32_t s_rd_lba;          /**< 缓存首块 LBA */
static uint16_t s_rd_cnt;          /**< 缓存有效块数；0=无效 */
static uint32_t s_rd_next_lba;     /**< 顺序预测：下一请求 LBA */
static uint8_t  s_rd_run;          /**< 连续顺序计数（≥1 才允许触发预读） */
static uint8_t  s_rd_off;          /**< 1=禁用（如块大小非 512B） */

static void sd_rd_cache_invalidate(void)
{
    s_rd_cnt      = 0u;
    s_rd_run      = 0u;
    s_rd_next_lba = 0xFFFFFFFFu;
}
#endif

/* ================================================================
 *  内部辅助声明（SD 协议）
 * ================================================================ */

static int sd_send_acmd(sd_sdio_t *dev, uint8_t acmd, uint32_t arg,
                        uint8_t resp_type, uint32_t resp[4]);
static int sd_card_init(sd_sdio_t *dev);
static int sd_wait_card_ready(sd_sdio_t *dev);
static void sd_parse_csd(sd_sdio_t *dev, const uint32_t resp[4]);

/* ================================================================
 *  虚表声明
 * ================================================================ */

static int sd_sdio_init(sd_dev_t *dev);
static int sd_sdio_deinit(sd_dev_t *dev);
static int sd_sdio_read_blocks(sd_dev_t *dev, uint8_t *buf,
                               uint32_t block_addr, uint32_t block_count);
static int sd_sdio_write_blocks(sd_dev_t *dev, const uint8_t *buf,
                                uint32_t block_addr, uint32_t block_count);
static int sd_sdio_is_available(sd_dev_t *dev);

static const sd_dev_ops_t s_sd_sdio_ops = {
    .init         = sd_sdio_init,
    .deinit       = sd_sdio_deinit,
    .read_blocks  = sd_sdio_read_blocks,
    .write_blocks = sd_sdio_write_blocks,
    .is_available = sd_sdio_is_available,
};

/* ================================================================
 *  sd_sdio_create
 * ================================================================ */

int sd_sdio_create(sd_sdio_t *dev, const char *name,
                   uint8_t sdio_idx, uint8_t cd_idx)
{
    if (!dev) return ERR_PARAM;

    dev->base.name = name;
    dev->base.ops  = &s_sd_sdio_ops;
    dev->sdio_idx  = sdio_idx;
    dev->cd_idx    = cd_idx;
    dev->rca       = 0;
    dev->ocr       = 0;
    dev->is_init   = 0;

    /* 卡检测引脚 */
    bsp_gpio_init(dev->cd_idx);

    return sd_dev_registry_add(&dev->base);
}

/* ================================================================
 *  内部辅助实现（SD 协议）
 * ================================================================ */

/* 应用命令：CMD55 + 命令（CMD55 的 arg = RCA<<16） */
static int sd_send_acmd(sd_sdio_t *dev, uint8_t acmd, uint32_t arg,
                        uint8_t resp_type, uint32_t resp[4])
{
    int rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_APP_CMD, dev->rca << 16,
                               BSP_SDIO_RESP_SHORT, NULL, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    return bsp_sdio_send_cmd(dev->sdio_idx, acmd, arg, resp_type, resp,
                             SD_SDIO_CMD_TIMEOUT_MS);
}

/* 解析 CSD（RESP1~4）→ 填充块数 / 块大小 / 高容量标志 */
static void sd_parse_csd(sd_sdio_t *dev, const uint32_t resp[4])
{
    uint8_t csd[16];
    for (uint8_t i = 0; i < 4; i++) {
        csd[i * 4 + 0] = (uint8_t)(resp[i] >> 24);
        csd[i * 4 + 1] = (uint8_t)(resp[i] >> 16);
        csd[i * 4 + 2] = (uint8_t)(resp[i] >> 8);
        csd[i * 4 + 3] = (uint8_t)(resp[i]);
    }

    uint8_t structure = (csd[0] >> 6) & 0x3u;   /* CSD_STRUCTURE[127:126] */
    if (structure == 1) {
        /* CSD v2（SDHC/SDXC）：C_SIZE[69:48] = csd[7]高6位 | csd[8] | csd[9]，块固定 512B */
        uint32_t csize = ((uint32_t)(csd[7] & 0x3Fu) << 16) |
                         ((uint32_t)csd[8] << 8) | csd[9];
        dev->base.info.block_count      = (csize + 1u) << 10;  /* (C_SIZE+1)*1024 */
        dev->base.info.block_size       = 512u;
        dev->base.info.is_high_capacity = 1;
    } else {
        /* CSD v1：READ_BL_LEN[83:80]、C_SIZE[73:62]、C_SIZE_MULT[49:47] */
        uint8_t  rbl    = csd[5] & 0x0Fu;
        uint32_t csize  = ((uint32_t)(csd[6] & 0x03u) << 10) |
                          ((uint32_t)csd[7] << 2) |
                          ((csd[8] >> 6) & 0x03u);
        uint8_t  cmult  = ((csd[9] & 0x03u) << 1) | ((csd[10] >> 7) & 0x01u);
        dev->base.info.block_count      = (csize + 1u) << (cmult + 2u);
        dev->base.info.block_size       = 1u << rbl;
        dev->base.info.is_high_capacity = 0;
    }
}

/* 卡识别：CMD0 → CMD8 → ACMD41 → CMD2 → CMD3 → CMD9 → CMD7 → 切换线宽 → 提频 */
static int sd_card_init(sd_sdio_t *dev)
{
    uint32_t resp[4];
    int rc;

    /* 1. 上电：低速时钟 + 电源稳定 */
    bsp_sdio_set_clock(dev->sdio_idx, BOARD_SD_0_SDIO_CLK_INIT_HZ, NULL);
    bsp_delay_ms(SD_SDIO_POWER_ON_DELAY_MS);

    /* 2. CMD0：复位到 idle（无响应） */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_GO_IDLE_STATE, 0,
                           BSP_SDIO_RESP_NONE, NULL, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;

    /* 3. CMD8：探测电压（0x1AA = 2.7~3.6V + check pattern），验 R7 */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_SEND_IF_COND, 0x000001AAu,
                           BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    if ((resp[0] & 0xFFFu) != 0x1AAu)
        return ERR_NOT_SUPPORT;

    /* 4. ACMD41(HCS)：电压协商 + 轮询卡就绪（bit31），CCS(bit30)=SDHC。
          响应为 R3，无有效 CRC，用 BSP_SDIO_RESP_R3 */
    uint32_t tries = 0;
    do {
        rc = sd_send_acmd(dev, SD_ACMD_SEND_OP_COND,
                          SD_ACMD41_ARG_VDD_WINDOW | SD_ACMD41_ARG_HCS | SD_ACMD41_ARG_S18R,
                          BSP_SDIO_RESP_R3, resp);
        if (rc != ERR_OK) return rc;
        if (++tries > SD_SDIO_ACMD41_RETRY) {
            LOG_E("ACMD41 not ready after %lu tries", (unsigned long)tries);
            return ERR_TIMEOUT;
        }
        bsp_delay_ms(1);
    } while (!(resp[0] & (1u << 31)));

    dev->ocr = resp[0];
    dev->base.info.is_high_capacity = (resp[0] & (1u << 30)) ? 1 : 0;

    /* 卡就绪后短暂稳定再发后续命令 */
    bsp_delay_ms(1);

    /* 5. CMD2：读 CID（长响应） */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_ALL_SEND_CID, 0,
                           BSP_SDIO_RESP_LONG, resp, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;

    /* 6. CMD3：获取 RCA（R6，高 16 位） */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_SEND_RELATIVE_ADDR, 0,
                           BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    dev->rca = (resp[0] >> 16) & 0xFFFFu;

    /* 7. CMD9：读 CSD（RCA 定位卡，长响应） */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_SEND_CSD, dev->rca << 16,
                           BSP_SDIO_RESP_LONG, resp, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    sd_parse_csd(dev, resp);

    /* 8. CMD7：选中卡 */
    rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_SELECT_CARD, dev->rca << 16,
                           BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;

    /* 9. 按板级目标线宽切换：仅 4-bit 板发 ACMD6 + 控制器切宽；1-bit 板保持 */
    uint8_t bus_wide;
    if (bsp_sdio_get_bus_wide(dev->sdio_idx, &bus_wide) == ERR_OK &&
        bus_wide >= BSP_SDIO_BUS_4B) {
        rc = sd_send_acmd(dev, SD_ACMD_SET_BUS_WIDTH, 2u, BSP_SDIO_RESP_SHORT, resp);
        if (rc != ERR_OK) return rc;
        bsp_sdio_set_bus_wide(dev->sdio_idx, BSP_SDIO_BUS_4B);
    }

    /* 10. 提频到传输时钟 */
    bsp_sdio_set_clock(dev->sdio_idx, BOARD_SD_0_SDIO_CLK_RUN_HZ, NULL);

    return ERR_OK;
}

/* CMD13 轮询卡就绪（100µs 粒度：卡编程通常 0.2~1ms，1ms 粒度平均会多等 ~0.5ms/次） */
static int sd_wait_card_ready(sd_sdio_t *dev)
{
    uint32_t resp[4];
    for (uint32_t t = 0; t < SD_SDIO_CARD_READY_RETRY; t++) {
        int rc = bsp_sdio_send_cmd(dev->sdio_idx, SD_CMD_SEND_STATUS, dev->rca << 16,
                                   BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
        if (rc != ERR_OK) return rc;
        if (resp[0] & SD_R1_READY_FOR_DATA) return ERR_OK;
        bsp_delay_us(100);
    }
    return ERR_TIMEOUT;
}

/* 复位软件识别状态：RCA / OCR / 几何信息不得残留到下次识别
   （识别前卡已回 Idle，残留的 RCA 会使 ACMD41 前置 CMD55 地址不匹配而超时） */
static void sd_state_reset(sd_sdio_t *d)
{
    memset(&d->base.info, 0, sizeof(d->base.info));
    d->rca     = 0;
    d->ocr     = 0;
    d->is_init = 0;
#if SD_SDIO_RD_CACHE_BLKS > 0
    sd_rd_cache_invalidate();
#endif
}

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int sd_sdio_init(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    int rc;

    sd_state_reset(d);

    rc = bsp_sdio_init(d->sdio_idx);
    if (rc != ERR_OK) return rc;

    rc = sd_card_init(d);
    if (rc != ERR_OK) {
        bsp_sdio_deinit(d->sdio_idx);
        return rc;
    }

    d->is_init = 1;

#if SD_SDIO_RD_CACHE_BLKS > 0
    /* 预读缓存仅适用于 512B 块（SD 卡片 99.9% 如此） */
    s_rd_off = (d->base.info.block_size != 512u) ? 1u : 0u;
    sd_rd_cache_invalidate();
#endif

    LOG_I("%s init OK, size=%lu MB, blocks=%lu (%luB each), SDHC=%d",
          d->base.name,
          (unsigned long)((uint64_t)d->base.info.block_count * d->base.info.block_size / 1048576u),
          (unsigned long)d->base.info.block_count,
          (unsigned long)d->base.info.block_size,
          d->base.info.is_high_capacity);

    return ERR_OK;
}

static int sd_sdio_deinit(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;

    bsp_sdio_deinit(d->sdio_idx);

    /* 清零设备信息与识别状态，使 disk_status 返回未就绪 */
    sd_state_reset(d);

    LOG_I("deinit OK");
    return ERR_OK;
}

/* 原始块读主体（无锁无日志，供直读与预读使用）：块读 + 多块 STOP */
static int sd_read_raw(sd_sdio_t *d, uint8_t *buf, uint32_t lba, uint32_t count)
{
    uint32_t resp[4];
    uint32_t len = count * d->base.info.block_size;
    int rc;

    rc = bsp_sdio_block_read(d->sdio_idx,
                             (count == 1u) ? SD_CMD_READ_SINGLE_BLOCK : SD_CMD_READ_MULTI_BLOCK,
                             lba, buf, len, d->base.info.block_size,
                             SD_SDIO_BLOCK_TIMEOUT_MS);
    if (rc == ERR_OK && count > 1u) {
        rc = bsp_sdio_send_cmd(d->sdio_idx, SD_CMD_STOP_TRANSMISSION, 0,
                               BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
    }
    return rc;
}

static int sd_sdio_read_blocks(sd_dev_t *dev, uint8_t *buf,
                               uint32_t block_addr, uint32_t block_count)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    int rc;

    if (block_count == 0u) return ERR_OK;

    /* 传输期防任务抢占（FIFO 仅 32 字深） */
    sd_transfer_lock();

#if SD_SDIO_RD_CACHE_BLKS > 0
    /* 1) 命中：直接拷贝返回（不碰 SD 总线） */
    if (block_count == 1u && !s_rd_off && s_rd_cnt != 0u &&
        block_addr >= s_rd_lba && block_addr < s_rd_lba + s_rd_cnt) {
        memcpy(buf, s_rd_cache + (block_addr - s_rd_lba) * 512u, 512u);
        s_rd_next_lba = block_addr + 1u;
        s_rd_run      = 2u;
        sd_transfer_unlock();
        return ERR_OK;
    }

    /* 2) 未命中且处于顺序流：预读一组（请求块在前） */
    if (block_count == 1u && !s_rd_off && s_rd_run >= 1u) {
        uint32_t run = SD_SDIO_RD_CACHE_BLKS;
        if (block_addr + run > d->base.info.block_count)
            run = d->base.info.block_count - block_addr;

        if (run > 1u) {
            rc = sd_read_raw(d, s_rd_cache, block_addr, run);
            if (rc == ERR_OK) {
                s_rd_lba      = block_addr;
                s_rd_cnt      = (uint16_t)run;
                memcpy(buf, s_rd_cache, 512u);
                s_rd_next_lba = block_addr + 1u;
                s_rd_run      = 2u;
                sd_transfer_unlock();
                return ERR_OK;
            }
            sd_rd_cache_invalidate();      /* 预读失败：退化为单块直读 */
        }
    }
#endif

    /* 3) 常规直读 */
    rc = sd_read_raw(d, buf, block_addr, block_count);

#if SD_SDIO_RD_CACHE_BLKS > 0
    if (rc == ERR_OK) {
        /* 顺序跟踪：本次起点紧接上次结束则累计，否则清零 */
        if (block_addr == s_rd_next_lba) {
            if (s_rd_run < 2u) s_rd_run++;
        } else {
            s_rd_run = 0u;
        }
        s_rd_next_lba = block_addr + block_count;
    }
#endif

    sd_transfer_unlock();

    if (rc != ERR_OK) {
        LOG_E("read failed: addr=%lu, count=%lu, rc=%d",
              (unsigned long)block_addr, (unsigned long)block_count, rc);
    }
    return rc;
}

static int sd_sdio_write_blocks(sd_dev_t *dev, const uint8_t *buf,
                                uint32_t block_addr, uint32_t block_count)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    uint32_t resp[4];
    uint32_t len;
    int rc;

    /* 传输期防任务抢占（FIFO 仅 32 字深） */
    sd_transfer_lock();

#if SD_SDIO_RD_CACHE_BLKS > 0
    sd_rd_cache_invalidate();      /* 写：缓存整体失效（保守，覆盖全部写路径） */
#endif

    len = block_count * d->base.info.block_size;

    /* 写前等卡就绪：上一块的编程可能尚未完成，就绪后再发起本次写 */
    (void)sd_wait_card_ready(d);

    /* 块写 */
    rc = bsp_sdio_block_write(d->sdio_idx,
                              (block_count == 1) ? SD_CMD_WRITE_BLOCK : SD_CMD_WRITE_MULTI_BLOCK,
                              block_addr, buf, len, d->base.info.block_size,
                              SD_SDIO_BLOCK_TIMEOUT_MS);
    if(rc != ERR_OK) {
        LOG_E("bsp_sdio_block_write failed: addr=%lu, count=%lu, rc=%d",
              (unsigned long)block_addr, (unsigned long)block_count, rc);
    }

    if (rc == ERR_OK && block_count > 1) {
        rc = bsp_sdio_send_cmd(d->sdio_idx, SD_CMD_STOP_TRANSMISSION, 0,
                               BSP_SDIO_RESP_SHORT, resp, SD_SDIO_CMD_TIMEOUT_MS);
        if (rc != ERR_OK) {
            LOG_E("stop transmission failed: addr=%lu, count=%lu, rc=%d",
                  (unsigned long)block_addr, (unsigned long)block_count, rc);
        }
    }

    if (rc == ERR_OK) {
        rc = sd_wait_card_ready(d);     /* 写后确认卡完成编程 */
    }

    sd_transfer_unlock();

    if (rc != ERR_OK) {
        LOG_E("write failed: addr=%lu, count=%lu, rc=%d",
              (unsigned long)block_addr, (unsigned long)block_count, rc);
    }
    return rc;
}

static int sd_sdio_is_available(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    uint8_t raw, active;
    if (bsp_gpio_read(d->cd_idx, &raw) != ERR_OK ||
        bsp_gpio_get_active_level(d->cd_idx, &active) != ERR_OK)
        return ERR_NOT_READY;
    return (raw == active) ? ERR_OK : ERR_NOT_READY;
}
