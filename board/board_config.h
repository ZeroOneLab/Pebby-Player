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
 *  - 豁免（无序号）：系统/芯片事实；组级选型/机制开关（FLASH_SFUD/INTERNAL_EN、KEY_GPIO/ADC_EN）
 */

#ifndef BOARD_H
#define BOARD_H

#include <stdint.h>
#include "stm32f4xx.h"
/* ================================================================
 *  芯片基础信息
 * ================================================================ */
#define BOARD_CHIP_NAME                 "STM32F401RET6"   /**< @brief 当前芯片名（日志用） */
#define BOARD_CHIP_ID                   BOARD_CHIP_STM32F401x
#define BOARD_HSE_HZ                    8000000u        /**< @brief 外部晶振频率（Hz） */
#define BOARD_CPU_CLOCK_HZ              SystemCoreClock /**< @brief 系统主频 HCLK */
#define BOARD_SYSTEM_TICK_HZ            1000u           /**< @brief 系统时基频率 */
#define BOARD_RAM_SIZE                  (48u * 1024u)   /**< @brief SRAM 总容量（字节） */
#define BOARD_CHIP_FLASH_TOTAL_SIZE     (256u * 1024u)  /**< @brief 芯片内部 Flash 总容量 */
#define BOARD_CHIP_FLASH_BASE_ADDR      0x08000000u     /**< @brief 芯片内部 Flash 基地址 */
#define BOARD_CHIP_FLASH_PAGE_SIZE      (2u * 1024u)    /**< @brief 物理擦除页 */
#define BOARD_CHIP_FLASH_ERASE_GRAN     (32u * 1024u)   /**< @brief 存储栈擦除粒度 */
#define BOARD_CHIP_FLASH_WRITE_GRAN     8               /**< @brief 写粒度（bit） */

/* ================================================================
 *  I2C 总线
 * ================================================================ */
/* ── 总线索引 ── */
#define BOARD_I2C_0_IDX                 0u              /**< @brief I2C_0 总线逻辑索引 */

/* ── I2C_0 引脚（软件I2C） ── */
#define BOARD_I2C_0_GPIO_SCL_IDX        4u              /**< @brief I2C_0 SCL（PB6 开漏输出） */
#define BOARD_I2C_0_GPIO_SDA_IDX        5u              /**< @brief I2C_0 SDA（PB7 开漏输出） */


/* ================================================================
 *  SPI 总线
 * ================================================================ */
/* ── SPI_0 ── */
#define BOARD_SPI_0_IDX                 0u              /**< @brief SPI_0 总线逻辑索引（SCK=PB3 / MISO=PB4 / MOSI=PB5，SPI3 默认引脚） */


/* ================================================================
 *  调试串口
 * ================================================================ */
/* ── SHELL 交互终端 ── */
#define BOARD_SHELL_0_UART_IDX          0u              /**< @brief SHELL 调试终端串口（USART1，115200bps） */

/* ── 日志输出终端（EasyLogger） ── */
#define BOARD_LOG_0_UART_IDX            0u              /**< @brief 日志输出串口（USART1，115200bps，与 SHELL 共用） */


/* ================================================================
 *  外部存储
 * ================================================================ */
/* ── 外部 SPI NOR Flash（W25Q64） ── */
#define BOARD_EXT_FLASH_0_SPI_IDX         BOARD_SPI_0_IDX /**< @brief 外部 Flash 挂载的 SPI 总线（18MHz，模式0） */
#define BOARD_EXT_FLASH_0_GPIO_CS_IDX    12u             /**< @brief 外部 Flash CS（PC13，LOW） */
#define BOARD_EXT_FLASH_0_SPI_SFUD_IDX    0u              /**< @brief 外部 Flash SFUD 设备序号（sfud_cfg.h） */

#define BOARD_EXT_FLASH_0_SPI_TOTAL_SIZE  (8u * 1024u * 1024u)  /**< @brief 外部 Flash  容量（字节） */
#define BOARD_EXT_FLASH_0_SPI_SECTOR_SIZE (4u * 1024u)          /**< @brief 外部 Flash  扇区大小（字节） */
#define BOARD_EXT_FLASH_0_SPI_WRITE_GRAN  8                     /**< @brief 外部 Flash  写粒度（bit，字节编程） */


/* ================================================================
 *  显示设备
 * ================================================================ */
/* ── OLED 显示屏（SSD1306，4线SPI） ── */
#define BOARD_LCD_0_SPI_IDX            BOARD_SPI_1_IDX /**< @brief OLED 挂载的 SPI 总线（9MHz，模式3） */
#define BOARD_LCD_0_GPIO_RES_IDX       18u             /**< @brief OLED RES（PC4，LOW=复位） */
#define BOARD_LCD_0_GPIO_DC_IDX        19u             /**< @brief OLED DC（PA6，LOW=命令/HIGH=数据） */
#define BOARD_LCD_0_GPIO_CS_IDX        20u             /**< @brief OLED CS（PC5，LOW=选中） */


/* ================================================================
 *  数字量输出设备
 * ================================================================ */
/* ── LED0 指示灯（GPIO 直驱） ── */
#define BOARD_LED_0_GPIO_EN             1u              /**< @brief LED0 用 GPIO 直驱输出 */
#define BOARD_LED_0_GPIO_IDX            0u              /**< @brief LED0 指示灯（PC6，LOW） */


/* ================================================================
*  人机交互设备
 * ================================================================ */
/* ── 按键（本板实现方式：GPIO 或 ADC） ── */
#define BOARD_KEY_GPIO_EN               1u              /**< @brief 按键用 GPIO 读取 */
#define BOARD_KEY_0_GPIO_IDX            13u             /**< @brief 按键0（PA0，HIGH） */
#define BOARD_KEY_1_GPIO_IDX            14u             /**< @brief 按键1（PC3，LOW） */
#define BOARD_KEY_2_GPIO_IDX            15u             /**< @brief 按键2（PC2，LOW） */
#define BOARD_KEY_3_GPIO_IDX            16u             /**< @brief 按键3（PC1，LOW） */


/* ================================================================
 *  传感器设备
 * ================================================================ */


/* ================================================================
 *  存储
 * ================================================================ */
/* ── 存储 Flash 选型 ── */
#define BOARD_FLASH_SFUD_EN             1u              /**< @brief 存储由外部 SPI NOR（W25Q64）承载 */
#define BOARD_FLASH_INTERNAL_EN         0u              /**< @brief 存储由片内 Flash 承载（备用方案） */

#if BOARD_FLASH_SFUD_EN
#define BOARD_FLASH_BASE_ADDR           0u
#define BOARD_FLASH_TOTAL_SIZE          BOARD_EXT_FLASH_0_SPI_TOTAL_SIZE
#define BOARD_FLASH_ERASE_GRAN          BOARD_EXT_FLASH_0_SPI_SECTOR_SIZE
#define BOARD_FLASH_WRITE_GRAN          BOARD_EXT_FLASH_0_SPI_WRITE_GRAN
#elif BOARD_FLASH_INTERNAL_EN
#define BOARD_FLASH_BASE_ADDR           BOARD_CHIP_FLASH_BASE_ADDR
#define BOARD_FLASH_TOTAL_SIZE          BOARD_CHIP_FLASH_TOTAL_SIZE
#define BOARD_FLASH_ERASE_GRAN          BOARD_CHIP_FLASH_ERASE_GRAN
#define BOARD_FLASH_WRITE_GRAN          BOARD_CHIP_FLASH_WRITE_GRAN
#endif

/* ── SD 卡（SDIO 协议） ── */
#define BOARD_SD_0_SDIO_CH              0u              /**< @brief SDIO 通道号 */
#define BOARD_SD_0_SDIO_CLK_INIT_HZ     400000u         /**< @brief SD 卡识别阶段时钟（Hz，SD 规范 ≤400kHz） */
#define BOARD_SD_0_SDIO_CLK_RUN_HZ      12000000u       /**< @brief SD 卡传输阶段时钟（Hz，SD 规范 ≤25MHz） */
#define BOARD_SD_0_GPIO_CD_IDX          11u             /**< @brief SD 卡检测（PA15，LOW=插入） */

#endif /* BOARD_H */
