/**
 * @file    shell_svc_sys_cmd.c
 * @brief   系统通用 Shell 命令
 */

#include "shell.h"

#include "os_svc.h"
#include "log_svc.h"

#include "stdio.h"
#include "string.h"

/* ================================================================
 *  ps —— 任务列表
 * ================================================================ */

/* 返回千分比；超长统计区间先缩放分母，避免乘法溢出。 */
static uint32_t cpu_permille(uint64_t run, uint64_t total)
{
    if (total == 0u) return 0u;
    if (run >= total) return 1000u;
    if (total > UINT64_MAX / 1000u)
        return (uint32_t)(run / (total / 1000u));
    return (uint32_t)(run * 1000u / total);
}

static void cmd_ps(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    /* 缓存用于相邻两次 ps 的 CPU 差分统计。 */
    #define PS_SNAP_MAX  12
    #define PS_NAME_LEN  16

    typedef struct {
        char name[PS_NAME_LEN];
        uint64_t rt;
    } ps_snap_t;

    static uint32_t s_snap_cnt;
    static uint64_t s_snap_total;
    static ps_snap_t s_snap[PS_SNAP_MAX];
    uint32_t task_count = os_svc_get_task_count();
    uint64_t total = 0u;
    uint64_t d_total;
    uint32_t actual;
    os_task_info_t *info;

    if (task_count == 0u) {
        shellWriteString(shellGetCurrent(), "ps: no tasks\r\n");
        return;
    }
    info = (os_task_info_t *)os_svc_malloc(task_count * sizeof(*info));
    if (!info) {
        shellWriteString(shellGetCurrent(), "ps: snapshot allocation failed\r\n");
        return;
    }
    actual = os_svc_get_task_info_array(info, task_count, &total);
    if (actual == 0u) {
        shellWriteString(shellGetCurrent(), "ps: snapshot unavailable\r\n");
        os_svc_free(info);
        return;
    }
    d_total = total - s_snap_total;

    shellPrint(shellGetCurrent(), "\r\nTasks: %lu   Stack: bytes\r\n",
               (unsigned long)actual);
    shellWriteString(shellGetCurrent(),
        "TASK             STATE PRI     TOTAL      FREE       MIN     CPU\r\n"
        "---------------- ----- --- --------- --------- --------- -------\r\n");

    for (uint32_t i = 0u; i < actual; i++) {
        const char *ss;
        char cpu_str[8];
        char total_str[12], free_str[12];
        uint64_t prev = 0u;

        switch (info[i].state) {
        case OS_TASK_STATE_RUNNING:   ss = "RUN"; break;
        case OS_TASK_STATE_READY:     ss = "READY"; break;
        case OS_TASK_STATE_BLOCKED:   ss = "WAIT"; break;
        case OS_TASK_STATE_SUSPENDED: ss = "SUSP"; break;
        case OS_TASK_STATE_DELETED:   ss = "DEL"; break;
        default:                     ss = "?"; break;
        }
        if (d_total == 0u) {
            snprintf(cpu_str, sizeof(cpu_str), "-");
        } else {
            for (uint32_t j = 0u; j < s_snap_cnt; j++) {
                if (strncmp(info[i].name, s_snap[j].name, PS_NAME_LEN) == 0) {
                    prev = s_snap[j].rt;
                    break;
                }
            }
            /* 同名任务重建后，累计计数可能小于上次快照。 */
            if (info[i].run_time_counter < prev) prev = 0u;
            uint64_t dt = info[i].run_time_counter - prev;
            uint32_t dp = cpu_permille(dt, d_total);

            if (dt > 0u && dp == 0u)
                snprintf(cpu_str, sizeof(cpu_str), "<0.1%%");
            else
                snprintf(cpu_str, sizeof(cpu_str), "%lu.%lu%%",
                         (unsigned long)(dp / 10u), (unsigned long)(dp % 10u));
        }
        if (info[i].stack_total_bytes) {
            snprintf(total_str, sizeof(total_str), "%lu", (unsigned long)info[i].stack_total_bytes);
            snprintf(free_str, sizeof(free_str), "%lu", (unsigned long)info[i].stack_free_bytes);
        } else {
            strcpy(total_str, "-");
            strcpy(free_str, "-");
        }
        shellPrint(shellGetCurrent(), "%-16.16s %-5s %3lu %9s %9s %9lu %7s\r\n",
                   info[i].name, ss, (unsigned long)info[i].priority,
                   total_str, free_str, (unsigned long)info[i].stack_min_bytes, cpu_str);
    }
    shellWriteString(shellGetCurrent(), "\r\n");

    s_snap_total = total;
    s_snap_cnt = actual > PS_SNAP_MAX ? PS_SNAP_MAX : actual;
    for (uint32_t i = 0u; i < s_snap_cnt; i++) {
        strncpy(s_snap[i].name, info[i].name, PS_NAME_LEN - 1);
        s_snap[i].name[PS_NAME_LEN - 1] = '\0';
        s_snap[i].rt = info[i].run_time_counter;
    }
    os_svc_free(info);
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 ps, cmd_ps, list all tasks);

/* ================================================================
 *  free —— 堆内存统计
 * ================================================================ */

static void cmd_free(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    os_heap_info_t info;
    os_svc_get_heap_info(&info);

    uint32_t used = (info.free <= info.total) ? (info.total - info.free) : 0u;
    double used_pct = info.total ? (double)used * 100.0 / info.total : 0.0;

    shellWriteString(shellGetCurrent(),
               "\r\n            total      used      free  min_free   largest  blocks  used%\r\n");
    /* 表头与数据分开输出，避免超过 shellPrint 的 128B 格式化缓冲。 */
    shellPrint(shellGetCurrent(),
               "heap:   %8.2fK %8.2fK %8.2fK %8.2fK %8.2fK %7lu %5.1f%%\r\n\r\n",
               (double)info.total / 1024.0, (double)used / 1024.0,
               (double)info.free / 1024.0, (double)info.min_free / 1024.0,
               (double)info.largest_free / 1024.0,
               (unsigned long)info.free_blocks, used_pct);
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 free, cmd_free, show heap memory info);

/* ================================================================
 *  uptime —— 系统运行时间
 * ================================================================ */

static void cmd_uptime(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint32_t ms      = os_svc_get_tick_ms();
    uint32_t seconds = ms / 1000u;
    uint32_t days    = seconds / 86400u;
    uint32_t hours   = (seconds % 86400u) / 3600u;
    uint32_t minutes = (seconds % 3600u) / 60u;
    uint32_t secs    = seconds % 60u;

    shellPrint(shellGetCurrent(),
               "uptime: %lu ms  (%lud %02lu:%02lu:%02lu)\r\n",
               (unsigned long)ms,
               (unsigned long)days,
               (unsigned long)hours,
               (unsigned long)minutes,
               (unsigned long)secs);
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 uptime, cmd_uptime, show system uptime);

/* ================================================================
 *  log_on / log_off —— 开关日志输出
 * ================================================================ */

static void cmd_log_off(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    log_svc_set_output_enabled(0);
    shellWriteString(shellGetCurrent(), "log output disabled\r\n");
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 log_off, cmd_log_off, disable log output);

static void cmd_log_on(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    log_svc_set_output_enabled(1);
    shellWriteString(shellGetCurrent(), "log output enabled\r\n");
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 log_on, cmd_log_on, enable log output);

/* ================================================================
 *  log_lvl —— 查看 / 设置日志过滤级别
 * ================================================================ */

/** @brief 日志级别名称（序号 = 级别值） */
static const char *const s_log_lvl_names[] = {
    "assert", "error", "warn", "info", "debug", "verbose",
};

/** @brief 级别映射提示行（查看输出与用法提示共用） */
static const char s_log_lvl_help[] =
    "0=assert  1=error  2=warn  3=info  4=debug  5=verbose";

static int cmd_log_lvl(int argc, char *argv[])
{
    uint8_t lv = LOG_LVL_VERBOSE;

    if (argc < 2) {
        (void)log_svc_get_level(&lv);
        if (lv > LOG_LVL_VERBOSE)
            lv = LOG_LVL_VERBOSE;
        shellPrint(shellGetCurrent(), "log level: %s (%u)\r\n%s\r\n",
                   s_log_lvl_names[lv], (unsigned)lv, s_log_lvl_help);
        return 0;
    }

    for (uint8_t i = 0; i <= LOG_LVL_VERBOSE; i++) {
        if (strcmp(argv[1], s_log_lvl_names[i]) == 0) {
            log_svc_set_level(i);
            shellPrint(shellGetCurrent(), "log level set: %s\r\n", s_log_lvl_names[i]);
            return 0;
        }
    }

    if (argv[1][0] >= '0' && argv[1][0] <= '5' && argv[1][1] == '\0') {
        log_svc_set_level((uint8_t)(argv[1][0] - '0'));
        shellPrint(shellGetCurrent(), "log level set: %s\r\n",
                   s_log_lvl_names[argv[1][0] - '0']);
        return 0;
    }

    shellPrint(shellGetCurrent(),
               "usage: log_lvl [assert|error|warn|info|debug|verbose|0-5]\r\n%s\r\n",
               s_log_lvl_help);
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN,
                 log_lvl, cmd_log_lvl, get/set log filter level);

/* ================================================================
 *  reboot —— 系统复位
 * ================================================================ */

static void cmd_reboot(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    shellWriteString(shellGetCurrent(), "rebooting...\r\n");
    extern void bsp_system_reset(void);
    bsp_system_reset();
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_FUNC) |
                 SHELL_CMD_DISABLE_RETURN,
                 reboot, cmd_reboot, reboot the system);
