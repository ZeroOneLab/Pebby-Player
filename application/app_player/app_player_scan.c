/**
 * @file    app_player_scan.c
 * @brief   递归播放范围下的上一首/下一首查找
 *
 * 遍历规则：同一目录先播可播放文件，再按目录顺序进入子目录，深度优先。
 * 不缓存歌单；每次只返回一条路径，由播放器立即启播。
 */

#include "app_player_scan.h"

#include <string.h>

#include "app_config.h"
#include "error_code.h"
#include "fs_svc.h"

#if APP_PLAYER_EN

/* 扫描只在音频任务的结束回调中串行执行，静态缓冲避免占用 3KB 任务栈。 */
static char s_dir[APP_PLAYER_SCAN_PATH_LEN];
static char s_parent[APP_PLAYER_SCAN_PATH_LEN];
static char s_child[APP_PLAYER_SCAN_PATH_LEN];
static char s_sub[APP_PLAYER_SCAN_PATH_LEN];
static char s_name[APP_PLAYER_SCAN_PATH_LEN];

/* ================================================================
 *  通用辅助
 * ================================================================ */

static int scan_copy(char *dst, const char *src, uint32_t size)
{
    uint32_t len;

    if (!dst || !src || !size) return ERR_PARAM;
    len = (uint32_t)strlen(src);
    if (len >= size) return ERR_RANGE;
    memcpy(dst, src, len + 1u);
    return ERR_OK;
}

static uint8_t scan_skippable(int rc)
{
    return (uint8_t)(rc == ERR_EMPTY || rc == ERR_NOT_FOUND ||
                     rc == ERR_FS_NOENT || rc == ERR_PERM || rc == ERR_RANGE);
}

/* 只跳过隐藏/系统目录；隐藏文件与当前文件夹范围保持一致。 */
static uint8_t scan_dir_hidden(const fs_dir_entry_t *entry)
{
    return (uint8_t)((entry->attributes &
                      (FS_DIR_ATTR_HIDDEN | FS_DIR_ATTR_SYSTEM)) != 0u);
}

/* 把目录路径写入输出缓冲并补斜杠；后续回调只在末尾追加文件名。 */
static int scan_prepare(const char *dir, char *out, uint32_t size, uint32_t *prefix)
{
    uint32_t len;

    if (!dir || !out || !size || !prefix) return ERR_PARAM;
    len = (uint32_t)strlen(dir);
    if (!len || len + 2u > size) return ERR_RANGE;
    memcpy(out, dir, len);
    if (dir[len - 1u] != '/') out[len++] = '/';
    out[len] = '\0';
    *prefix = len;
    return ERR_OK;
}

static int scan_walk(const app_player_scan_ops_t *ops, const char *path,
                     fs_dir_visit_fn_t visit, void *user_data)
{
    int rc;

    if (ops->aborted()) return ERR_AGAIN;
    rc = fs_svc_dir_walk(path, visit, user_data);
    if (ops->aborted()) return ERR_AGAIN;
    return rc;
}

/* ================================================================
 *  文件与子目录枚举
 * ================================================================ */

typedef struct {
    const app_player_scan_ops_t *ops;
    const char *current;
    char *out;
    uint32_t size;
    uint32_t prefix;
    uint8_t found_current;
    uint8_t found;
} scan_file_cb_t;

static int scan_next_file_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_file_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (strcmp(entry->name, scan->current) == 0) {
        scan->found_current = 1u;
        return 0;
    }
    if (entry->is_dir || !scan->ops->is_playable(entry->name)) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    if (scan->found_current) {
        strcpy(scan->out + scan->prefix, entry->name);
        scan->found = 1u;
        return 1;
    }
    return 0;
}

static int scan_first_file_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_file_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (entry->is_dir ||
        !scan->ops->is_playable(entry->name)) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    strcpy(scan->out + scan->prefix, entry->name);
    scan->found = 1u;
    return 1;
}

static int scan_last_file_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_file_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (entry->is_dir ||
        !scan->ops->is_playable(entry->name)) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    strcpy(scan->out + scan->prefix, entry->name);
    scan->found = 1u;
    return 0;
}

static int scan_prev_file_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_file_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (strcmp(entry->name, scan->current) == 0) {
        scan->found_current = 1u;
        return 1;
    }
    if (entry->is_dir ||
        !scan->ops->is_playable(entry->name)) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    strcpy(scan->out + scan->prefix, entry->name);
    scan->found = 1u;
    return 0;
}

static int scan_next_file(const app_player_scan_ops_t *ops, const char *dir,
                          const char *current, char *out, uint32_t size)
{
    scan_file_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.current = current;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    rc = scan_walk(ops, dir, scan_next_file_visit, &scan);
    if (rc != ERR_OK) return rc;
    if (!scan.found_current) return ERR_NOT_FOUND;
    return scan.found ? ERR_OK : ERR_EMPTY;
}

static int scan_first_file(const app_player_scan_ops_t *ops, const char *dir,
                           char *out, uint32_t size)
{
    scan_file_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    rc = scan_walk(ops, dir, scan_first_file_visit, &scan);
    if (rc != ERR_OK) return rc;
    return scan.found ? ERR_OK : ERR_EMPTY;
}

static int scan_last_file(const app_player_scan_ops_t *ops, const char *dir,
                          char *out, uint32_t size)
{
    scan_file_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    rc = scan_walk(ops, dir, scan_last_file_visit, &scan);
    if (rc != ERR_OK) return rc;
    return scan.found ? ERR_OK : ERR_EMPTY;
}

static int scan_prev_file(const app_player_scan_ops_t *ops, const char *dir,
                          const char *current, char *out, uint32_t size)
{
    scan_file_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.current = current;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    rc = scan_walk(ops, dir, scan_prev_file_visit, &scan);
    if (rc != ERR_OK) return rc;
    if (!scan.found_current) return ERR_NOT_FOUND;
    return scan.found ? ERR_OK : ERR_EMPTY;
}

typedef struct {
    const app_player_scan_ops_t *ops;
    char *out;
    uint32_t size;
    uint32_t prefix;
    uint32_t after;
    uint32_t before;
    uint32_t index;
    uint8_t found;
} scan_dir_cb_t;

static int scan_next_dir_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_dir_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (!entry->is_dir || scan_dir_hidden(entry)) return 0;
    if (entry->index <= scan->after) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    strcpy(scan->out + scan->prefix, entry->name);
    scan->index = entry->index;
    scan->found = 1u;
    return 1;
}

static int scan_prev_dir_visit(const fs_dir_entry_t *entry, void *user_data)
{
    scan_dir_cb_t *scan = user_data;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (entry->index >= scan->before) return 1;
    if (!entry->is_dir || scan_dir_hidden(entry)) return 0;
    if (scan->prefix + strlen(entry->name) >= scan->size) return 0;
    strcpy(scan->out + scan->prefix, entry->name);
    scan->index = entry->index;
    scan->found = 1u;
    return 0;
}

static int scan_next_dir(const app_player_scan_ops_t *ops, const char *dir,
                         uint32_t after, char *out, uint32_t size, uint32_t *index)
{
    scan_dir_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    scan.after = after;
    rc = scan_walk(ops, dir, scan_next_dir_visit, &scan);
    if (rc != ERR_OK) return rc;
    if (!scan.found) return ERR_EMPTY;
    *index = scan.index;
    return ERR_OK;
}

static int scan_prev_dir(const app_player_scan_ops_t *ops, const char *dir,
                         uint32_t before, char *out, uint32_t size, uint32_t *index)
{
    scan_dir_cb_t scan;
    uint32_t prefix;
    int rc;

    rc = scan_prepare(dir, out, size, &prefix);
    if (rc != ERR_OK) return rc;
    memset(&scan, 0, sizeof(scan));
    scan.ops = ops;
    scan.out = out;
    scan.size = size;
    scan.prefix = prefix;
    scan.before = before;
    rc = scan_walk(ops, dir, scan_prev_dir_visit, &scan);
    if (rc != ERR_OK) return rc;
    if (!scan.found) return ERR_EMPTY;
    *index = scan.index;
    return ERR_OK;
}

/* ================================================================
 *  子树查找
 * ================================================================ */

/* 返回子树中第一个可播文件；目录内先文件，再按顺序下探子目录。 */
static int scan_first_in_subtree(const app_player_scan_ops_t *ops, const char *dir,
                                 char *out, uint32_t size)
{
    uint32_t next[APP_PLAYER_SCAN_MAX_DEPTH];
    uint8_t depth = 0u;
    int rc;

    if (scan_copy(s_sub, dir, sizeof(s_sub)) != ERR_OK) return ERR_RANGE;
    next[0] = 0u;
    for (;;) {
        rc = scan_first_file(ops, s_sub, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (!scan_skippable(rc)) return rc;

        for (;;) {
            uint32_t index;

            rc = scan_next_dir(ops, s_sub, next[depth], s_child, size, &index);
            if (rc == ERR_AGAIN) return rc;
            if (rc == ERR_OK) {
                next[depth] = index;
                if (depth + 1u >= APP_PLAYER_SCAN_MAX_DEPTH ||
                    scan_copy(s_sub, s_child, sizeof(s_sub)) != ERR_OK) {
                    continue;
                }
                depth++;
                next[depth] = 0u;
                break;
            }
            if (!scan_skippable(rc)) return rc;
            if (depth == 0u) return ERR_EMPTY;
            if (fs_svc_path_parent(s_sub) != ERR_OK) return ERR_EMPTY;
            depth--;
            break;
        }
    }
}

/* 返回子树中最后一个可播文件；用于上一曲跨目录回退。 */
static int scan_last_in_subtree(const app_player_scan_ops_t *ops, const char *dir,
                                char *out, uint32_t size)
{
    uint32_t next[APP_PLAYER_SCAN_MAX_DEPTH];
    uint8_t files_done[APP_PLAYER_SCAN_MAX_DEPTH];
    uint8_t depth = 0u;
    uint8_t found = 0u;
    int rc;

    if (scan_copy(s_sub, dir, sizeof(s_sub)) != ERR_OK) return ERR_RANGE;
    next[0] = 0u;
    files_done[0] = 0u;
    for (;;) {
        if (!files_done[depth]) {
            rc = scan_last_file(ops, s_sub, out, size);
            if (rc == ERR_OK) found = 1u;
            else if (rc == ERR_AGAIN) return rc;
            else if (!scan_skippable(rc)) return rc;
            files_done[depth] = 1u;
        }

        for (;;) {
            uint32_t index;

            rc = scan_next_dir(ops, s_sub, next[depth], s_child, size, &index);
            if (rc == ERR_AGAIN) return rc;
            if (rc == ERR_OK) {
                next[depth] = index;
                if (depth + 1u >= APP_PLAYER_SCAN_MAX_DEPTH ||
                    scan_copy(s_sub, s_child, sizeof(s_sub)) != ERR_OK) {
                    continue;
                }
                depth++;
                next[depth] = 0u;
                files_done[depth] = 0u;
                break;
            }
            if (!scan_skippable(rc)) return rc;
            if (depth == 0u) return found ? ERR_OK : ERR_EMPTY;
            if (fs_svc_path_parent(s_sub) != ERR_OK) return found ? ERR_OK : ERR_EMPTY;
            depth--;
            break;
        }
    }
}

/* 在 parent 中找 current 之后第一个有内容的兄弟目录。 */
static int scan_next_sibling_subtree(const app_player_scan_ops_t *ops,
                                     const char *parent, const char *current,
                                     char *out, uint32_t size)
{
    uint32_t after;
    int index;
    int rc;

    index = fs_svc_dir_get_index(parent, current);
    if (index == 0) return ERR_NOT_FOUND;
    if (index < 0) return index;
    after = (uint32_t)index;
    for (;;) {
        uint32_t child_index;

        rc = scan_next_dir(ops, parent, after, s_child, size, &child_index);
        if (rc == ERR_AGAIN) return rc;
        if (rc != ERR_OK) return scan_skippable(rc) ? ERR_EMPTY : rc;
        after = child_index;

        rc = scan_first_in_subtree(ops, s_child, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (!scan_skippable(rc)) return rc;
    }
}

/* 在 parent 中找 current 之前第一个有内容的兄弟目录。 */
static int scan_prev_sibling_subtree(const app_player_scan_ops_t *ops,
                                     const char *parent, const char *current,
                                     char *out, uint32_t size)
{
    uint32_t before;
    int index;
    int rc;

    index = fs_svc_dir_get_index(parent, current);
    if (index == 0) return ERR_NOT_FOUND;
    if (index < 0) return index;
    before = (uint32_t)index;
    for (;;) {
        uint32_t child_index;

        rc = scan_prev_dir(ops, parent, before, s_child, size, &child_index);
        if (rc == ERR_AGAIN) return rc;
        if (rc != ERR_OK) return scan_skippable(rc) ? ERR_EMPTY : rc;
        before = child_index;

        rc = scan_last_in_subtree(ops, s_child, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (!scan_skippable(rc)) return rc;
    }
}

/* ================================================================
 *  向前 / 向后
 * ================================================================ */

static int scan_next_adjacent(const app_player_scan_ops_t *ops, const char *current,
                              uint8_t wrap, char *out, uint32_t size)
{
    const char *name;
    uint32_t after = 0u;
    int rc;

    if (scan_copy(s_dir, current, sizeof(s_dir)) != ERR_OK) return ERR_RANGE;
    name = fs_svc_path_name(s_dir);
    if (scan_copy(s_name, name, sizeof(s_name)) != ERR_OK) return ERR_RANGE;
    if (fs_svc_path_parent(s_dir) != ERR_OK) return ERR_NOT_FOUND;

    rc = scan_next_file(ops, s_dir, s_name, out, size);
    if (rc != ERR_EMPTY) return rc;

    for (;;) {
        uint32_t index;

        rc = scan_next_dir(ops, s_dir, after, s_child, size, &index);
        if (rc == ERR_AGAIN) return rc;
        if (rc != ERR_OK) {
            if (!scan_skippable(rc)) return rc;
            break;
        }
        after = index;

        rc = scan_first_in_subtree(ops, s_child, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (!scan_skippable(rc)) return rc;
    }

    while (strcmp(s_dir, ops->root) != 0) {
        if (scan_copy(s_parent, s_dir, sizeof(s_parent)) != ERR_OK) return ERR_RANGE;
        name = fs_svc_path_name(s_parent);
        if (scan_copy(s_name, name, sizeof(s_name)) != ERR_OK) return ERR_RANGE;
        if (fs_svc_path_parent(s_parent) != ERR_OK) break;

        rc = scan_next_sibling_subtree(ops, s_parent, s_name, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (rc == ERR_NOT_FOUND) return rc;
        if (!scan_skippable(rc)) return rc;
        if (scan_copy(s_dir, s_parent, sizeof(s_dir)) != ERR_OK) return ERR_RANGE;
    }

    if (!wrap) return ERR_EMPTY;
    return scan_first_in_subtree(ops, ops->root, out, size);
}

static int scan_prev_adjacent(const app_player_scan_ops_t *ops, const char *current,
                              uint8_t wrap, char *out, uint32_t size)
{
    const char *name;
    int rc;

    if (scan_copy(s_dir, current, sizeof(s_dir)) != ERR_OK) return ERR_RANGE;
    name = fs_svc_path_name(s_dir);
    if (scan_copy(s_name, name, sizeof(s_name)) != ERR_OK) return ERR_RANGE;
    if (fs_svc_path_parent(s_dir) != ERR_OK) return ERR_NOT_FOUND;

    rc = scan_prev_file(ops, s_dir, s_name, out, size);
    if (rc != ERR_EMPTY) return rc;

    while (strcmp(s_dir, ops->root) != 0) {
        if (scan_copy(s_parent, s_dir, sizeof(s_parent)) != ERR_OK) return ERR_RANGE;
        name = fs_svc_path_name(s_parent);
        if (scan_copy(s_name, name, sizeof(s_name)) != ERR_OK) return ERR_RANGE;
        if (fs_svc_path_parent(s_parent) != ERR_OK) break;

        rc = scan_prev_sibling_subtree(ops, s_parent, s_name, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (rc == ERR_NOT_FOUND) return rc;
        if (!scan_skippable(rc)) return rc;

        rc = scan_last_file(ops, s_parent, out, size);
        if (rc == ERR_OK) return ERR_OK;
        if (rc == ERR_AGAIN) return rc;
        if (!scan_skippable(rc)) return rc;
        if (scan_copy(s_dir, s_parent, sizeof(s_dir)) != ERR_OK) return ERR_RANGE;
    }

    if (!wrap) return ERR_EMPTY;
    return scan_last_in_subtree(ops, ops->root, out, size);
}

int app_player_scan_adjacent(const app_player_scan_ops_t *ops, const char *current,
                             int direction, uint8_t wrap, char *path, uint32_t size)
{
    if (!ops || !ops->root || !ops->is_playable || !ops->aborted ||
        !current || !path || size < 2u) return ERR_PARAM;
    if (!direction) return ERR_PARAM;
    if (ops->aborted()) return ERR_AGAIN;
    if (strncmp(current, ops->root, strlen(ops->root)) != 0) return ERR_PARAM;

    return direction > 0 ? scan_next_adjacent(ops, current, wrap, path, size) :
                           scan_prev_adjacent(ops, current, wrap, path, size);
}

#endif /* APP_PLAYER_EN */
