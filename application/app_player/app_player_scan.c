/**
 * @file    app_player_scan.c
 * @brief   全卡播放的相邻查找和随机选曲
 *
 * 同一目录先播音乐文件，再按目录顺序深度优先进入子目录。
 * 仅由音频任务在解码器释放后串行调用。两种遍历均在输出路径上原地进退。
 */

#include "app_player_scan.h"

#include <string.h>

#include "app_media.h"
#include "error_code.h"
#include "fs_svc.h"

#if APP_PLAYER_EN

/* 一条最长路径的预算。紧密存放最多四条以 NUL 结尾的候选，不保留全卡索引。 */
#define SCAN_POOL_MAX 4u
static char s_pool[APP_PLAYER_SCAN_PATH_LEN];
static uint32_t s_pool_generation, s_pool_revision;
static uint8_t s_pool_count;

typedef struct {
    const app_player_scan_ops_t *ops;
    const char *current;
    uint32_t (*draw)(uint32_t);
    uint32_t count;
    uint16_t longest[SCAN_POOL_MAX];
    uint8_t capacity;
    uint8_t found_current;
} random_tree_t;

/* slot 也可以等于有效条数，此时返回现有数据的尾端。 */
static char *scan_pool_at(uint32_t slot)
{
    char *p = s_pool;
    for (uint32_t i = 0u; i < slot; i++) p += strlen(p) + 1u;
    return p;
}

/* 统计全卡最长的几条路径（含当前曲），选择任何组合都能放下的批量。
 * 容量只减不增，且与随机抽中了哪些文件无关，长文件名不会因此更难入选。 */
static void scan_budget(random_tree_t *scan, uint16_t bytes)
{
    uint32_t used = 0u;
    for (uint8_t i = 0u; i < scan->capacity; i++) {
        if (bytes > scan->longest[i]) {
            uint16_t next = scan->longest[i];
            scan->longest[i] = bytes;
            bytes = next;
        }
        used += scan->longest[i];
        if (used > sizeof(s_pool)) {
            scan->capacity = i;
            break;
        }
    }
}

static int scan_random_visit(const char *path, uint8_t directory, uint8_t attributes, void *user)
{
    random_tree_t *scan = user;
    const char *name = fs_svc_path_name(path);
    uint32_t bytes, kept, slot;
    char *dest, *tail, *end;

    if (scan->ops->aborted()) return ERR_AGAIN;
    if (directory)
        return app_media_directory(name, attributes, name == path + strlen(scan->ops->root) + 1u);
    if (!scan->ops->is_playable(name)) return 0;
    bytes = (uint32_t)strlen(path) + 1u;
    scan_budget(scan, (uint16_t)bytes);
    if (fs_svc_path_equal(path, scan->current)) {
        scan->found_current = 1u;
        return 0;
    }

    /* 有序蓄水池：未满时随机插入，满后等概率替换。每个前缀都是均匀样本，
     * 因而容量缩小时可直接舍去末尾。先算旧尾端，再移动后续的完整字符串。 */
    kept = scan->count < scan->capacity ? scan->count : scan->capacity;
    slot = scan->draw(++scan->count);
    if (slot >= scan->capacity) return 0;
    dest = scan_pool_at(slot);
    end = scan_pool_at(kept);
    tail = kept < scan->capacity ? dest : dest + strlen(dest) + 1u;
    if (end > tail) memmove(dest + bytes, tail, (size_t)(end - tail));
    memcpy(dest, path, bytes);
    return 0;
}

int app_player_scan_random(const app_player_scan_ops_t *ops, const char *current,
                           uint32_t revision, uint32_t (*draw)(uint32_t), char *path)
{
    random_tree_t scan = {0};
    uint32_t generation, size;
    int rc;

    if (!ops || !ops->root || !ops->is_playable || !ops->aborted ||
        !current || !draw || !path || path == current || strlen(ops->root) != 2u) return ERR_PARAM;
    if (ops->aborted()) return ERR_AGAIN;
    rc = fs_svc_get_generation(ops->root, &generation);
    if (rc != ERR_OK) return rc;
    if (s_pool_generation != generation || s_pool_revision != revision) s_pool_count = 0u;
    while (s_pool_count) {
        const char *next = scan_pool_at(--s_pool_count);
        if (ops->aborted()) return ERR_AGAIN;
        if (fs_svc_path_equal(current, next)) continue;
        rc = fs_svc_stat(next, &size);
        if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) continue;
        if (rc != ERR_OK) return rc;
        strcpy(path, next);
        return ERR_OK;
    }

    scan.ops = ops;
    scan.current = current;
    scan.draw = draw;
    scan.capacity = SCAN_POOL_MAX;
    strcpy(path, ops->root);
    rc = fs_svc_tree_walk(path, APP_PLAYER_SCAN_PATH_LEN, APP_PLAYER_SCAN_MAX_DEPTH, generation,
                          scan_random_visit, &scan);
    if (rc != ERR_OK) return rc;
    if (ops->aborted()) return ERR_AGAIN;
    if (!scan.count) {
        if (!scan.found_current) return ERR_EMPTY;
        strcpy(path, current);
        return ERR_OK;
    }
    s_pool_revision = revision;
    s_pool_generation = generation;
    s_pool_count = scan.count < scan.capacity ? (uint8_t)scan.count : scan.capacity;
    strcpy(path, scan_pool_at(--s_pool_count));
    return ERR_OK;
}

/* ================================================================
 *  相邻查找
 * ================================================================ */

typedef struct {
    const app_player_scan_ops_t *ops;
    const char *current;    /* 查找相邻文件时的起点，遇到后清空 */
    uint32_t *cursor;       /* 非空时查找子目录，指向当前层上次进入的子目录序号 */
    char *name;             /* 父路径结束符之后的可用空间 */
    uint32_t room;
    uint32_t found;
    uint8_t reverse;
    uint8_t root;
} scan_query_t;

static int scan_visit(const fs_dir_entry_t *entry, void *user)
{
    scan_query_t *q = user;
    if (q->ops->aborted()) return ERR_AGAIN;
    if (q->cursor) {
        uint32_t anchor = *q->cursor;
        if (q->reverse && anchor && entry->index >= anchor) return 1;
        if (!q->reverse && entry->index <= anchor) return 0;
        if (!entry->is_dir || !app_media_directory(entry->name, entry->attributes, q->root)) return 0;
    } else {
        if (entry->is_dir) return 0;
        if (q->current) {
            if (fs_svc_path_equal(entry->name, q->current)) {
                q->current = NULL;
                return q->reverse;
            }
            if (!q->reverse) return 0;
        }
        if (!q->ops->is_playable(entry->name)) return 0;
    }
    if (strlen(entry->name) >= q->room) return 0;
    strcpy(q->name, entry->name);
    q->found = entry->index;
    /* 正向取第一个命中，反向保留到起点之前的最后一个。 */
    return !q->reverse;
}

/* 遍历时目录路径仍以 NUL 结尾。仅在找到了目标并关闭目录后才补上分隔符，
 * 因此空目录、过长文件名和取消都不会破坏父路径。 */
static int scan_lookup(const app_player_scan_ops_t *ops, char *path, uint32_t size,
                       uint8_t reverse, const char *current, uint32_t *cursor)
{
    uint32_t len = (uint32_t)strlen(path);
    scan_query_t q = {0};
    int rc;

    if (ops->aborted()) return ERR_AGAIN;
    if (len + 1u >= size) return ERR_EMPTY;
    q.ops = ops;
    q.current = current;
    q.cursor = cursor;
    q.name = path + len + 1u;
    q.room = size - len - 1u;
    q.reverse = reverse;
    q.root = len == strlen(ops->root);
    rc = fs_svc_dir_walk(path, scan_visit, &q);
    if (ops->aborted()) return ERR_AGAIN;
    if (rc != ERR_OK) return rc;
    if (q.current) return ERR_NOT_FOUND;
    if (!q.found) return ERR_EMPTY;
    if (cursor) *cursor = q.found;
    path[len] = '/';
    return ERR_OK;
}

static uint8_t scan_skippable(int rc)
{
    return (uint8_t)(rc == ERR_EMPTY || rc == ERR_NOT_FOUND ||
                     rc == ERR_FS_NOENT || rc == ERR_PERM || rc == ERR_RANGE);
}

int app_player_scan_adjacent(const app_player_scan_ops_t *ops, const char *current,
                             int direction, uint8_t wrap, char *path, uint32_t size)
{
    enum { SCAN_ENTER, SCAN_CHILDREN, SCAN_ASCEND } phase;
    uint32_t cursor[APP_PLAYER_SCAN_MAX_DEPTH + 1u] = {0};
    uint8_t depth = 0u;
    uint8_t reverse = direction < 0;
    int rc;

    if (!ops || !ops->root || !ops->is_playable || !ops->aborted ||
        !current || !path || path == current || size < 2u || !direction) return ERR_PARAM;
    if (ops->aborted()) return ERR_AGAIN;
    if (strlen(ops->root) != 2u || strncmp(current, ops->root, 2u) || current[2] != '/') return ERR_PARAM;
    if (size > APP_PLAYER_SCAN_PATH_LEN) size = APP_PLAYER_SCAN_PATH_LEN;
    if (strlen(current) >= size) return ERR_RANGE;
    s_pool_count = 0u;
    strcpy(path, current);
    if (fs_svc_path_parent(path) != ERR_OK) return ERR_NOT_FOUND;
    for (const char *p = path; *p; p++)
        if (*p == '/' && ++depth > APP_PLAYER_SCAN_MAX_DEPTH) return ERR_RANGE;

    rc = scan_lookup(ops, path, size, reverse, fs_svc_path_name(current), NULL);
    if (rc != ERR_EMPTY) return rc;

    /* 当前层的文件已查完。正向接着查子目录，反向直接退到父目录。
     * 正向先查本层文件再下探，反向先下探最后的子目录再查本层文件。 */
    phase = reverse ? SCAN_ASCEND : SCAN_CHILDREN;
    for (;;) {
        if (phase == SCAN_ENTER && !reverse) {
            rc = scan_lookup(ops, path, size, 0u, NULL, NULL);
            if (rc == ERR_OK || !scan_skippable(rc)) return rc;
        }
        if (phase != SCAN_ASCEND) {
            if (depth < APP_PLAYER_SCAN_MAX_DEPTH) {
                rc = scan_lookup(ops, path, size, reverse, NULL, &cursor[depth]);
                if (rc == ERR_OK) {
                    cursor[++depth] = 0u;
                    phase = SCAN_ENTER;
                    continue;
                }
                if (!scan_skippable(rc)) return rc;
            }
            if (reverse) {
                rc = scan_lookup(ops, path, size, 1u, NULL, NULL);
                if (rc == ERR_OK || !scan_skippable(rc)) return rc;
            }
        }

        if (!depth) {
            if (!wrap) return ERR_EMPTY;
            wrap = 0u;
            cursor[0] = 0u;
            phase = SCAN_ENTER;
            continue;
        }

        /* 进入子目录时已记下序号。只有原始路径的祖先尚无记录，
         * 退回时用截断后仍保存在 NUL 后方的目录名反查一次。 */
        const char *child = fs_svc_path_name(path);
        if (fs_svc_path_parent(path) != ERR_OK) return ERR_NOT_FOUND;
        if (!cursor[--depth]) {
            int index = fs_svc_dir_get_index(path, child);
            if (index <= 0) return index == 0 ? ERR_NOT_FOUND : index;
            cursor[depth] = (uint32_t)index;
        }
        phase = SCAN_CHILDREN;
    }
}

#endif /* APP_PLAYER_EN */
