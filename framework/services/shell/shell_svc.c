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

#if APP_SHELL_USB_CDC_EN
#define SHELL_READ_POLL_MS  5u          /**< USB CDC 就绪时的读取轮询（ms） */
#define SHELL_READ_IDLE_MS  50u         /**< USB CDC 未就绪时的轮询（ms），兼顾 tickless */
#endif

/* ================================================================
 *  静态变量
 * ================================================================ */

static Shell             s_shell;           /**< 控制台实例（UART 与 USB CDC 双源合流） */
static os_mutex_handle_t s_mutex;           /**< 命令表/输出互斥 */
static os_queue_handle_t s_rx_queue;        /**< 串口中断 → shell 任务的字节队列 */
#if APP_SHELL_USB_CDC_EN
static uint32_t s_usb_session;
static uint8_t s_usb_input_pending;
#endif

/* ================================================================
 *  letter-shell 回调实现（UART 与 USB CDC 双源合流）
 * ================================================================ */

/* shell 写回调 —— 调试串口 +（VCP 启用时）USB CDC 双路输出 */
static short shell_write(char *data, unsigned short len)
{
    bsp_uart_send(BOARD_SHELL_0_UART_IDX, (const uint8_t *)data, len, 0x1FFF);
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
}

#if APP_SHELL_USB_CDC_EN
/* 只在 Shell 任务中取消含 USB 输入的半行；纯 UART 输入跨开关保持。 */
static void shell_sync_usb_session(void)
{
    uint32_t session = usb_cdc_if_get_session();

    if (s_shell.parser.length == 0u && s_shell.parser.keyValue == 0)
        s_usb_input_pending = 0u;
    if (session == s_usb_session) return;
    s_usb_session = session;
    if (!s_usb_input_pending) return;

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
    s_usb_input_pending = 0u;
    /* 空输入只刷新提示符，不执行命令，也不新增历史。 */
    shellHandler(&s_shell, '\r');
    os_svc_mutex_unlock_recursive(s_mutex);
}
#endif

/* shell 读回调 —— 双源合流：UART 队列（带超时等待）+ USB CDC 缓冲（轮询）；
   VCP 未启用时为纯 UART 阻塞读 */
static short shell_read(char *data, unsigned short len)
{
#if APP_SHELL_USB_CDC_EN
    if (len == 0u) return 0;

    for (;;) {
        shell_sync_usb_session();
        /* UART 优先；USB 未就绪时降低轮询频率，避免卡住 tickless。 */
        uint32_t poll_ms = usb_cdc_if_is_ready() ? SHELL_READ_POLL_MS : SHELL_READ_IDLE_MS;

        if (os_svc_queue_recv(s_rx_queue, data, poll_ms) == ERR_OK) {
            shell_sync_usb_session();
            return 1;
        }

        shell_sync_usb_session();
        /* letter-shell 每次处理一个字节；跨会话读到的字节不交给解析器。 */
        int n = usb_cdc_if_read((uint8_t *)data, 1u);
        if (n == 1 && s_usb_session == usb_cdc_if_get_session()) {
            s_usb_input_pending = 1u;
            return 1;
        }
    }
#else
    for (unsigned short i = 0; i < len; i++) {
        if (os_svc_queue_recv(s_rx_queue, &data[i], OS_WAIT_FOREVER) != ERR_OK) {
            return (short)i;
        }
    }
    return (short)len;
#endif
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

int shell_svc_init(void)
{
    os_task_handle_t task;
    const unsigned short buffer_size = SHELL_LINE_BYTES * (SHELL_HISTORY_MAX_NUMBER + 1u);
    char *buffer;

    /* 1. 初始化调试串口 */
    int ret = bsp_uart_init(BOARD_SHELL_0_UART_IDX);
    if (ret != ERR_OK) {
        LOG_E("shell uart init failed: %d", ret);
        return ret;
    }

    /* 2. 创建接收队列并注册串口中断回调（须在 shell 任务启动前完成） */
    s_rx_queue = os_svc_queue_create(64, 1);
    if (!s_rx_queue) {
        LOG_E("shell rx queue create failed");
        return ERR_NO_MEM;
    }
    ret = bsp_uart_set_rx_hook(BOARD_SHELL_0_UART_IDX, shell_rx_hook, NULL);
    if (ret != ERR_OK) {
        LOG_E("shell uart hook register failed: %d", ret);
        return ret;
    }

    /* 3. 创建互斥锁并注册 letter-shell 回调 */
    s_mutex = os_svc_mutex_create_recursive();
    if (!s_mutex) {
        LOG_E("shell mutex create failed");
        return ERR_NO_MEM;
    }

    /* 4. 注册回调并初始化 shell 核心；编辑行与历史各占一行。 */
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

    /* 5. 创建 shell 任务（无输入时阻塞在队列等待 / CDC 轮询） */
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

    LOG_I("shell service started");
    return ERR_OK;
}
