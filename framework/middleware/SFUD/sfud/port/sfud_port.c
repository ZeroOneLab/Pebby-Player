/*
 * This file is part of the Serial Flash Universal Driver Library.
 *
 * Copyright (c) 2016-2018, Armink, <armink.ztl@gmail.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * 'Software'), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED 'AS IS', WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * Function: Portable interface for each platform.
 * Created on: 2016-04-23
 */

#include "sfud.h"
#include "board_config.h"
#include "bsp_spi.h"
#include "bsp_gpio.h"
#include "error_code.h"
#include "os_svc.h"

#include <stdarg.h>
#include <stdio.h>

#define LOG_TAG "sfud"
#include "log_svc.h"

static os_mutex_handle_t s_spi_lock = NULL;  /**< SPI 总线互斥锁（RTOS） */

/* SPI 总线写读：先发 write_size 字节，再收 read_size 字节（接收时发 0xFF 产生时钟） */
static sfud_err spi_write_read(const sfud_spi *spi, const uint8_t *write_buf,
                               size_t write_size, uint8_t *read_buf, size_t read_size)
{
    size_t i;

    (void)spi;

    bsp_gpio_write(BOARD_EXT_FLASH_0_GPIO_CS_IDX, 0);   /* CS 拉低，选中 */
    for (i = 0; i < write_size; i++) {
        uint8_t dummy;
        bsp_spi_transfer(BOARD_EXT_FLASH_0_SPI_IDX, &write_buf[i], &dummy, 1);
    }
    for (i = 0; i < read_size; i++) {
        bsp_spi_transfer(BOARD_EXT_FLASH_0_SPI_IDX, NULL, &read_buf[i], 1);
    }
    bsp_gpio_write(BOARD_EXT_FLASH_0_GPIO_CS_IDX, 1);   /* CS 拉高，释放 */

    return SFUD_SUCCESS;
}

static void spi_lock(const sfud_spi *spi)
{
    (void)spi;
    if (s_spi_lock) os_svc_mutex_lock(s_spi_lock, OS_WAIT_FOREVER);
}

static void spi_unlock(const sfud_spi *spi)
{
    (void)spi;
    if (s_spi_lock) os_svc_mutex_unlock(s_spi_lock);
}

/* SFUD 硬件初始化：SPI 外设 + CS 引脚 + 回调绑定（sfud_init 时逐设备调用） */
sfud_err sfud_spi_port_init(sfud_flash *flash)
{
    if (bsp_spi_init(BOARD_EXT_FLASH_0_SPI_IDX) != ERR_OK)
        return SFUD_ERR_NOT_FOUND;

    bsp_gpio_init(BOARD_EXT_FLASH_0_GPIO_CS_IDX);
    bsp_gpio_write(BOARD_EXT_FLASH_0_GPIO_CS_IDX, 1);   /* 默认释放 CS */

    if (!s_spi_lock) s_spi_lock = os_svc_mutex_create();

    flash->spi.wr        = spi_write_read;
    flash->spi.lock      = spi_lock;
    flash->spi.unlock    = spi_unlock;
    flash->retry.delay   = NULL;
    flash->retry.times   = 10000;

    return SFUD_SUCCESS;
}

/* SFUD 日志：接入项目 EasyLogger，避免依赖 printf */
void sfud_log_debug(const char *file, const long line, const char *format, ...)
{
    va_list args;
    char buf[256];

    (void)file;
    (void)line;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    LOG_D("%s", buf);
}

void sfud_log_info(const char *format, ...)
{
    va_list args;
    char buf[256];

    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    LOG_I("%s", buf);
}
