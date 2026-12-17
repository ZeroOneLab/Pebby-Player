#define LOG_TAG "shell_svc"
#include "log_svc.h"

#include "shell_svc.h"
#include "os_svc.h"

#include "shell.h"

#include "bsp_uart.h"
#include "board_config.h"
#include "app_config.h"
#include "error_code.h"
#include "common.h"

#if APP_SHELL_USB_CDC_EN
#include "usbd_cdc_if.h"
#endif

/* ================================================================
 *  可调参数
 * ================================================================ */

#define SHELL_TASK_STACK_WORDS  320u   /**< 32 位字，包含文件系统命令和 SD 读取的调用栈 */
#define SHELL_LINE_BYTES        144u   /**< 容纳 audio_play 命令、引号及 127 字节路径 */

/* ================================================================
 *  静态变量
 * ================================================================ */

static Shell             s_shell;           /**< 控制台实例（UART 与 USB CDC 双源合流） */
static os_mutex_handle_t s_mutex;           /**< 命令表/输出互斥 */
static os_queue_handle_t s_rx_queue;        /**< 首次使用 USART1 时创建，重复开关复用 */
static os_semaphore_handle_t s_input_ready;
static uint8_t s_started;
static volatile uint32_t s_uart_session;
static uint32_t s_seen_uart_session;
static uint8_t s_uart_input_pending;
#if APP_SHELL_USB_CDC_EN
static uint32_t s_usb_session;
static uint8_t s_usb_input_pending;
#endif

static void shell_notify_input(void)
{
    if (os_svc_in_isr()) (void)os_svc_semaphore_give_isr(s_input_ready);
    else (void)os_svc_semaphore_give(s_input_ready);
}

/* ================================================================
 *  letter-shell 回调实现（UART 与 USB CDC 双源合流）
 * ================================================================ */

/* shell 写回调 —— 调试串口 +（VCP 启用时）USB CDC 双路输出 */
static short shell_write(char *data, unsigned short len)
{
    if (bsp_uart_is_enabled(BOARD_SHELL_0_UART_IDX))
        (void)bsp_uart_send(BOARD_SHELL_0_UART_IDX, (const uint8_t *)data, len, 0x1FFF);
#if APP_SHELL_USB_CDC_EN
    (void)usb_cdc_if_write_timeout((const uint8_t *)data, (uint32_t)len,
                                   APP_SHELL_USB_WRITE_TIMEOUT_MS);
#endif
    return len;
}

/* 串口中断回调 —— 逐字节入队（ISR 上下文；队满丢字节） */
static void shell_rx_hook(void *arg, const uint8_t *data, uint16_t len)
{
    (void)arg;

    for (uint16_t i = 0; i < len; i++) {
        (void)os_svc_queue_send_isr(s_rx_queue, &data[i]);
    }
    shell_notify_input();
}

/* 由 Shell 任务清理断开的输入源留下的半行，避免重连后拼接成命令。 */
static void shell_sync_sessions(void)
{
    uint32_t uart_session = s_uart_session;
    uint8_t changed = s_seen_uart_session != uart_session && s_uart_input_pending;
    s_seen_uart_session = uart_session;
#if APP_SHELL_USB_CDC_EN
    uint32_t session = usb_cdc_if_get_session();
    if (session != s_usb_session && s_usb_input_pending) changed = 1u;
    s_usb_session = session;
#endif
    uint8_t has_input = s_shell.parser.length || s_shell.parser.keyValue;
    if (has_input && !changed) return;
    s_uart_input_pending = 0u;
#if APP_SHELL_USB_CDC_EN
    s_usb_input_pending = 0u;
#endif
    if (!has_input) return;

    os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);
    s_shell.parser.length = 0u;
    s_shell.parser.cursor = 0u;
    s_shell.parser.paramCount = 0u;
    s_shell.parser.keyValue = 0;
    s_shell.parser.buffer[0] = '\0';
    s_shell.status.tabFlag = 0u;
#if SHELL_HISTORY_MAX_NUMBER > 0
    s_shell.history.offset = 0;
#endif
    /* 空输入只刷新提示符，不执行命令，也不新增历史。 */
    shellHandler(&s_shell, '\r');
    os_svc_mutex_unlock_recursive(s_mutex);
}

/* 先排空两路缓冲，再等待通知。检查与阻塞之间到达的数据由二值信号量锁存。 */
static short shell_read(char *data, unsigned short len)
{
    if (!len) return 0;
    for (;;) {
        shell_sync_sessions();
        if (bsp_uart_is_enabled(BOARD_SHELL_0_UART_IDX) &&
            os_svc_queue_recv(s_rx_queue, data, OS_NO_WAIT) == ERR_OK) {
            if (s_seen_uart_session != s_uart_session) continue;
            s_uart_input_pending = 1u;
            return 1;
        }
#if APP_SHELL_USB_CDC_EN
        int n = usb_cdc_if_read((uint8_t *)data, 1u);
        if (s_usb_session != usb_cdc_if_get_session()) continue;
        if (n == 1) {
            s_usb_input_pending = 1u;
            return 1;
        }
#endif
        (void)os_svc_semaphore_take(s_input_ready, OS_WAIT_FOREVER);
    }
}

/* shell 加锁 —— 递归互斥锁（letter-shell 内部可能重入） */
static int shell_lock(Shell *shell)
{
    (void)shell;
    os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);
    return 0;
}

/* shell 解锁 */
static int shell_unlock(Shell *shell)
{
    (void)shell;
    os_svc_mutex_unlock_recursive(s_mutex);
    return 0;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

uint8_t shell_svc_uart_enabled(void)
{
    return bsp_uart_is_enabled(BOARD_SHELL_0_UART_IDX);
}

/* 仅由设置任务串行调用。日志和 Shell 共用一个物理口，USB CDC 独立。 */
int shell_svc_set_uart(uint8_t enabled)
{
    int ret;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (enabled > 1u) return ERR_PARAM;
    if (enabled == shell_svc_uart_enabled()) return ERR_OK;
    if (!s_started) return ERR_NOT_READY;
    if (enabled) {
        if (!s_rx_queue) s_rx_queue = os_svc_queue_create(64u, 1u);
        if (!s_rx_queue) return ERR_NO_MEM;
        ret = bsp_uart_init(BOARD_SHELL_0_UART_IDX);
        if (ret != ERR_OK) return ret;
        ret = bsp_uart_set_rx_hook(BOARD_SHELL_0_UART_IDX, shell_rx_hook, NULL);
        if (ret != ERR_OK) (void)bsp_uart_deinit(BOARD_SHELL_0_UART_IDX);
        return ret;
    }

    ret = bsp_uart_deinit(BOARD_SHELL_0_UART_IDX);
    if (ret != ERR_OK) return ret;
    uint8_t discarded;
    while (os_svc_queue_recv(s_rx_queue, &discarded, OS_NO_WAIT) == ERR_OK) {}
    s_uart_session++;
    shell_notify_input();
    return ERR_OK;
}

int shell_svc_init(void)
{
    os_task_handle_t task;
    const unsigned short buffer_size = SHELL_LINE_BYTES * (SHELL_HISTORY_MAX_NUMBER + 1u);
    char *buffer;

    s_input_ready = os_svc_semaphore_create(1u, 0u);
    if (!s_input_ready) return ERR_NO_MEM;
#if APP_SHELL_USB_CDC_EN
    usb_cdc_if_set_rx_notify(shell_notify_input);
#endif
    s_mutex = os_svc_mutex_create_recursive();
    if (!s_mutex) {
        LOG_E("shell mutex create failed");
        return ERR_NO_MEM;
    }

    /* 注册回调并初始化 shell 核心；编辑行与历史各占一行。 */
    buffer = os_svc_malloc(buffer_size);
    if (!buffer) {
        LOG_E("shell line buffer allocate failed");
        return ERR_NO_MEM;
    }
    s_shell.write  = shell_write;
    s_shell.read   = shell_read;
    s_shell.lock   = shell_lock;
    s_shell.unlock = shell_unlock;

    shellInit(&s_shell, buffer, buffer_size);
#if APP_SHELL_USB_CDC_EN
    s_usb_session = usb_cdc_if_get_session();
#endif

    /* 无输入时阻塞等待。 */
    task = os_svc_task_create("shell_svc",
                              shellTask,
                              &s_shell,
                              SHELL_TASK_STACK_WORDS,
                              OS_PRIO_HIGH);
    if (!task) {
        os_svc_free(buffer);
        LOG_E("shell task create failed");
        return ERR_NO_MEM;
    }

    s_started = 1u;
    LOG_I("shell service started");
    return ERR_OK;
}
