/**
 * @file    board_config.h
 * @brief   板级硬件描述 —— 器件地址 / 总线通道映射 / 引脚定义
 *
 * 本文件仅包含硬件事实：器件连到哪个总线、什么地址、什么引脚。
 * 换板子只需修改此文件 。
 *
 * 命名规则：
 *  - 实例事实宏：BOARD_<模块>_<序号>_<协议>_<语义后缀...>
 *    （序号 0 基、恒带，仅 1 路也带；协议词表：GPIO/PWM/ADC/I2C/SPI/UART/RS485/SDIO/EXTI/MODBUS）
 *  - 总线资源宏：BOARD_<协议>_<序号>_<后缀>（如 I2C_0_IDX、SPI_0_IDX）
 *  - 豁免（无序号）：系统/芯片事实；组级选型/机制开关（FLASH_INTERNAL_EN、KEY_GPIO/ADC_EN）
 *
 * 引脚逻辑序号（BOARD_xxx_GPIO_IDX）：登记进 bsp_gpio.c 的 s_ch[] 表才能使用；
 * 未登记的序号仅作定义占位，调用 bsp_gpio_init() 会返回 ERR_PARAM。
 */

#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include "stm32f4xx.h"
/* ================================================================
 *  芯片基础信息
 * ================================================================ */
#define BOARD_CHIP_NAME                 "STM32F401RET6"   /**< @brief 当前芯片名（日志用） */
#define BOARD_HSE_HZ                    8000000u        /**< @brief 外部高速晶振频率（Hz，须与 stm32f4xx_hal_conf.h 的 HSE_VALUE 一致） */
#define BOARD_LSE_HZ                    32768u          /**< @brief 外部低速晶振频率（Hz，RTC 用） */
#define BOARD_CPU_CLOCK_HZ              SystemCoreClock /**< @brief 系统主频 HCLK（运行时实际值） */
#define BOARD_SYSTEM_TICK_HZ            1000u           /**< @brief 系统时基频率 */
#define BOARD_RAM_SIZE                  (96u * 1024u)   /**< @brief SRAM 总容量（字节） */
#define BOARD_CHIP_FLASH_TOTAL_SIZE     (512u * 1024u)  /**< @brief 芯片内部 Flash 总容量 */
#define BOARD_CHIP_FLASH_BASE_ADDR      0x08000000u     /**< @brief 芯片内部 Flash 基地址 */
#define BOARD_CHIP_FLASH_PAGE_SIZE      (16u * 1024u)   /**< @brief 最小擦除扇区（F4 无页概念：16K×4 / 64K / 128K×3） */
#define BOARD_CHIP_FLASH_ERASE_GRAN     (16u * 1024u)   /**< @brief 存储栈擦除粒度 */
#define BOARD_CHIP_FLASH_WRITE_GRAN     8               /**< @brief 写粒度（bit，字节编程） */

/* ================================================================
 *  I2C 总线
 * ================================================================ */
/* ── 总线索引 ── */
#define BOARD_I2C_0_IDX                 0u              /**< @brief I2C_0 总线逻辑索引 */

/* ── I2C_0 引脚（软件I2C，开漏输出，板上带外部上拉） ── */
#define BOARD_I2C_0_GPIO_SCL_IDX        0u              /**< @brief I2C_0 SCL（PB8 开漏输出） */
#define BOARD_I2C_0_GPIO_SDA_IDX        1u              /**< @brief I2C_0 SDA（PB9 开漏输出） */


/* ================================================================
 *  SPI 总线
 * ================================================================ */
/* ── SPI_0（SPI2 单线只发送，SCK=PB10 / MOSI(SDA)=PB15，PB11 未使用） ── */
#define BOARD_SPI_0_IDX                 0u              /**< @brief SPI_0 总线逻辑索引 */


/* ================================================================
 *  I2S 总线
 * ================================================================ */
/* ── I2S_0 总线（ES8388 音频数据，I2S3 主发送，MCLK=256×Fs） ── */
#define BOARD_I2S_0_IDX                 0u              /**< @brief I2S_0 总线逻辑索引（I2S3） */
#define BOARD_I2S_0_MCLK_GPIO_IDX       13u             /**< @brief I2S_0 MCLK（PC7，AF6，主时钟输出 256×Fs） */
#define BOARD_I2S_0_LRCK_GPIO_IDX       14u             /**< @brief I2S_0 LRCK/WS（PA15，AF6；占用 JTDI，须释放 JTAG） */
#define BOARD_I2S_0_SCLK_GPIO_IDX       15u             /**< @brief I2S_0 SCLK/CK（PB3，AF6；占用 JTDO，须释放 JTAG） */
#define BOARD_I2S_0_SDIN_GPIO_IDX       16u             /**< @brief I2S_0 SDIN/SD（PB5，AF6，MCU→编解码器） */


/* ================================================================
 *  调试串口
 * ================================================================ */
/* ── SHELL 交互终端 ── */
#define BOARD_SHELL_0_UART_IDX          0u              /**< @brief SHELL 调试终端串口（USART1，1000000bps） */

/* ── 日志输出终端（EasyLogger） ── */
#define BOARD_LOG_0_UART_IDX            0u              /**< @brief 日志输出串口（USART1，1000000bps，与 SHELL 共用） */


/* ================================================================
 *  显示设备
 * ================================================================ */
/* ── OLED 显示屏（SSD1306，128×64，4线SPI：SCK/MOSI 走 SPI_0 总线，CS/RES/DC 走 GPIO） ── */
#define BOARD_LCD_0_SPI_IDX            BOARD_SPI_0_IDX /**< @brief OLED 挂载的 SPI 总线 */
#define BOARD_LCD_0_GPIO_RES_IDX       8u              /**< @brief OLED RES（PB13，LOW=复位） */
#define BOARD_LCD_0_GPIO_DC_IDX        9u              /**< @brief OLED DC（PB14，LOW=命令/HIGH=数据） */
#define BOARD_LCD_0_GPIO_CS_IDX        7u              /**< @brief OLED CS（PB12，LOW=选中） */


/* ================================================================
*  人机交互设备
 * ================================================================ */
/* ── 按键（本板实现方式：GPIO 或 ADC） ── */
#define BOARD_KEY_GPIO_EN               1u              /**< @brief 按键用 GPIO 读取 */
#define BOARD_KEY_0_GPIO_IDX            2u              /**< @brief 按键0（PA8，上拉输入，LOW 有效） */
#define BOARD_KEY_1_GPIO_IDX            3u              /**< @brief 按键1（PA4，上拉输入，LOW 有效） */
#define BOARD_KEY_2_GPIO_IDX            4u              /**< @brief 按键2（PC0，上拉输入，LOW 有效） */
#define BOARD_KEY_3_GPIO_IDX            5u              /**< @brief 按键3（PB7，上拉输入，LOW 有效） */
#define BOARD_KEY_4_GPIO_IDX            6u              /**< @brief 按键4（PC13，上拉输入，LOW 有效） */


/* ================================================================
 *  传感器设备
 * ================================================================ */
/* ── 电压采集（PA6 分压检测，引脚模式由 bsp_adc.c 自行配置为模拟输入） ── */
#define BOARD_VOLTAGE_0_ADC_EN          1u              /**< @brief 电压采集用 ADC 分压检测 */
#define BOARD_VOLTAGE_0_ADC_IDX         0u              /**< @brief 电压采集 bsp_adc 逻辑通道索引（PA6） */
#define BOARD_VOLTAGE_0_ADC_R1_KOHM     10.0f           /**< @brief 分压上电阻（kΩ） */
#define BOARD_VOLTAGE_0_ADC_R2_KOHM     10.0f           /**< @brief 分压下电阻（kΩ） */


/* ================================================================
 *  音频设备
 * ================================================================ */
/* ── ES8388 音频编解码器（控制走软件I2C，数据走I2S） ── */
#define BOARD_AUDIO_CODEC_0_I2C_EN            1u              /**< @brief 本板使用 ES8388 音频编解码器 */
#define BOARD_AUDIO_CODEC_0_I2C_CHANNEL       BOARD_I2C_0_IDX /**< @brief ES8388 挂 I2C_0（PB8/PB9） */
#define BOARD_AUDIO_CODEC_0_I2S_CHANNEL       BOARD_I2S_0_IDX /**< @brief ES8388 挂 I2S_0（I2S3） */
#define BOARD_AUDIO_CODEC_0_I2C_ADDR          0x10u           /**< @brief ES8388 7 位 I2C 设备地址（AD0 接地） */


/* ================================================================
 *  存储
 * ================================================================ */
/* ── 存储 Flash（本板无外部 SPI NOR，存储由片内 Flash 承载） ── */
#define BOARD_FLASH_INTERNAL_EN         1u              /**< @brief 存储由片内 Flash 承载 */
#define BOARD_FLASH_BASE_ADDR           BOARD_CHIP_FLASH_BASE_ADDR
#define BOARD_FLASH_TOTAL_SIZE          BOARD_CHIP_FLASH_TOTAL_SIZE
#define BOARD_FLASH_ERASE_GRAN          BOARD_CHIP_FLASH_ERASE_GRAN
#define BOARD_FLASH_WRITE_GRAN          BOARD_CHIP_FLASH_WRITE_GRAN

/* ── SD 卡（SDIO 协议） ── */
/* DAT0=PC8 / DAT1=PC9 / DAT2=PC10 / DAT3=PC11 / CK=PC12 / CMD=PD2
 * 时钟为离散档位：SDIO_CK = SDIOCLK(24MHz) / (2*div + 2)，最高档即 SDIOCLK/2 */
#define BOARD_SD_0_SDIO_CH              0u              /**< @brief SDIO 通道号 */
#define BOARD_SD_0_SDIO_CLK_INIT_HZ     400000u         /**< @brief SD 卡识别阶段时钟 */
#define BOARD_SD_0_SDIO_CLK_RUN_HZ      12000000u       /**< @brief SD 卡传输阶段时钟（板级上限，实测稳定；SD 规范 ≤25MHz） */
#define BOARD_SD_0_GPIO_CD_IDX          10u             /**< @brief SD 卡检测（PC6 LOW=插入） */

#endif /* BOARD_H */
