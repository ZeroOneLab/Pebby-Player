/**
 * @file    lcd_wegui_ext_fb.c
 * @brief   WeGui 文件浏览器扩展实现
 *
 * 原理：复用 WeGui mList 菜单框架，将文件夹/文件条目动态注入为菜单项。
 *       每次仅维护 FB_SLOT_COUNT 个菜单槽位，通过 top_index 滑动窗口模拟滚动。
 */

#include "lcd_wegui_ext_fb.h"

#include <string.h>

#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"

/* ================================================================
 *  菜单槽位数组 —— 供菜单定义 .subMenu 引用；关闭时为空槽位，入口勿进入
 * ================================================================ */

// menu_t fb_slots[FB_SLOT_COUNT];

#if WEGUI_FB_EN

#include "fs_svc.h"

/* ================================================================
 *  文件系统适配层 —— 移植到其他平台只需替换这组函数
 * ================================================================ */

static uint16_t fb_fs_get_count(const char *path) {
    int c = fs_svc_dir_count(path);
    return (c > 0) ? (uint16_t)c : 0;
}
static uint8_t fb_fs_get_name(const char *path, uint16_t idx, char *name) {
    return (fs_svc_dir_get_name(path, idx, name, 32) == ERR_OK) ? 0 : 1;
}
static uint8_t fb_fs_is_dir(const char *path) {
    /* fs_svc_is_dir 正常返回 1/0，参数非法或卷未就绪时返回负错误码；
     * 只有明确等于 1 才算目录，否则负错误码强转 uint8_t 会被误判成"是目录" */
    return (fs_svc_is_dir(path) == 1) ? 1u : 0u;
}
static uint8_t fb_fs_enter(char *path, uint16_t idx) {
    char name[32];
    if (fs_svc_dir_get_name(path, idx, name, sizeof(name)) != ERR_OK) return 1;
    return (fs_svc_path_join(path, FB_PATH_LEN, name) == ERR_OK) ? 0 : 1;
}
static uint8_t fb_fs_back(char *path) {
    return (fs_svc_path_parent(path) == ERR_OK) ? 0 : 1;
}

/* ================================================================
 *  静态变量
 * ================================================================ */

menu_t fb_slots[FB_SLOT_COUNT];                 /**< 菜单槽位数组（供菜单定义 .subMenu 引用） */
static char   s_name_buf[FB_SLOT_COUNT][32];    /**< 文件名显示缓冲区          */
static char   s_path[FB_PATH_LEN] = "0:";       /**< 当前浏览路径              */

static uint16_t s_file_total;                   /**< 当前目录文件总数          */
static uint16_t s_current_idx;                  /**< 当前选中文件下标（1=首个）*/
static uint16_t s_top_idx;                      /**< 窗口顶部文件下标          */
static uint8_t  s_depth;                        /**< 当前目录深度              */

static uint16_t s_hist_idx[FB_MAX_DEPTH];   /**< 每层离开时的选中下标      */
static uint16_t s_hist_top[FB_MAX_DEPTH];   /**< 每层离开时的顶部下标      */

static uint8_t          s_active;               /**< 文件浏览器是否激活中      */
static fb_callback_t    s_callback;             /**< 文件选中回调              */
static menu_t          *s_owner;                /**< 当前拥有者菜单            */

static uint8_t   s_suspended;             /**< 挂起标志：1=状态保留中，0=正常/已销毁 */

/* ================================================================
 *  内部函数
 * ================================================================ */

/* 刷新菜单槽位：根据 top_idx 重新填充 s_slots[] 的文件名和链表 */
static void refresh_slots(void)
{
    uint8_t valid;

    if (s_file_total == 0 || s_top_idx > s_file_total) {
        valid = 0;
    } else {
        uint16_t left = s_file_total - s_top_idx + 1;
        valid = (left > FB_SLOT_COUNT) ? FB_SLOT_COUNT : (uint8_t)left;
    }

    for (uint8_t i = 0; i < FB_SLOT_COUNT; i++) {
        if (s_top_idx + i <= s_file_total) {
            fb_fs_get_name(s_path, s_top_idx + i, s_name_buf[i]);
            /* 中英文都要填：默认语言是 zh_CN，只填 en_US 会让文件名整个显示不出来 */
            fb_slots[i].titel.str_zh_CN    = s_name_buf[i];
            fb_slots[i].titel.str_en_US    = s_name_buf[i];
            fb_slots[i].discribe.str_zh_CN = s_name_buf[i];
            fb_slots[i].discribe.str_en_US = s_name_buf[i];
        } else {
            fb_slots[i].titel.str_zh_CN    = "";
            fb_slots[i].titel.str_en_US    = "";
            fb_slots[i].discribe.str_zh_CN = "";
            fb_slots[i].discribe.str_en_US = "";
        }
        fb_slots[i].subMenu    = 0x00;
        fb_slots[i].fatherMenu = s_owner;
        fb_slots[i].nextMenu   = (i + 1 < valid) ? &fb_slots[i + 1] : 0x00;
    }

    /* 同步滚动条：告知 mList 真实条目数和虚拟偏移 */
    mList_par.ext_item_count = s_file_total;
    mList_par.ext_offset     = (int16_t)((s_top_idx - 1) * mList_par.list_y_scape);

    /* 这里强制重置定时器，实现滚动条重置。 */
    mList_par.scrool_timer = 0;
}

/* 同步菜单光标 */
static void sync_cursor(void)
{
    uint8_t cursor;

    if (s_current_idx >= s_top_idx && s_current_idx < s_top_idx + FB_SLOT_COUNT) {
        cursor = (uint8_t)(s_current_idx - s_top_idx + 1);
    } else if (s_current_idx == 0) {
        cursor = 0;
    } else {
        cursor = 1;
    }
    wegui_mlist_set_cursor_id(cursor);
}

/* 获取光标 ID */
static uint8_t get_cursor(void)
{
    extern uint8_t wegui_mlist_get_cursor_id(void);
    return wegui_mlist_get_cursor_id();
}

/* 光标下移 */
static void cursor_next(void)
{
    extern uint8_t wegui_mlist_cursor_Next(void);
    wegui_mlist_cursor_Next();
}

/* ================================================================
 *  公开 API
 * ================================================================ */

void fb_set_path(const char *path)
{
    if (path == NULL) return;

    strncpy(s_path, path, sizeof(s_path) - 1);
    s_path[sizeof(s_path) - 1] = '\0';
}

void fb_set_callback(fb_callback_t cb)
{
    s_callback = cb;
}

uint8_t fb_is_active(void)
{
    return s_active && s_owner && wegui.menu == s_owner;
}

void fb_begin(void)
{
    s_owner = wegui.menu;
    memset(s_hist_idx, 0, sizeof(s_hist_idx));
    memset(fb_slots, 0, sizeof(fb_slots));

    s_current_idx = 1;
    s_top_idx     = 1;
    s_file_total  = fb_fs_get_count(s_path);
    s_depth       = 0;

    refresh_slots();
    mList_par.ext_item_count = s_file_total;

    if (s_file_total > 0) {
        wegui_mlist_set_cursor_id(1);
    }
}

void fb_quit(void)
{
    s_active    = 0;
    s_depth     = 0;
    s_callback  = 0x00;
    s_owner     = 0x00;
    s_suspended = 0;
    mList_par.ext_item_count = 0;
    memset(s_hist_idx, 0, sizeof(s_hist_idx));
}

/* ================================================================
 *  状态挂起 / 恢复
 * ================================================================ */

/* 挂起：仅清除活跃标记，保留全部浏览状态 */
void fb_suspend(void)
{
    s_active    = 0;
    s_owner     = 0x00;
    s_suspended = 1;
}

/* 恢复：重新激活，刷新目录视图，跳过入场动画 */
void fb_resume(void)
{
    if (!s_suspended) return;

    s_owner     = wegui.menu;
    s_active    = 1;
    s_suspended = 0;

    /* 重新扫描目录（文件可能增减） */
    s_file_total = fb_fs_get_count(s_path);

    /* 边界修正：文件数减少时防止越界 */
    if (s_current_idx > s_file_total) s_current_idx = s_file_total;
    if (s_current_idx < 1 && s_file_total > 0) s_current_idx = 1;
    if (s_top_idx > s_file_total)
        s_top_idx = (s_file_total >= FB_SLOT_COUNT) ? s_file_total - FB_SLOT_COUNT + 1 : 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* 定位光标到指定目录下的文件（用于切歌跟随、外部跳转等场景） */
void fb_set_cursor(const char *dir, uint16_t file_idx)
{
    if (!dir) return;

    /* 目录变更则重新定位 */
    if (strcmp(s_path, dir) != 0) {
        strncpy(s_path, dir, sizeof(s_path) - 1);
        s_path[sizeof(s_path) - 1] = '\0';
        s_file_total = fb_fs_get_count(s_path);
        s_depth = 0;
        memset(s_hist_idx, 0, sizeof(s_hist_idx));
        memset(s_hist_top, 0, sizeof(s_hist_top));
    }

    /* 边界修正 */
    if (file_idx > s_file_total) file_idx = s_file_total;
    if (file_idx < 1 && s_file_total > 0) file_idx = 1;
    s_current_idx = file_idx;

    /* 调整窗口使光标可见 */
    if (s_current_idx < s_top_idx || s_top_idx == 0)
        s_top_idx = s_current_idx;
    if (s_current_idx >= s_top_idx + FB_SLOT_COUNT)
        s_top_idx = s_current_idx - FB_SLOT_COUNT + 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* ================================================================
 *  按键处理（1=上 2=返回 3=下 4=确认）
 * ================================================================ */

void fb_key_handler(uint8_t key)
{
    uint8_t cursor;

    /* 非文件浏览器菜单不响应 */
    if (!s_owner || wegui.menu != s_owner) return;

    /* 首次激活：进入浏览器的那次确认键被吞掉。
     * wegui_4key_port 在 mList 分支里执行完 wegui_mlist_Enter_cursor() 之后
     * 仍会无条件调用 fb_key_handler(4)，若不吞掉，同一次按键会立刻被当成
     * "确认"而直接进入第一项 */
    if (!s_active) {
        s_active = 1;
        return;
    }

    cursor = get_cursor();

    if (key == 1) { /* 上移 */
        if (s_current_idx <= 1) {
            s_current_idx = 0;
        } else {
            if (cursor == 0 && s_file_total > 0) cursor_next();
        }

        if (s_current_idx > 1) {
            s_current_idx--;
            if (s_current_idx < s_top_idx) {
                s_top_idx--;
                refresh_slots();
            }
        }
    } else if (key == 2) { /* 返回 */
        if (s_depth == 0) {
            wegui_mlist_Back_menu();
            return;
        }

        if (fb_fs_back(s_path) != 0) return;

        s_file_total   = fb_fs_get_count(s_path);
        s_depth--;
        s_current_idx  = s_hist_idx[s_depth];
        s_top_idx      = s_hist_top[s_depth];
        refresh_slots();
        sync_cursor();

        /* 重置 mList 动画变量 → 产生与 wegui_enter_menu 一致的扇出效果 */
        mList_par.list_animation_temp_y = 0;
        mList_par.list_y_offset_cur     = 0;
        mList_par.list_y_offset_target  = 0;
    } else if (key == 3) { /* 下移 */
        if (s_current_idx < s_file_total) {
            s_current_idx++;
            if (s_current_idx >= s_top_idx + FB_SLOT_COUNT) {
                s_top_idx++;
                refresh_slots();
            }
        }
    } else if (key == 4) { /* 确认 */
        /* 标题位 → 返回 */
        if (cursor == 0 && s_depth == 0) {
            wegui_mlist_Back_menu();
            return;
        }
        if (cursor == 0 && s_depth != 0) {
            wegui_mlist_set_cursor_id(1);
            return;
        }

        /* 拼接选中项到当前路径；失败说明路径过长，
         * 此时 fs_svc_path_join 不会改动原路径，直接返回以保持浏览状态不变 */
        if (fb_fs_enter(s_path, s_current_idx) != 0) return;

        uint8_t is_dir = fb_fs_is_dir(s_path);

        /* ── 普通文件：交给上层回调（打开/播放等）；未注册回调则说明暂不支持 ── */
        if (!is_dir) {
            if (s_callback) {
                s_callback(s_path);
            } else {
                wegui_push_message_tip(0, "暂不支持播放", 2000);
            }
            fb_fs_back(s_path);              /* 回到父目录 */
            s_file_total = fb_fs_get_count(s_path);
            return;
        }

        /* ── 是目录：先判层数上限与是否为空（层数只在"要进目录"时才拦，
         *    否则最深层里的普通文件将永远无法选中） ── */
        s_file_total = fb_fs_get_count(s_path);

        if (s_depth >= FB_MAX_DEPTH) {
            wegui_push_message_tip(0, "目录层数过深", 2000);
            fb_fs_back(s_path);
            s_file_total = fb_fs_get_count(s_path);
            return;
        }

        if (s_file_total == 0) {
            wegui_push_message_tip(0, "文件夹为空", 2000);
            fb_fs_back(s_path);
            s_file_total = fb_fs_get_count(s_path);
            return;
        }

        /* 进入子目录 */
        s_hist_idx[s_depth] = s_current_idx;
        s_hist_top[s_depth] = s_top_idx;
        s_depth++;
        s_current_idx = 1;
        s_top_idx     = 1;
        refresh_slots();

        wegui_mlist_set_cursor_id(1);

        /* 重置 mList 动画变量 → 产生与 wegui_enter_menu 一致的扇出效果 */
        mList_par.list_animation_temp_y = 0;
        mList_par.list_y_offset_cur     = 0;
        mList_par.list_y_offset_target  = 0;
    }
}

#else /* !WEGUI_FB_EN */

/* 关闭：接口全部为空实现；进入文件浏览器的入口应由上层按 WEGUI_FB_EN 拒绝进入 */

void fb_set_path(const char *path)
{
    (void)path;
}

void fb_set_callback(fb_callback_t cb)
{
    (void)cb;
}

void fb_begin(void)
{
}

void fb_quit(void)
{
}

void fb_key_handler(uint8_t key)
{
    (void)key;
}

uint8_t fb_is_active(void)
{
    return 0;
}

void fb_suspend(void)
{
}

void fb_resume(void)
{
}

void fb_set_cursor(const char *dir, uint16_t file_idx)
{
    (void)dir;
    (void)file_idx;
}

#endif /* WEGUI_FB_EN */
