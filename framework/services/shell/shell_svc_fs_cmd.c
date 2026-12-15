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

/* Shell 串行执行命令，ls 的文件名与 cd/pwd 的工作目录复用同一缓冲区。 */
static char s_path[256];

/* ================================================================
 *  ls —— 列出目录内容
 * ================================================================ */

static int cmd_ls(int argc, char *argv[])
{
    Shell *shell = shellGetCurrent();
    const char *path = (argc >= 2) ? argv[1] : ".";
    uint32_t count = 0;
    fs_dir_info_t info;
    int ret = fs_svc_opendir(path);

    if (ret != ERR_OK) {
        shellWriteString(shell, "ls: cannot open '");
        shellWriteString(shell, path);
        shellPrint(shell, "' (err %d)\r\n", ret);
        return -1;
    }

    while ((ret = fs_svc_readdir_ex(s_path, sizeof(s_path), &info)) == ERR_OK) {
        uint32_t fsize = info.size;
        char size_str[12];
        if (info.size_overflow) {
            snprintf(size_str, sizeof(size_str), ">=4 GiB");
        } else if (fsize < 1024) {
            snprintf(size_str, sizeof(size_str), "%5lu B", (unsigned long)fsize);
        } else if (fsize < 1024 * 1024) {
            snprintf(size_str, sizeof(size_str), "%5lu KB", (unsigned long)(fsize / 1024));
        } else {
            snprintf(size_str, sizeof(size_str), "%5lu MB", (unsigned long)(fsize / (1024 * 1024)));
        }

        /* 文件名可超过 shellPrint 的格式化缓冲区，单独原样输出。 */
        shellPrint(shell, "  %c  %-7s ", info.is_dir ? 'd' : '-', size_str);
        shellWriteString(shell, s_path);
        shellWriteString(shell, "\r\n");
        count++;
    }
    int close_rc = fs_svc_closedir();
    if (ret != ERR_EMPTY) {
        shellPrint(shell, "ls: readdir error %d\r\n", ret);
        return -1;
    }
    if (close_rc != ERR_OK) {
        shellPrint(shell, "ls: closedir error %d\r\n", close_rc);
        return -1;
    }

    shellPrint(shell, "  --- %lu entries ---\r\n", (unsigned long)count);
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
    if (fs_svc_getcwd(s_path, sizeof(s_path)) == ERR_OK) {
        shellWriteString(shellGetCurrent(), s_path);
        shellWriteString(shellGetCurrent(), "\r\n");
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

    int ret = fs_svc_getcwd(s_path, sizeof(s_path));
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "pwd: error %d\r\n", ret);
        return -1;
    }

    shellWriteString(shellGetCurrent(), s_path);
    shellWriteString(shellGetCurrent(), "\r\n");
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
