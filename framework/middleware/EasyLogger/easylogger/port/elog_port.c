/*
 * This file is part of the EasyLogger Library.
 *
 * Copyright (c) 2015, Armink, <armink.ztl@gmail.com>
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
 * Created on: 2015-04-28
 */
 
#include <elog.h>

#include <stdio.h>
#include "bsp_uart.h"
#include "bsp_system.h"
#include "board_config.h"
#include "app_config.h"
#include "os_svc.h"
#include "error_code.h"

#if APP_LOG_USB_CDC_EN
#include "usbd_cdc_if.h"
#endif

static os_mutex_handle_t s_elog_mutex;

/**
 * EasyLogger port initialize
 *
 * @return result
 */
ElogErrCode elog_port_init(void) {
    int ret = bsp_uart_init(BOARD_LOG_0_UART_IDX);

    if (ret != ERR_OK) return (ElogErrCode)ret;
    if (!s_elog_mutex)
        s_elog_mutex = os_svc_mutex_create_recursive();
    return s_elog_mutex ? ELOG_NO_ERR : (ElogErrCode)ERR_NO_MEM;
}

/**
 * EasyLogger port deinitialize
 *
 */
void elog_port_deinit(void) {

    /* add your code here */

}

/**
 * output log port interface
 *
 * @param log output of log
 * @param size log size
 */
void elog_port_output(const char *log, size_t size) {

    /* 调试串口恒发 */
    bsp_uart_send(BOARD_LOG_0_UART_IDX, (const uint8_t *)log, size, 0x1FFF);
#if APP_LOG_USB_CDC_EN
    /* USB 虚拟串口同发（未就绪自动丢弃） */
    (void)usb_cdc_if_write((const uint8_t *)log, (uint32_t)size);
#endif
}

/**
 * output lock
 */
void elog_port_output_lock(void) {

    /* 互斥锁保护日志输出，防止多任务日志行交错（不屏蔽中断） */
    os_svc_mutex_lock_recursive(s_elog_mutex, OS_WAIT_FOREVER);
}

/**
 * output unlock
 */
void elog_port_output_unlock(void) {

    os_svc_mutex_unlock_recursive(s_elog_mutex);
}

/**
 * get current time interface
 *
 * @return current time
 */
const char *elog_port_get_time(void) {
    
    /* 格式: HH:MM:SS.ms（系统上电以来的运行时间） */
    static char time_str[16];
    uint32_t uptime_ms = os_svc_get_tick_ms();
    uint32_t total_sec = uptime_ms / 1000u;
    uint32_t ms        = uptime_ms % 1000u;
    uint32_t h  = total_sec / 3600u;
    uint32_t m  = (total_sec % 3600u) / 60u;
    uint32_t s  = total_sec % 60u;

    snprintf(time_str, sizeof(time_str), "%02u:%02u:%02u.%03u",
             (unsigned)h, (unsigned)m, (unsigned)s, (unsigned)ms);
    return time_str;
}

/**
 * get current process name interface
 *
 * @return current process name
 */
const char *elog_port_get_p_info(void) {
    
    /* add your code here */
    return "";
}

/**
 * get current thread name interface
 *
 * @return current thread name
 */
const char *elog_port_get_t_info(void) {
    
    /* add your code here */
    return "";
}
