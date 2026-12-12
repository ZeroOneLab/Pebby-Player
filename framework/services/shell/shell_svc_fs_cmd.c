/**
 * @file    shell_svc_fs_cmd.c
 * @brief   文件系统 Shell 命令（按 APP_FS_EN 自动裁剪）
 *
 * 命令：ls / cd / pwd / rm / touch（基于 fs_svc 服务）
 */

#include "shell.h"

#include <stdio.h>

#include "app_config.h"
#include "error_code.h"

#if APP_FS_EN

#include "fs_svc.h"

static char s_cwd[128];  /**< 工作目录缓冲区（ls/cd/pwd 共用） */

/* ================================================================
 *  ls —— 列出目录内容
 * ================================================================ */

static int cmd_ls(int argc, char *argv[])
{
    const char *path = (argc >= 2) ? argv[1] : ".";

    /* 保存当前 CWD，切换到目标目录，用完恢复 */
    fs_svc_getcwd(s_cwd, sizeof(s_cwd));

    int ret = fs_svc_chdir(path);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "ls: cannot access '%s' (err %d)\r\n",
                   path, ret);
        return -1;
    }

    ret = fs_svc_opendir(".");
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "ls: cannot open '%s' (err %d)\r\n",
                   path, ret);
        fs_svc_chdir(s_cwd);
        return -1;
    }

    uint16_t count = 0;
    char name[256];
    for (;;) {
        ret = fs_svc_readdir(name, sizeof(name));
        if (ret == ERR_EMPTY) break;
        if (ret != ERR_OK) {
            shellPrint(shellGetCurrent(), "ls: readdir error %d\r\n", ret);
            break;
        }

        int is_dir = fs_svc_is_dir(name);
        uint32_t fsize = 0;
        int size_rc = is_dir ? ERR_OK : fs_svc_stat(name, &fsize);

        /* 格式化大小：固定列宽（类型 + 数字 + 单位），文件名放最后无需对齐 */
        char size_str[12];
        if (size_rc == ERR_RANGE) {
            snprintf(size_str, sizeof(size_str), ">=4 GiB");
        } else if (fsize < 1024) {
            snprintf(size_str, sizeof(size_str), "%5lu B", (unsigned long)fsize);
        } else if (fsize < 1024 * 1024) {
            snprintf(size_str, sizeof(size_str), "%5lu KB", (unsigned long)(fsize / 1024));
        } else {
            snprintf(size_str, sizeof(size_str), "%5lu MB", (unsigned long)(fsize / (1024 * 1024)));
        }

        shellPrint(shellGetCurrent(), "  %c  %-7s %s\r\n",
                   is_dir ? 'd' : '-', size_str, name);
        count++;
    }
    fs_svc_closedir();

    /* 恢复原来的 CWD */
    fs_svc_chdir(s_cwd);

    shellPrint(shellGetCurrent(), "  --- %u entries ---\r\n", count);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 ls, cmd_ls, list directory);

/* ================================================================
 *  cd —— 切换当前工作目录
 * ================================================================ */

static int cmd_cd(int argc, char *argv[])
{
    if (argc < 2) {
        shellWriteString(shellGetCurrent(), "usage: cd <path>\r\n");
        return -1;
    }

    int ret = fs_svc_chdir(argv[1]);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "cd: '%s' failed (err %d)\r\n",
                   argv[1], ret);
        return -1;
    }

    /* 回显当前路径 */
    if (fs_svc_getcwd(s_cwd, sizeof(s_cwd)) == ERR_OK) {
        shellPrint(shellGetCurrent(), "%s\r\n", s_cwd);
    }
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 cd, cmd_cd, change directory);

/* ================================================================
 *  pwd —— 显示当前工作目录
 * ================================================================ */

static int cmd_pwd(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    int ret = fs_svc_getcwd(s_cwd, sizeof(s_cwd));
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "pwd: error %d\r\n", ret);
        return -1;
    }

    shellPrint(shellGetCurrent(), "%s\r\n", s_cwd);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 pwd, cmd_pwd, print working dir);

/* ================================================================
 *  rm —— 删除文件
 * ================================================================ */

static int cmd_rm(int argc, char *argv[])
{
    if (argc < 2) {
        shellWriteString(shellGetCurrent(), "usage: rm <file>\r\n");
        return -1;
    }

    int ret = fs_svc_delete(argv[1]);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "rm: '%s' failed (err %d)\r\n",
                   argv[1], ret);
        return -1;
    }

    shellPrint(shellGetCurrent(), "removed: %s\r\n", argv[1]);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 rm, cmd_rm, delete file);

/* ================================================================
 *  touch —— 创建空文件
 * ================================================================ */

static int cmd_touch(int argc, char *argv[])
{
    if (argc < 2) {
        shellWriteString(shellGetCurrent(), "usage: touch <file>\r\n");
        return -1;
    }

    uint8_t fd;
    int ret = fs_svc_open(argv[1], FS_MODE_CREATE | FS_MODE_WRITE, &fd);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "touch: '%s' failed (err %d)\r\n",
                   argv[1], ret);
        return -1;
    }
    fs_svc_close(fd);

    shellPrint(shellGetCurrent(), "created: %s\r\n", argv[1]);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 touch, cmd_touch, create empty file);

#endif /* APP_FS_EN */
