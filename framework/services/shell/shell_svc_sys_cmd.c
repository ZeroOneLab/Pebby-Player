/**
 * @file    shell_svc_sys_cmd.c
 * @brief   系统通用 Shell 命令
 *
 * 提供任务 / 内存 / 运行时间 / 日志 / 复位等诊断命令：
 *   ps, free, uptime, reboot, log_on, log_off, log_lvl
 */

#include "shell.h"

#include "os_svc.h"
#include "log_svc.h"

#include "stdio.h"
#include "string.h"

/* ================================================================
 *  ps —— 任务列表
 * ================================================================ */

static void cmd_ps(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    /* ---- 差分快照（局部静态变量，跨 ps 调用保持） ----
     * 首次调用时快照全零，差分 = 累计值；后续调用 = 两次间的差值 */
    #define PS_SNAP_MAX  16          /**< 快照任务数上限 */
    #define PS_NAME_LEN  16          /**< 任务名缓冲长度 */

    typedef struct {
        char     name[PS_NAME_LEN];  /**< 任务名       */
        uint32_t rt;                 /**< 累计运行计数 */
    } ps_snap_t;

    static uint32_t  s_snap_cnt   = 0;
    static uint32_t  s_snap_total = 0;
    static ps_snap_t s_snap[PS_SNAP_MAX];

    /* ---- 获取当前任务列表 ---- */
    uint32_t task_count = os_svc_get_task_count();
    if (task_count == 0) {
        shellWriteString(shellGetCurrent(), "ps: no tasks\r\n");
        return;
    }

    os_task_info_t *info =
        (os_task_info_t *)os_svc_malloc(task_count * sizeof(os_task_info_t));
    if (!info) {
        shellPrint(shellGetCurrent(),
                   "ps: malloc %lu failed\r\n",
                   (unsigned long)(task_count * sizeof(os_task_info_t)));
        return;
    }

    uint32_t total = 0;
    uint32_t actual = os_svc_get_task_info_array(info, task_count, &total);

    /* 差分总量：首次调用 s_snap_total==0，d_total==total（=累计） */
    uint32_t d_total = total - s_snap_total;

    /* ---- 表头 ---- */
    shellWriteString(shellGetCurrent(),
        "task             state   prio    stack     cpu%\r\n"
        "---------------- -----  ----   -----   ------\r\n"
        "X=running  R=ready  B=blocked  S=suspended  D=deleted\r\n\r\n");

    for (uint32_t i = 0; i < actual; i++) {
        const char *ss;
        switch (info[i].state) {
        case OS_TASK_STATE_RUNNING:   ss = "X"; break;
        case OS_TASK_STATE_READY:     ss = "R"; break;
        case OS_TASK_STATE_BLOCKED:   ss = "B"; break;
        case OS_TASK_STATE_SUSPENDED: ss = "S"; break;
        case OS_TASK_STATE_DELETED:   ss = "D"; break;
        default:                      ss = "?"; break;
        }

        /* ---- CPU%（差分）：首次=累计，后续=两次 ps 间差值 ---- */
        char cpu_str[8];
        if (d_total == 0) {
            snprintf(cpu_str, sizeof(cpu_str), "-");
        } else {
            /* 在快照中按名称查找上次的运行时间 */
            uint32_t prev = 0;
            for (uint32_t j = 0; j < s_snap_cnt; j++) {
                if (strncmp(info[i].name, s_snap[j].name, PS_NAME_LEN) == 0) {
                    prev = s_snap[j].rt;
                    break;
                }
            }
            /* 未找到（新任务或首次调用）→ prev==0，差分=累计 */

            uint32_t dt = info[i].run_time_counter - prev;
            uint32_t dp = (uint32_t)(((uint64_t)dt * 1000u) / d_total);

            if (dt > 0 && dp == 0) {
                snprintf(cpu_str, sizeof(cpu_str), "<0.1%%");
            } else {
                if (dp > 1000u) dp = 1000u;
                snprintf(cpu_str, sizeof(cpu_str), "%lu.%lu%%",
                         (unsigned long)(dp / 10u), (unsigned long)(dp % 10u));
            }
        }

        shellPrint(shellGetCurrent(),
                   "%-16s %-5s  %4lu   %5lu   %6s\r\n",
                   info[i].name, ss,
                   (unsigned long)info[i].priority,
                   (unsigned long)info[i].stack_hwm,
                   cpu_str);
    }

    /* ---- 统计校核：输出各任务的原始计数 ----
     * total   = 全部任务累计运行计数；d_total = 两次 ps 间增量
     * sum_dt  = 各任务计数增量之和（正常应 ≈ d_total） ---- */
    {
        uint32_t sum_dt = 0;
        for (uint32_t i = 0; i < actual; i++) {
            uint32_t prev = 0;
            for (uint32_t j = 0; j < s_snap_cnt; j++) {
                if (strncmp(info[i].name, s_snap[j].name, PS_NAME_LEN) == 0) {
                    prev = s_snap[j].rt;
                    break;
                }
            }
            sum_dt += info[i].run_time_counter - prev;
        }
        shellPrint(shellGetCurrent(),
                   "diag: total=%lu snap=%lu d_total=%lu sum_dt=%lu actual=%lu/%lu\r\n",
                   (unsigned long)total, (unsigned long)s_snap_total,
                   (unsigned long)d_total, (unsigned long)sum_dt,
                   (unsigned long)actual, (unsigned long)task_count);
    }

    /* ---- 保存快照供下次差分 ---- */
    s_snap_total = total;
    s_snap_cnt   = (actual > PS_SNAP_MAX) ? PS_SNAP_MAX : actual;
    for (uint32_t i = 0; i < s_snap_cnt; i++) {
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

    /* used = 当前已用；used% = 瞬时占用率（非峰值，峰值看 min_free） */
    uint32_t used = (info.free <= info.total) ? (info.total - info.free) : 0u;
    double used_pct = (info.total > 0) ? ((double)used * 100.0 / (double)info.total) : 0.0;

    shellPrint(shellGetCurrent(),
               "            total     used     free  min_free  used%%\r\n"
               "heap:    %7.1fK %7.1fK %7.1fK  %7.1fK %5.1f%%\r\n",
               (double)info.total / 1024.0,
               (double)used / 1024.0,
               (double)info.free / 1024.0,
               (double)info.min_free / 1024.0,
               used_pct);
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
