/**
 * @file    bsp_sdio.c
 * @brief   BSP 层 SDIO 实现（STM32F103 / 标准外设库）—— 总线传输原语
 *
 * 与 bsp_spi.c 同构：逻辑通道 + 配置表（本表只登记“存在哪些通道”，F1 仅一个 SDIO）；
 * 引脚为 F1 固定映射（D0=PC8 D1=PC9 D2=PC10 D3=PC11 CK=PC12 CMD=PD2），无重映射。
 *
 * 只提供物理收发原语（命令 / 数据 / 时钟 / 位宽），不感知设备协议。
 */

#include "bsp_sdio.h"

#include "board_config.h"
#include "bsp_delay.h"
#include "common.h"
#include "error_code.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_sdio.h"

/* ================================================================
 *  通道配置表（逻辑通道 → SDIO 外设 / 引脚 / 总线宽度）
 *  F1 仅一个 SDIO 外设，引脚固定；表结构预留多通道扩展。
 *  外设/端口时钟属死的硬件事实，由文件内 helper 穷举，不入表。
 * ================================================================ */

typedef struct {
    SDIO_TypeDef *periph;      /**< SDIO 外设指针 */
    /* 数据 / 时钟 / 命令 信号引脚 */
    GPIO_TypeDef *d0_port;  uint16_t d0_pin;
    GPIO_TypeDef *d1_port;  uint16_t d1_pin;
    GPIO_TypeDef *d2_port;  uint16_t d2_pin;
    GPIO_TypeDef *d3_port;  uint16_t d3_pin;
    GPIO_TypeDef *ck_port;  uint16_t ck_pin;
    GPIO_TypeDef *cmd_port; uint16_t cmd_pin;
    uint32_t      bus_wide;   
} sdio_ch_t;

static const sdio_ch_t s_ch[] = {
    [BOARD_SD_0_SDIO_CH] = {
        .periph  = SDIO,
        .d0_port = GPIOC, .d0_pin = GPIO_Pin_8,
        .d1_port = GPIOC, .d1_pin = GPIO_Pin_9,
        .d2_port = GPIOC, .d2_pin = GPIO_Pin_10,
        .d3_port = GPIOC, .d3_pin = GPIO_Pin_11,
        .ck_port = GPIOC, .ck_pin = GPIO_Pin_12,
        .cmd_port = GPIOD, .cmd_pin = GPIO_Pin_2,
        .bus_wide = BSP_SDIO_BUS_1B,
    },
};

#define SDIO_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))

#define BSP_SDIO_CMD_TIMEOUT_MS  200u    /**< 数据命令响应超时（ms） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 SDIO 外设时钟：SDIO 挂在 AHB */
static void bsp_sdio_clock_enable(void)
{
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_SDIO, ENABLE);
}

/* 使能 GPIO 端口时钟：所有 GPIO 均在 APB2 */
static void bsp_sdio_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
}

/** 块大小（字节）→ DPSM 的 DataBlockSize 枚举；无效返回 0 */
static uint32_t sdio_block_size_map(uint32_t bs)
{
    switch (bs) {
        case 1:   return SDIO_DataBlockSize_1b;
        case 2:   return SDIO_DataBlockSize_2b;
        case 4:   return SDIO_DataBlockSize_4b;
        case 8:   return SDIO_DataBlockSize_8b;
        case 16:  return SDIO_DataBlockSize_16b;
        case 32:  return SDIO_DataBlockSize_32b;
        case 64:  return SDIO_DataBlockSize_64b;
        case 128: return SDIO_DataBlockSize_128b;
        case 256: return SDIO_DataBlockSize_256b;
        case 512: return SDIO_DataBlockSize_512b;
        default:  return 0;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_sdio_init(uint8_t channel)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;

    /* 1. 外设与引脚端口时钟（SDIO 挂 AHB，GPIO 走 APB2，由 helper 穷举） */
    bsp_sdio_clock_enable();
    bsp_sdio_gpio_clock_enable(s_ch[channel].d0_port);
    bsp_sdio_gpio_clock_enable(s_ch[channel].ck_port);
    bsp_sdio_gpio_clock_enable(s_ch[channel].cmd_port);

    /* 2. GPIO：CK/CMD/D0 恒配；D1~D3 仅板级 4-bit 配置才启用（1-bit 板不初始化多余线） */
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = s_ch[channel].d0_pin;  GPIO_Init(s_ch[channel].d0_port, &gpio);
    gpio.GPIO_Pin = s_ch[channel].ck_pin;  GPIO_Init(s_ch[channel].ck_port, &gpio);
    gpio.GPIO_Pin = s_ch[channel].cmd_pin; GPIO_Init(s_ch[channel].cmd_port, &gpio);

    if (s_ch[channel].bus_wide >= BSP_SDIO_BUS_4B) {
        bsp_sdio_gpio_clock_enable(s_ch[channel].d1_port);
        bsp_sdio_gpio_clock_enable(s_ch[channel].d2_port);
        bsp_sdio_gpio_clock_enable(s_ch[channel].d3_port);
        gpio.GPIO_Pin = s_ch[channel].d1_pin;  GPIO_Init(s_ch[channel].d1_port, &gpio);
        gpio.GPIO_Pin = s_ch[channel].d2_pin;  GPIO_Init(s_ch[channel].d2_port, &gpio);
        gpio.GPIO_Pin = s_ch[channel].d3_pin;  GPIO_Init(s_ch[channel].d3_port, &gpio);
    }

    /* 3. 配置 SDIO 外设（此时 CLK 未使能），总线宽度固定 1-bit */
    SDIO_DeInit();
    SDIO_InitTypeDef sdio;
    sdio.SDIO_ClockEdge          = SDIO_ClockEdge_Rising;
    sdio.SDIO_ClockBypass        = SDIO_ClockBypass_Disable;
    sdio.SDIO_ClockPowerSave     = SDIO_ClockPowerSave_Disable;
    sdio.SDIO_BusWide            = SDIO_BusWide_1b;
    sdio.SDIO_HardwareFlowControl = SDIO_HardwareFlowControl_Disable;
    sdio.SDIO_ClockDiv           = 0;
    SDIO_Init(&sdio);

    /* 4. 预置默认低速（CLK 未使能时改分频，避免上电以高速时钟输出） */
    bsp_sdio_set_clock(channel, BOARD_SD_0_SDIO_CLK_INIT_HZ, NULL);

    /* 5. 上电：关时钟 → 开电源 → 开时钟 */
    SDIO_ClockCmd(DISABLE);
    SDIO_SetPowerState(SDIO_PowerState_ON);
    SDIO_ClockCmd(ENABLE);
    return ERR_OK;
}

int bsp_sdio_deinit(uint8_t channel)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;

    SDIO_DeInit();
    return ERR_OK;
}

int bsp_sdio_set_clock(uint8_t channel, uint32_t freq_hz, uint32_t *actual_hz)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;
    if (freq_hz == 0)
        return ERR_PARAM;

    /* SDIO_CK = HCLK / (2 * (ClockDiv + 1))，HCLK = 系统主频（SDIO 挂 AHB） */
    uint32_t hclk = BOARD_CPU_CLOCK_HZ;
    uint32_t div;

    if (freq_hz >= hclk / 2) {
        div = 0;                                    /* 最高速档 */
    } else {
        /* 向上取整保证不超频：div = ceil(hclk / (2*freq)) - 1 */
        div = (hclk + 2u * freq_hz - 1u) / (2u * freq_hz) - 1u;
    }
    if (div > 127u) div = 127u;

    /* 只改 CLKCR 的 CLKDIV[7:0]，不动总线宽度/旁路等位 */
    SDIO->CLKCR = (SDIO->CLKCR & ~(uint32_t)SDIO_CLKCR_CLKDIV) | div;

    if (actual_hz) {
        *actual_hz = hclk / (2u * (div + 1u));
    }
    return ERR_OK;
}

/* 运行期切换总线宽度 */
int bsp_sdio_set_bus_wide(uint8_t channel, uint8_t mode)
{
    static const uint32_t map[] = { 0u, 1u, 2u };   /* WIDBUS：00=1b 01=4b 10=8b */

    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;
    if (mode > BSP_SDIO_BUS_4B)
        return ERR_PARAM;

    SDIO->CLKCR = (SDIO->CLKCR & ~(uint32_t)SDIO_CLKCR_WIDBUS) | (map[mode] << 12);
    return ERR_OK;
}

int bsp_sdio_get_bus_wide(uint8_t channel, uint8_t *mode)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;
    if (mode == NULL)
        return ERR_PARAM;

    *mode = s_ch[channel].bus_wide;
    return ERR_OK;
}

/* 发送命令并等待响应（阻塞轮询）；R3 响应无有效 CRC，不检查 CRC */
int bsp_sdio_send_cmd(uint8_t channel, uint8_t cmd, uint32_t arg,
                      uint8_t resp_type, uint32_t resp[4], uint32_t timeout_ms)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;
    if (resp_type > BSP_SDIO_RESP_R3)
        return ERR_PARAM;

    SDIO_CmdInitTypeDef cd;
    cd.SDIO_Argument = arg;
    cd.SDIO_CmdIndex = cmd;
    cd.SDIO_Response = (resp_type == BSP_SDIO_RESP_LONG) ? SDIO_Response_Long  :
                       (resp_type == BSP_SDIO_RESP_NONE) ? SDIO_Response_No    :
                                                            SDIO_Response_Short;
    cd.SDIO_Wait     = SDIO_Wait_No;
    cd.SDIO_CPSM     = SDIO_CPSM_Enable;

    /* 发送前清残留标志 */
    SDIO_ClearFlag(SDIO_FLAG_CMDREND | SDIO_FLAG_CMDSENT |
                   SDIO_FLAG_CTIMEOUT | SDIO_FLAG_CCRCFAIL);

    SDIO_SendCommand(&cd);

    /* R3 响应无有效 CRC，控制器会置 CCRCFAIL 且可能不置 CMDREND：
       CCRCFAIL 置位即视为响应到达（仅 R3），其余按常规处理 */
    uint8_t is_r3 = (resp_type == BSP_SDIO_RESP_R3);
    uint32_t tick    = 0;
    uint32_t wait_us = timeout_ms * 1000u;

    for (;;) {
        if (!is_r3 && SDIO_GetFlagStatus(SDIO_FLAG_CCRCFAIL) == SET) {
            SDIO_ClearFlag(SDIO_FLAG_CCRCFAIL);
            return ERR_IO;
        }
        if (resp_type != BSP_SDIO_RESP_NONE) {
            if (SDIO_GetFlagStatus(SDIO_FLAG_CMDREND) == SET) break;
            /* R3：CCRCFAIL 置位 = 响应已到达（CRC 无效但仍有效数据），不算错误 */
            if (is_r3 && SDIO_GetFlagStatus(SDIO_FLAG_CCRCFAIL) == SET) break;
            if (SDIO_GetFlagStatus(SDIO_FLAG_CTIMEOUT) == SET) {
                SDIO_ClearFlag(SDIO_FLAG_CTIMEOUT);
                return ERR_TIMEOUT;
            }
        } else {
            if (SDIO_GetFlagStatus(SDIO_FLAG_CMDSENT) == SET) break;
        }
        if (++tick > wait_us) {
            SDIO_ClearFlag(SDIO_FLAG_CTIMEOUT);
            return ERR_TIMEOUT;
        }
        bsp_delay_us(1);
    }

    /* 等响应完全接收完（CMDACT 清零），确保响应数据完整 */
    while (SDIO_GetFlagStatus(SDIO_FLAG_CMDACT) == SET) {
        if (++tick > wait_us) {
            SDIO_ClearFlag(SDIO_FLAG_CTIMEOUT);
            return ERR_TIMEOUT;
        }
        bsp_delay_us(1);
    }

    /* 清完成标志；R3 同时清掉误报的 CCRCFAIL */
    SDIO_ClearFlag(SDIO_FLAG_CMDREND | SDIO_FLAG_CMDSENT | SDIO_FLAG_CCRCFAIL);

    /* 读响应寄存器 */
    if (resp_type != BSP_SDIO_RESP_NONE && resp) {
        resp[0] = SDIO_GetResponse(SDIO_RESP1);
        if (resp_type == BSP_SDIO_RESP_LONG) {
            resp[1] = SDIO_GetResponse(SDIO_RESP2);
            resp[2] = SDIO_GetResponse(SDIO_RESP3);
            resp[3] = SDIO_GetResponse(SDIO_RESP4);
        }
    }
    return ERR_OK;
}

/* ================================================================
 *  数据块传输（内部原语 + 对外封装）
 * ================================================================ */

/* 使能数据路径（DPSM）：必须先于数据命令调用 */
static int sdio_data_start(uint8_t channel, uint32_t len, uint32_t block_size,
                           uint8_t is_read)
{
    uint32_t bsize;

    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL)
        return ERR_PARAM;
    if (len == 0)
        return ERR_OK;
    if ((len & 3u) != 0u)               /* FIFO 按 32 位字搬移 */
        return ERR_PARAM;

    bsize = sdio_block_size_map(block_size);
    if (bsize == 0)
        return ERR_PARAM;

    /* 清残留数据标志，避免上一次传输遗留位误判 */
    SDIO_ClearFlag(SDIO_FLAG_DCRCFAIL | SDIO_FLAG_RXOVERR |
                   SDIO_FLAG_TXUNDERR | SDIO_FLAG_DTIMEOUT |
                   SDIO_FLAG_DATAEND);

    SDIO_DataInitTypeDef dd;
    dd.SDIO_DataTimeOut   = 0xFFFFFFFFu;
    dd.SDIO_DataLength    = len;
    dd.SDIO_DataBlockSize = bsize;
    dd.SDIO_TransferDir   = is_read ? SDIO_TransferDir_ToSDIO : SDIO_TransferDir_ToCard;
    dd.SDIO_TransferMode  = SDIO_TransferMode_Block;
    dd.SDIO_DPSM          = SDIO_DPSM_Enable;
    SDIO_DataConfig(&dd);

    return ERR_OK;
}

/* 等待读数据完成并搬出 FIFO */
static int sdio_data_wait_read(uint8_t channel, uint8_t *buf, uint32_t len,
                               uint32_t timeout_ms)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL || buf == NULL)
        return ERR_PARAM;
    if (len == 0)
        return ERR_OK;
    if ((len & 3u) != 0u)
        return ERR_PARAM;

    uint32_t *p    = (uint32_t *)buf;
    uint32_t words = len >> 2;
    uint32_t i     = 0;
    uint32_t tick  = 0;
    uint32_t wait_us = timeout_ms * 1000u;

    for (;;) {
        /* 尽量搬空 FIFO（RXFIFOE=空；非空即搬），防止 32 字深 FIFO 溢出 */
        while (i < words && SDIO_GetFlagStatus(SDIO_FLAG_RXFIFOE) == RESET) {
            p[i++] = SDIO_ReadData();
        }

        if (SDIO_GetFlagStatus(SDIO_FLAG_DCRCFAIL) == SET ||
            SDIO_GetFlagStatus(SDIO_FLAG_RXOVERR) == SET) {
            SDIO_ClearFlag(SDIO_FLAG_DCRCFAIL);
            SDIO_ClearFlag(SDIO_FLAG_RXOVERR);
            return ERR_IO;
        }
        if (SDIO_GetFlagStatus(SDIO_FLAG_DTIMEOUT) == SET) {
            SDIO_ClearFlag(SDIO_FLAG_DTIMEOUT);
            return ERR_TIMEOUT;
        }
        if (i >= words) break;

        if (++tick > wait_us) {
            SDIO_ClearFlag(SDIO_FLAG_DTIMEOUT);
            return ERR_TIMEOUT;
        }
        bsp_delay_us(1);
    }

    SDIO_ClearFlag(SDIO_FLAG_DATAEND);
    return ERR_OK;
}

/* 等待写数据完成 */
static int sdio_data_wait_write(uint8_t channel, const uint8_t *buf, uint32_t len,
                                uint32_t timeout_ms)
{
    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL || buf == NULL)
        return ERR_PARAM;
    if (len == 0)
        return ERR_OK;
    if ((len & 3u) != 0u)
        return ERR_PARAM;

    const uint32_t *p    = (const uint32_t *)buf;
    uint32_t words = len >> 2;
    uint32_t i     = 0;
    uint32_t tick  = 0;
    uint32_t wait_us = timeout_ms * 1000u;

    for (;;) {
        if (SDIO_GetFlagStatus(SDIO_FLAG_TXUNDERR) == SET) {
            SDIO_ClearFlag(SDIO_FLAG_TXUNDERR);
            return ERR_IO;
        }
        if (SDIO_GetFlagStatus(SDIO_FLAG_DTIMEOUT) == SET) {
            SDIO_ClearFlag(SDIO_FLAG_DTIMEOUT);
            return ERR_TIMEOUT;
        }
        if (i >= words) {
            /* 数据已全部写入 FIFO，等 DPSM 送完 */
            if (SDIO_GetFlagStatus(SDIO_FLAG_DATAEND) == SET) break;
        } else if (SDIO_GetFlagStatus(SDIO_FLAG_TXFIFOHE) == SET) {
            /* FIFO 有空位就尽量填，防止 TX 下溢 */
            while (i < words && SDIO_GetFlagStatus(SDIO_FLAG_TXFIFOHE) == SET) {
                SDIO_WriteData(p[i++]);
            }
        }
        if (++tick > wait_us) {
            SDIO_ClearFlag(SDIO_FLAG_DTIMEOUT);
            return ERR_TIMEOUT;
        }
        bsp_delay_us(1);
    }

    SDIO_ClearFlag(SDIO_FLAG_DATAEND);
    return ERR_OK;
}

/* 块读：使能数据路径 → 发读命令 → 搬出 FIFO，全程关中断。
   数据路径必须先于命令使能（命令后对端即推数据），本函数封装该硬件顺序 */
int bsp_sdio_block_read(uint8_t channel, uint8_t cmd, uint32_t arg,
                        uint8_t *buf, uint32_t len, uint32_t block_size,
                        uint32_t timeout_ms)
{
    int rc;

    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL || buf == NULL)
        return ERR_PARAM;
    if (len == 0)
        return ERR_OK;
    if ((len & 3u) != 0u)
        return ERR_PARAM;

    /* 全程关中断，防止 ISR 延迟导致 FIFO 溢出 */
    __disable_irq();

    rc = sdio_data_start(channel, len, block_size, 1);
    if (rc == ERR_OK) {
        rc = bsp_sdio_send_cmd(channel, cmd, arg, BSP_SDIO_RESP_SHORT, NULL,
                               BSP_SDIO_CMD_TIMEOUT_MS);
    }
    if (rc == ERR_OK) {
        rc = sdio_data_wait_read(channel, buf, len, timeout_ms);
    }

    __enable_irq();
    return rc;
}

/* 块写：使能数据路径 → 发写命令 → 填入 FIFO，全程关中断 */
int bsp_sdio_block_write(uint8_t channel, uint8_t cmd, uint32_t arg,
                         const uint8_t *buf, uint32_t len, uint32_t block_size,
                         uint32_t timeout_ms)
{
    int rc;

    if (channel >= SDIO_CH_MAX || s_ch[channel].periph == NULL || buf == NULL)
        return ERR_PARAM;
    if (len == 0)
        return ERR_OK;
    if ((len & 3u) != 0u)
        return ERR_PARAM;

    __disable_irq();

    rc = sdio_data_start(channel, len, block_size, 0);
    if (rc == ERR_OK) {
        rc = bsp_sdio_send_cmd(channel, cmd, arg, BSP_SDIO_RESP_SHORT, NULL,
                               BSP_SDIO_CMD_TIMEOUT_MS);
    }
    if (rc == ERR_OK) {
        rc = sdio_data_wait_write(channel, buf, len, timeout_ms);
    }

    __enable_irq();
    return rc;
}
