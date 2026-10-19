/**
 * @file    boot_board.h
 * @brief   Bootloader board bindings (clock, pins, UART, SDIO, flash sectors)
 *
 * Keep all MCU/board-specific values in this file. The boot flow and the
 * drivers consume these names and do not hard-code a pin or a sector.
 */

#ifndef BOOT_BOARD_H
#define BOOT_BOARD_H

#include "stm32f4xx_hal.h"
#include "partition_map.h"

/* ---- SRAM range used by the application vector sanity check ---- */
#define BOOT_SRAM_START                 0x20000000u
#define BOOT_SRAM_END                   0x20018000u

/* ---- Clock: HSE 8 MHz -> 84 MHz, PLLQ = 7 -> 48 MHz ---- */
#define BOOT_PLL_M                      8u
#define BOOT_PLL_N                      336u
#define BOOT_PLL_P                      RCC_PLLP_DIV4
#define BOOT_PLL_Q                      7u
#define BOOT_FLASH_LATENCY              FLASH_LATENCY_2
#define BOOT_APB1_DIV                   RCC_HCLK_DIV2
#define BOOT_APB2_DIV                   RCC_HCLK_DIV1

/* ---- Debug UART ---- */
#define BOOT_UART_INSTANCE              USART1
#define BOOT_UART_BAUD                  1000000u
#define BOOT_UART_GPIO_PORT             GPIOA
#define BOOT_UART_TX_PIN                GPIO_PIN_9
#define BOOT_UART_RX_PIN                GPIO_PIN_10
#define BOOT_UART_GPIO_AF               GPIO_AF7_USART1
#define BOOT_UART_GPIO_CLK_ENABLE()     __HAL_RCC_GPIOA_CLK_ENABLE()
#define BOOT_UART_CLK_ENABLE()          __HAL_RCC_USART1_CLK_ENABLE()

/* ---- SSD1306 bit-bang OLED ---- */
#define BOOT_OLED_PORT                  GPIOB
#define BOOT_OLED_SCK_PIN               GPIO_PIN_10
#define BOOT_OLED_MOSI_PIN              GPIO_PIN_15
#define BOOT_OLED_CS_PIN                GPIO_PIN_12
#define BOOT_OLED_DC_PIN                GPIO_PIN_14
#define BOOT_OLED_RES_PIN               GPIO_PIN_13
#define BOOT_OLED_CLK_ENABLE()          __HAL_RCC_GPIOB_CLK_ENABLE()

/* ---- SDIO ---- */
#define BOOT_SDIO_INSTANCE              SDIO
#define BOOT_SDIO_CLK_DIV               6u
#define BOOT_SDIO_GPIO_AF               GPIO_AF12_SDIO
#define BOOT_SDIO_DATA_PORT             GPIOC
#define BOOT_SDIO_DATA_PINS             (GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | \
                                         GPIO_PIN_11 | GPIO_PIN_12)
#define BOOT_SDIO_CMD_PORT              GPIOD
#define BOOT_SDIO_CMD_PIN               GPIO_PIN_2
#define BOOT_SDIO_GPIO_CLK_ENABLE()     do { \
                                            __HAL_RCC_GPIOC_CLK_ENABLE(); \
                                            __HAL_RCC_GPIOD_CLK_ENABLE(); \
                                        } while (0)
#define BOOT_SDIO_CLK_ENABLE()          __HAL_RCC_SDIO_CLK_ENABLE()
#define BOOT_SDIO_CLK_DISABLE()         __HAL_RCC_SDIO_CLK_DISABLE()

/* ---- Card detect and force-update key ---- */
#define BOOT_SD_CD_PORT                 GPIOC
#define BOOT_SD_CD_PIN                  GPIO_PIN_6
#define BOOT_SD_CD_CLK_ENABLE()         __HAL_RCC_GPIOC_CLK_ENABLE()
#define BOOT_KEY_PORT                   GPIOC
#define BOOT_KEY_PIN                    GPIO_PIN_13
#define BOOT_KEY_CLK_ENABLE()           __HAL_RCC_GPIOC_CLK_ENABLE()

/* ---- App flash erase: F401 sectors 4..7 (64K + 64K + 128K + 128K) ---- */
#define BOOT_APP_FLASH_FIRST_SECTOR     FLASH_SECTOR_4
#define BOOT_APP_FLASH_SECTOR_COUNT     FLASH_APP_SECTOR_COUNT
#define BOOT_APP_FLASH_VOLTAGE_RANGE    FLASH_VOLTAGE_RANGE_3

#endif /* BOOT_BOARD_H */
