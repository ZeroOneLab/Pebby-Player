#include "app_ui_menu.h"

#include "app_ui.h"
#include "app_ui_clock.h"
#include "app_ui_screen.h"
#include "app_ui_snake.h"
#include "app_ui_tetris.h"
#include "app_ui_sokoban.h"
#include "app_ui_2048.h"
#include "app_ui_breakout.h"
#include "app_ui_ebook.h"
#include "app_ui_storage.h"
#include "app_ui_system.h"
#include "app_config.h"
#if APP_PLAYER_EN
#include "app_settings_player.h"
#include "app_ui_player.h"
#endif
#if APP_PLAYER_EN || APP_USB_AUDIO_EN
#include "audio_svc.h"
#endif

/* 主菜单 */

#define HELP_PAGE_CALLBACKS { .begin_fun = app_ui_help_begin, .refresh_fun = app_ui_help_refresh }

#if APP_PLAYER_EN || APP_USB_AUDIO_EN
#define EQ_HZ_TEXT_IMPL(hz) #hz " Hz"
#define EQ_HZ_TEXT(hz) EQ_HZ_TEXT_IMPL(hz)
#define EQ_BAND_SLIDER(next, band, hz, zh, en) { \
    .nextMenu = (next), \
    .titel = { .str_zh_CN = (zh), .str_en_US = (en) }, \
    .discribe = { .str_zh_CN = zh " " EQ_HZ_TEXT(hz), .str_en_US = en " " EQ_HZ_TEXT(hz) }, \
    .menuType = wSlider, \
    .menuPar.wSliderTip_Par = { \
        .min = AUDIO_EQ_MIN_DB, .max = AUDIO_EQ_MAX_DB, .step = 1, \
        .pvalue = &g_app_ui_audio_eq[(band)], \
        .Change_Value_func = app_ui_audio_eq_edit, \
        .tip_string = { .str_zh_CN = zh " (dB)", .str_en_US = en " (dB)" }, \
    }, \
}

static menu_t s_play_sound_swap = {
    .titel = { .str_zh_CN = "声道互换", .str_en_US = "Swap Channels" },
    .discribe = { .str_zh_CN = "6.声道互换", .str_en_US = "6.Swap Channels" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_ui_audio_swap,
        .Change_Value = app_ui_audio_swap_change,
    },
};

static menu_t s_play_sound_mono = {
    .nextMenu = &s_play_sound_swap,
    .titel = { .str_zh_CN = "单声道", .str_en_US = "Mono" },
    .discribe = { .str_zh_CN = "5.单声道", .str_en_US = "5.Mono" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_ui_audio_mono,
        .Change_Value = app_ui_audio_mono_change,
    },
};

/* 两个入口共用音量模式和 EQ 子页，父菜单在进入时绑定。 */
static struct menu_t s_play_sound_eq;
static menu_t s_eq_custom;

static char s_eq_compare_side[2] = "-";

static menu_t s_eq_help = {
    .fatherMenu = &s_eq_custom,
    .titel = { .str_zh_CN = "操作说明", .str_en_US = "Help" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Help" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

static menu_t s_eq_compare = {
    .nextMenu = &s_eq_help,
    .discribe = { .str_zh_CN = "对比上次", .str_en_US = "Compare Last" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_ui_audio_eq_compare,
        .Value_string = s_eq_compare_side,
    },
};

static menu_t s_eq_high = EQ_BAND_SLIDER(&s_eq_compare, AUDIO_EQ_TREBLE, AUDIO_EQ_TREBLE_HZ, "高音", "Treble");
static menu_t s_eq_mid = EQ_BAND_SLIDER(&s_eq_high, AUDIO_EQ_MID, AUDIO_EQ_MID_HZ, "中音", "Mid");
static menu_t s_eq_low = EQ_BAND_SLIDER(&s_eq_mid, AUDIO_EQ_BASS, AUDIO_EQ_BASS_HZ, "低音", "Bass");

static menu_t s_eq_custom = {
    .fatherMenu = &s_play_sound_eq,
    .subMenu = &s_eq_low,
    .titel = { .str_zh_CN = "自定义", .str_en_US = "Custom" },
    .discribe = { .str_zh_CN = "自定义", .str_en_US = "Custom" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_ui_audio_eq_begin },
};

static uint8_t s_eq_preset_enabled[APP_EQ_PRESET_COUNT];

static void eq_sync_presets(void)
{
    const app_eq_preset_t selected = app_settings_audio_eq_preset();

    for (unsigned i = APP_EQ_BASS_BOOST; i < APP_EQ_PRESET_COUNT; i++)
        s_eq_preset_enabled[i] = i == (unsigned)selected;
}

static void eq_begin(void)
{
    app_ui_audio_eq_end();
    eq_sync_presets();
}

#define EQ_PRESET_ITEM(name, next, preset, zh, en) \
    static void name##_toggle(void) \
    { \
        app_ui_audio_eq_toggle_preset(preset); \
        eq_sync_presets(); \
    } \
    static menu_t name = { \
        .nextMenu = (next), \
        .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .menuType = wCheckBox, \
        .menuPar.wCheckBox_Par = { .pstr = &s_eq_preset_enabled[(preset)], \
                                   .Change_Value = name##_toggle }, \
    }

EQ_PRESET_ITEM(s_eq_soft, &s_eq_custom, APP_EQ_SOFT_TREBLE, "柔和高音", "Soft Treble");
EQ_PRESET_ITEM(s_eq_vocals, &s_eq_soft, APP_EQ_VOCALS, "人声突出", "Vocals");
EQ_PRESET_ITEM(s_eq_extra, &s_eq_vocals, APP_EQ_BASS_EXTRA, "超重低音", "Extra Bass");
EQ_PRESET_ITEM(s_eq_boost, &s_eq_extra, APP_EQ_BASS_BOOST, "重低音", "Bass Boost");

#undef EQ_PRESET_ITEM

static struct menu_t s_play_sound_eq = {
    .subMenu = &s_eq_boost,
    .nextMenu = &s_play_sound_mono,
    .titel = { .str_zh_CN = "均衡器", .str_en_US = "Equalizer" },
    .discribe = { .str_zh_CN = "4.均衡器", .str_en_US = "4.Equalizer" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = eq_begin },
};

uint8_t app_ui_custom_eq_menu_contains(menu_t *menu)
{
    return menu && (menu == &s_eq_custom || menu->fatherMenu == &s_eq_custom);
}

void app_ui_eq_compare_side(char side)
{
    s_eq_compare_side[0] = side;
}

static menu_t s_play_sound_stereo = {
    .nextMenu = &s_play_sound_eq,
    .titel = { .str_zh_CN = "立体声增强", .str_en_US = "Stereo Boost" },
    .discribe = { .str_zh_CN = "3.立体声增强", .str_en_US = "3.Stereo Boost" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = 0,
        .max = AUDIO_DEV_STEREO_STRENGTH_MAX,
        .step = 1,
        .pvalue = &g_app_ui_audio_stereo,
        .Push_tip_func = app_ui_audio_stereo_sync,
        .End_tip_func = app_ui_audio_stereo_save,
        .tip_string = { .str_zh_CN = "0关闭 7最强", .str_en_US = "0=off 7=max" },
    },
};

static uint8_t s_volume_mode_checked[AUDIO_VOLUME_MODE_COUNT];

static void volume_mode_sync(void)
{
    const audio_volume_mode_t selected = audio_svc_get_volume_mode();
    for (unsigned i = 0u; i < AUDIO_VOLUME_MODE_COUNT; i++)
        s_volume_mode_checked[i] = i == (unsigned)selected;
}

/* 复用复选框绘制单选项，重复点击或保存失败时恢复原选中项。 */
#define VOLUME_MODE_ITEM(name, next, mode, zh, en) \
    static void name##_select(void) \
    { \
        app_ui_audio_select_volume_mode(mode); \
        volume_mode_sync(); \
    } \
    static menu_t name = { \
        .nextMenu = (next), \
        .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .menuType = wCheckBox, \
        .menuPar.wCheckBox_Par = { .pstr = &s_volume_mode_checked[(mode)], \
                                   .Change_Value = name##_select }, \
    }

VOLUME_MODE_ITEM(s_vol_hybrid, NULL, AUDIO_VOLUME_HYBRID, "混合调节", "Hybrid");
VOLUME_MODE_ITEM(s_vol_digital, &s_vol_hybrid, AUDIO_VOLUME_DIGITAL, "数字调节", "Digital");
VOLUME_MODE_ITEM(s_vol_analog, &s_vol_digital, AUDIO_VOLUME_ANALOG, "模拟调节", "Analog");

#undef VOLUME_MODE_ITEM

static struct menu_t s_play_sound_mode = {
    .subMenu = &s_vol_analog,
    .nextMenu = &s_play_sound_stereo,
    .titel = { .str_zh_CN = "音量模式", .str_en_US = "Volume Mode" },
    .discribe = { .str_zh_CN = "2.音量模式", .str_en_US = "2.Volume Mode" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = volume_mode_sync },
};

static menu_t s_play_sound_volume = {
    .nextMenu = &s_play_sound_mode,
    .titel = { .str_zh_CN = "设备音量", .str_en_US = "Volume" },
    .discribe = { .str_zh_CN = "1.设备音量", .str_en_US = "1.Volume" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = 0,
        .max = AUDIO_DEV_VOLUME_MAX,
        .step = 1,
        .pvalue = &g_app_ui_audio_volume,
        .Push_tip_func = app_ui_audio_volume_sync,
        .Change_Value_func = app_ui_audio_volume_change,
        .End_tip_func = app_ui_audio_volume_save,
        .tip_string = { .str_zh_CN = "0静音", .str_en_US = "0=mute" },
    },
};

/* 子页返回本次打开的入口。 */
static void play_sound_begin(void)
{
    s_play_sound_mode.fatherMenu = wegui.menu;
    s_play_sound_eq.fatherMenu = wegui.menu;
    app_ui_audio_stereo_sync();
}

#undef EQ_BAND_SLIDER
#undef EQ_HZ_TEXT
#undef EQ_HZ_TEXT_IMPL

#endif

menu_t m_main = {
    .subMenu = &m_clock,
    .titel =
        {
            .str_zh_CN = "主菜单",
            .str_en_US = "Main Menu",
        },
    .discribe =
        {
            .str_zh_CN = "",
            .str_en_US = "",
        },
    .menuType = mList,
    .menuPar.mList_Par = { .back_fun = app_clock_main_back },
};

menu_t m_ebook = {
    .fatherMenu = &m_main,
    .subMenu = &m_ebook_browse,
    .nextMenu = &m_storage,
    .titel = { .str_zh_CN = "电子书", .str_en_US = "E-books" },
    .discribe = {
#if APP_PLAYER_EN
        .str_zh_CN = "4.电子书", .str_en_US = "4.E-books",
#else
        .str_zh_CN = "3.电子书", .str_en_US = "3.E-books",
#endif
    },
    .menuType = mList,
};

/* 电子书浏览与音乐浏览互斥复用四个文件槽位。 */
menu_t m_ebook_browse = {
    .fatherMenu = &m_ebook,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_ebook_recent,
    .titel = { .str_zh_CN = "浏览书籍", .str_en_US = "Browse Books" },
    .discribe = { .str_zh_CN = "1.浏览书籍", .str_en_US = "1.Browse Books" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_browser_begin,
        .loop_fun = app_ebook_ui_browser_loop,
        .quit_fun = app_ebook_ui_browser_quit,
    },
};

menu_t m_ebook_recent = {
    .fatherMenu = &m_ebook,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_ebook_controls,
    .titel = { .str_zh_CN = "最近阅读", .str_en_US = "Recent Books" },
    .discribe = { .str_zh_CN = "2.最近阅读", .str_en_US = "2.Recent Books" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_browser_begin,
        .loop_fun = app_ebook_ui_browser_loop,
        .quit_fun = app_ebook_ui_browser_quit,
    },
};

menu_t m_ebook_controls = {
    .fatherMenu = &m_ebook,
    .nextMenu = &m_ebook_format,
    .titel = { .str_zh_CN = "阅读操作", .str_en_US = "Reading" },
    .discribe = { .str_zh_CN = "3.操作说明", .str_en_US = "3.Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_ebook_format = {
    .fatherMenu = &m_ebook,
    .titel = { .str_zh_CN = "书籍格式", .str_en_US = "Formats" },
    .discribe = { .str_zh_CN = "4.格式说明", .str_en_US = "4.Format Guide" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

static menu_t s_ebook_continue, s_ebook_end, s_ebook_chapter_entry, s_ebook_percent, s_ebook_encoding;
static menu_t s_ebook_auto, s_ebook_utf8, s_ebook_gbk, s_ebook_utf16_le, s_ebook_utf16_be;

/* 父菜单由选书来源决定，可以是浏览书籍或最近阅读。 */
struct menu_t m_ebook_book = {
    .subMenu = &s_ebook_continue,
    .titel = { .str_zh_CN = "书籍", .str_en_US = "Book" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_book_begin,
        .loop_fun = app_ebook_ui_book_loop,
        .quit_fun = app_ebook_ui_book_quit,
    },
};

static menu_t s_ebook_continue = {
    .fatherMenu = &m_ebook_book,
    .nextMenu = &s_ebook_end,
    .discribe = { .str_zh_CN = "继续阅读", .str_en_US = "Continue Reading" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ebook_ui_continue },
};

static menu_t s_ebook_end = {
    .fatherMenu = &m_ebook_book,
    .nextMenu = &s_ebook_chapter_entry,
    .discribe = { .str_zh_CN = "结束阅读", .str_en_US = "End Reading" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ebook_ui_end },
};

static menu_t s_ebook_chapter_entry = {
    .fatherMenu = &m_ebook_book,
    .nextMenu = &s_ebook_percent,
    .discribe = { .str_zh_CN = "章节目录", .str_en_US = "Chapters" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ebook_ui_show_chapters },
};

menu_t m_ebook_chapters = {
    .fatherMenu = &m_ebook_book,
    .subMenu = APP_STORAGE_FB_ROOT,
    .titel = { .str_zh_CN = "章节目录", .str_en_US = "Chapters" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_chapters_begin,
        .loop_fun = app_ebook_ui_book_loop,
        .quit_fun = fb_text_list_end,
    },
};

static menu_t s_ebook_percent = {
    .fatherMenu = &m_ebook_book,
    .nextMenu = &s_ebook_encoding,
    .discribe = { .str_zh_CN = "百分比跳转", .str_en_US = "Go to Percent" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .Push_tip_func = app_ebook_ui_percent_begin,
        .End_tip_func = app_ebook_ui_percent_confirm,
        .pvalue = &g_app_ebook_percent,
        .tip_string = { .str_zh_CN = "跳转%", .str_en_US = "Jump %" },
        .min = 0,
        .max = 100,
        .step = 1,
    },
};

static menu_t s_ebook_encoding = {
    .fatherMenu = &m_ebook_book,
    .subMenu = &s_ebook_auto,
    .titel = { .str_zh_CN = "文本编码", .str_en_US = "Encoding" },
    .discribe = { .str_zh_CN = "文本编码", .str_en_US = "Encoding" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_encoding_begin,
        .loop_fun = app_ebook_ui_book_loop,
    },
};

static menu_t s_ebook_auto = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf8,
    .discribe = { .str_zh_CN = "自动", .str_en_US = "Auto" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { &g_app_ebook_encoding_selected[BOOK_AUTO], app_ebook_ui_encoding_apply },
};

static menu_t s_ebook_utf8 = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_gbk,
    .discribe = { .str_zh_CN = "UTF-8", .str_en_US = "UTF-8" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { &g_app_ebook_encoding_selected[BOOK_UTF8], app_ebook_ui_encoding_apply },
};

static menu_t s_ebook_gbk = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf16_le,
    .discribe = { .str_zh_CN = "GBK / GB2312", .str_en_US = "GBK / GB2312" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { &g_app_ebook_encoding_selected[BOOK_GBK], app_ebook_ui_encoding_apply },
};

static menu_t s_ebook_utf16_le = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf16_be,
    .discribe = { .str_zh_CN = "UTF-16 LE", .str_en_US = "UTF-16 LE" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { &g_app_ebook_encoding_selected[BOOK_UTF16_LE], app_ebook_ui_encoding_apply },
};

static menu_t s_ebook_utf16_be = {
    .fatherMenu = &s_ebook_encoding,
    .discribe = { .str_zh_CN = "UTF-16 BE", .str_en_US = "UTF-16 BE" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { &g_app_ebook_encoding_selected[BOOK_UTF16_BE], app_ebook_ui_encoding_apply },
};

menu_t m_ebook_read = {
    .fatherMenu = &m_ebook_book,
    .titel = { .str_zh_CN = "电子书", .str_en_US = "E-books" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .loop_fun = app_ebook_ui_loop,
        .quit_fun = app_ebook_ui_quit,
        .refresh_fun = app_ebook_ui_refresh,
    },
};

menu_t m_games = {
    .fatherMenu = &m_main,
    .subMenu = &m_game_snake,
    .nextMenu = &m_ebook,
    .titel = { .str_zh_CN = "游戏", .str_en_US = "Games" },
    .discribe = {
#if APP_PLAYER_EN
        .str_zh_CN = "3.游戏", .str_en_US = "3.Games",
#else
        .str_zh_CN = "2.游戏", .str_en_US = "2.Games",
#endif
    },
    .menuType = mList,
};

/* 消息控件在清除菜单内执行，当前菜单决定清除哪一款游戏的记录。 */
static menu_t s_game_clear_confirm = {
    .discribe = { .str_zh_CN = "1.确认清除", .str_en_US = "1.Confirm Clear" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ui_game_clear_records },
};

#define GAME_HELP_ENTRY(name, parent, next, zh, en) \
    static menu_t name = { \
        .fatherMenu = &(parent), .nextMenu = (next), \
        .titel = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .discribe = { .str_zh_CN = "2.游戏说明", .str_en_US = "2.How to Play" }, \
        .menuType = mPorgram, .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS, \
    }

GAME_HELP_ENTRY(s_snake_help, m_game_snake, &m_game_snake_scores, "贪吃蛇", "Snake");
GAME_HELP_ENTRY(s_tetris_help, m_game_tetris, &m_game_tetris_scores, "方块", "Tetris");
GAME_HELP_ENTRY(s_sokoban_help, m_game_sokoban, &m_game_sokoban_scores, "推箱子", "Sokoban");
GAME_HELP_ENTRY(s_2048_help, m_game_2048, &m_game_2048_scores, "2048", "2048");
GAME_HELP_ENTRY(s_breakout_help, m_game_breakout, &m_game_breakout_scores, "打砖块", "Breakout");
#undef GAME_HELP_ENTRY

menu_t m_game_snake = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_snake_play,
    .nextMenu = &m_game_tetris,
    .titel = { .str_zh_CN = "贪吃蛇", .str_en_US = "Snake" },
    .discribe = { .str_zh_CN = "1.贪吃蛇", .str_en_US = "1.Snake" },
    .menuType = mList,
};

menu_t m_game_snake_play = {
    .fatherMenu = &m_game_snake,
    .nextMenu = &s_snake_help,
    .titel = { .str_zh_CN = "贪吃蛇", .str_en_US = "Snake" },
    .discribe = { .str_zh_CN = "1.开始游戏", .str_en_US = "1.Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_snake_ui_begin,
        .loop_fun = app_snake_ui_loop,
        .quit_fun = app_snake_ui_quit,
        .refresh_fun = app_snake_ui_refresh,
    },
};

menu_t m_game_snake_scores = {
    .fatherMenu = &m_game_snake,
    .nextMenu = &m_game_snake_clear,
    .titel = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .discribe = { .str_zh_CN = "3.历史榜单", .str_en_US = "3.Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_snake_clear = {
    .fatherMenu = &m_game_snake,
    .subMenu = &s_game_clear_confirm,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear Scores?" },
    .discribe = { .str_zh_CN = "4.清除记录", .str_en_US = "4.Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_tetris = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_tetris_play,
    .nextMenu = &m_game_sokoban,
    .titel = { .str_zh_CN = "俄罗斯方块", .str_en_US = "Tetris" },
    .discribe = { .str_zh_CN = "2.俄罗斯方块", .str_en_US = "2.Tetris" },
    .menuType = mList,
};

menu_t m_game_tetris_play = {
    .fatherMenu = &m_game_tetris,
    .nextMenu = &s_tetris_help,
    .titel = { .str_zh_CN = "俄罗斯方块", .str_en_US = "Tetris" },
    .discribe = { .str_zh_CN = "1.开始游戏", .str_en_US = "1.Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_tetris_ui_begin,
        .loop_fun = app_tetris_ui_loop,
        .quit_fun = app_tetris_ui_quit,
        .refresh_fun = app_tetris_ui_refresh,
    },
};

menu_t m_game_tetris_scores = {
    .fatherMenu = &m_game_tetris,
    .nextMenu = &m_game_tetris_clear,
    .titel = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .discribe = { .str_zh_CN = "3.历史榜单", .str_en_US = "3.Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_tetris_clear = {
    .fatherMenu = &m_game_tetris,
    .subMenu = &s_game_clear_confirm,
    .nextMenu = &m_game_tetris_direction,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear Scores?" },
    .discribe = { .str_zh_CN = "4.清除记录", .str_en_US = "4.Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_tetris_direction = {
    .fatherMenu = &m_game_tetris,
    .subMenu = &m_game_tetris_left,
    .titel = { .str_zh_CN = "旋转方向", .str_en_US = "Orientation" },
    .discribe = { .str_zh_CN = "5.旋转方向", .str_en_US = "5.Orientation" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_tetris_ui_direction_begin },
};

menu_t m_game_tetris_left = {
    .fatherMenu = &m_game_tetris_direction,
    .nextMenu = &m_game_tetris_right,
    .titel = { .str_zh_CN = "屏幕在左", .str_en_US = "Screen left" },
    .discribe = { .str_zh_CN = "1.屏幕在左", .str_en_US = "1.Screen left" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_tetris_direction_selected[APP_TETRIS_SCREEN_LEFT],
        .Change_Value = app_tetris_ui_select_left,
    },
};

menu_t m_game_tetris_right = {
    .fatherMenu = &m_game_tetris_direction,
    .titel = { .str_zh_CN = "屏幕在右", .str_en_US = "Screen right" },
    .discribe = { .str_zh_CN = "2.屏幕在右", .str_en_US = "2.Screen right" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_tetris_direction_selected[APP_TETRIS_SCREEN_RIGHT],
        .Change_Value = app_tetris_ui_select_right,
    },
};

menu_t m_game_sokoban = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_sokoban_play,
    .nextMenu = &m_game_2048,
    .titel = { .str_zh_CN = "推箱子", .str_en_US = "Sokoban" },
    .discribe = { .str_zh_CN = "3.推箱子", .str_en_US = "3.Sokoban" },
    .menuType = mList,
};

menu_t m_game_sokoban_play = {
    .fatherMenu = &m_game_sokoban,
    .nextMenu = &s_sokoban_help,
    .titel = { .str_zh_CN = "推箱子", .str_en_US = "Sokoban" },
    .discribe = { .str_zh_CN = "1.开始游戏", .str_en_US = "1.Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_sokoban_ui_begin,
        .loop_fun = app_sokoban_ui_loop,
        .quit_fun = app_sokoban_ui_quit,
        .refresh_fun = app_sokoban_ui_refresh,
    },
};

menu_t m_game_sokoban_levels = {
    .fatherMenu = &m_game_sokoban,
    .titel = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
    .discribe = { .str_zh_CN = "5.选择关卡", .str_en_US = "5.Select level" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_sokoban_ui_levels_begin,
        .loop_fun = app_sokoban_ui_loop,
        .quit_fun = app_sokoban_ui_quit,
        .refresh_fun = app_sokoban_ui_refresh,
    },
};

menu_t m_game_sokoban_scores = {
    .fatherMenu = &m_game_sokoban,
    .nextMenu = &m_game_sokoban_clear,
    .titel = { .str_zh_CN = "历史榜单", .str_en_US = "Best Moves" },
    .discribe = { .str_zh_CN = "3.历史榜单", .str_en_US = "3.Best Moves" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_sokoban_clear = {
    .fatherMenu = &m_game_sokoban,
    .subMenu = &s_game_clear_confirm,
    .nextMenu = &m_game_sokoban_levels,
    .titel = { .str_zh_CN = "清除进度?", .str_en_US = "Clear Progress?" },
    .discribe = { .str_zh_CN = "4.清除记录", .str_en_US = "4.Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_2048 = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_2048_play,
    .nextMenu = &m_game_breakout,
    .titel = { .str_zh_CN = "2048", .str_en_US = "2048" },
    .discribe = { .str_zh_CN = "4.2048", .str_en_US = "4.2048" },
    .menuType = mList,
};

menu_t m_game_breakout = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_breakout_play,
    .titel = { .str_zh_CN = "打砖块", .str_en_US = "Breakout" },
    .discribe = { .str_zh_CN = "5.打砖块", .str_en_US = "5.Breakout" },
    .menuType = mList,
};

menu_t m_game_breakout_play = {
    .fatherMenu = &m_game_breakout,
    .nextMenu = &s_breakout_help,
    .titel = { .str_zh_CN = "打砖块", .str_en_US = "Breakout" },
    .discribe = { .str_zh_CN = "1.开始游戏", .str_en_US = "1.Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_breakout_ui_begin,
        .loop_fun = app_breakout_ui_loop,
        .quit_fun = app_breakout_ui_quit,
        .refresh_fun = app_breakout_ui_refresh,
    },
};

menu_t m_game_breakout_scores = {
    .fatherMenu = &m_game_breakout,
    .nextMenu = &m_game_breakout_clear,
    .titel = { .str_zh_CN = "历史榜单", .str_en_US = "Best Lives" },
    .discribe = { .str_zh_CN = "3.历史榜单", .str_en_US = "3.Best Lives" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_breakout_clear = {
    .fatherMenu = &m_game_breakout,
    .subMenu = &s_game_clear_confirm,
    .nextMenu = &m_game_breakout_levels,
    .titel = { .str_zh_CN = "清除进度?", .str_en_US = "Clear Progress?" },
    .discribe = { .str_zh_CN = "4.清除记录", .str_en_US = "4.Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_breakout_levels = {
    .fatherMenu = &m_game_breakout,
    .titel = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
    .discribe = { .str_zh_CN = "5.选择关卡", .str_en_US = "5.Select level" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_breakout_ui_levels_begin,
        .loop_fun = app_breakout_ui_loop,
        .quit_fun = app_breakout_ui_quit,
        .refresh_fun = app_breakout_ui_refresh,
    },
};

menu_t m_game_2048_play = {
    .fatherMenu = &m_game_2048,
    .nextMenu = &s_2048_help,
    .titel = { .str_zh_CN = "2048", .str_en_US = "2048" },
    .discribe = { .str_zh_CN = "1.开始游戏", .str_en_US = "1.Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_2048_ui_begin,
        .loop_fun = app_2048_ui_loop,
        .quit_fun = app_2048_ui_quit,
        .refresh_fun = app_2048_ui_refresh,
    },
};

menu_t m_game_2048_scores = {
    .fatherMenu = &m_game_2048,
    .nextMenu = &m_game_2048_clear,
    .titel = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .discribe = { .str_zh_CN = "3.历史榜单", .str_en_US = "3.Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_2048_clear = {
    .fatherMenu = &m_game_2048,
    .subMenu = &s_game_clear_confirm,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear Scores?" },
    .discribe = { .str_zh_CN = "4.清除记录", .str_en_US = "4.Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

/* 时钟 */

static menu_t s_clock_help = {
    .fatherMenu = &m_clock,
    .titel = { .str_zh_CN = "时钟操作", .str_en_US = "Clock" },
    .discribe = { .str_zh_CN = "6.操作说明", .str_en_US = "6.Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_clock = {
    .fatherMenu = &m_main,
    .subMenu = &m_clock_show,
#if APP_PLAYER_EN
    .nextMenu = &m_music,
#else
    .nextMenu = &m_games,
#endif
    .titel =
        {
            .str_zh_CN = "时钟",
            .str_en_US = "Clock",
        },
    .discribe =
        {
            .str_zh_CN = "1.时钟",
            .str_en_US = "1.Clock",
        },
    .menuType = mList, // 菜单类型
};

menu_t m_clock_show = {
    .fatherMenu = &m_clock,             // 父菜单
    .nextMenu = &m_clock_time_settings, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "", // 中文标题
            .str_en_US = "", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.时钟显示",      // 中文描述
            .str_en_US = "1.Clock", // 英文描述
        },
    .menuType = mPorgram, // 菜单类型
    .menuPar.mPorgram_Par =
        {
            .begin_fun = app_clock_begin,     // 菜单进入 执行一次
            .loop_fun = app_clock_loop,       // 菜单功能 持续执行
            .quit_fun = app_clock_quit,       // 菜单退出 执行一次
            .refresh_fun = app_clock_refresh, // 刷新屏幕时执行，放绘图函数
        },
};

menu_t m_clock_time_settings = {
    .fatherMenu = &m_clock,                 // 父菜单
    .nextMenu = &m_clock_stopwatch,
    .subMenu = &m_clock_time_settings_year, //(首个)子菜单
    .titel =
        {
            .str_zh_CN = "时钟设置",
            .str_en_US = "Set Time",
        },
    .discribe =
        {
            .str_zh_CN = "2.时钟设置",
            .str_en_US = "2.Set Time",
        },
    .menuType = mList, // 菜单类型
};

menu_t m_clock_stopwatch = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_countdown,
    .discribe = { .str_zh_CN = "3.秒表", .str_en_US = "3.Stopwatch" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_tools_begin,
        .refresh_fun = app_clock_tools_refresh,
    },
};

menu_t m_clock_countdown = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_alarm,
    .discribe = { .str_zh_CN = "4.倒计时", .str_en_US = "4.Countdown" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_tools_begin,
        .refresh_fun = app_clock_tools_refresh,
    },
};

menu_t m_clock_alarm = {
    .fatherMenu = &m_clock,
    .nextMenu = &s_clock_help,
    .titel = { .str_zh_CN = "闹钟", .str_en_US = "Alarm" },
    .discribe = { .str_zh_CN = "5.闹钟", .str_en_US = "5.Alarm" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_alarm_begin,
        .refresh_fun = app_clock_alarm_refresh,
    },
};

menu_t m_clock_time_settings_year = {
    .fatherMenu = &m_clock_time_settings,     // 父菜单
    .nextMenu = &m_clock_time_settings_month, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "年份设置",      // 中文标题
            .str_en_US = "Year", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.年份设置",      // 中文描述
            .str_en_US = "1.Year", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 2000,                         // 整数最小值
            .max = 2099,                         // 整数最大值
            .pvalue = &g_app_clock_year,         // 当前值
            .End_tip_func = &app_clock_set_year, // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "年份", // 中文描述
                    .str_en_US = "Year", // 英文描述
                },
        },
};

menu_t m_clock_time_settings_month = {
    .fatherMenu = &m_clock_time_settings,   // 父菜单
    .nextMenu = &m_clock_time_settings_day, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "月份设置",       // 中文标题
            .str_en_US = "Month", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.月份设置",       // 中文描述
            .str_en_US = "2.Month", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                              // 整数最小值
            .max = 12,                             // 整数最大值
            .pvalue = &g_app_clock_month,          // 当前值
            .End_tip_func = &app_clock_set_month,  // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "月份",  // 中文描述
                    .str_en_US = "Month", // 英文描述
                },
        },
};

menu_t m_clock_time_settings_day = {
    .fatherMenu = &m_clock_time_settings,    // 父菜单
    .nextMenu = &m_clock_time_settings_hour, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "日期设置",     // 中文标题
            .str_en_US = "Day", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.日期设置",     // 中文描述
            .str_en_US = "3.Day", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                            // 整数最小值
            .max = 31,                           // 整数最大值
            .pvalue = &g_app_clock_day,          // 当前值
            .End_tip_func = &app_clock_set_day,  // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "日期", // 中文描述
                    .str_en_US = "Day",  // 英文描述
                },
        },
};

menu_t m_clock_time_settings_hour = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .nextMenu = &m_clock_time_settings_minute, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "小时设置",      // 中文标题
            .str_en_US = "Hour", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.小时设置",      // 中文描述
            .str_en_US = "4.Hour", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                             // 整数最小值
            .max = 23,                            // 整数最大值
            .pvalue = &g_app_clock_hour,          // 当前值
            .End_tip_func = &app_clock_set_hour,  // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "小时", // 中文描述
                    .str_en_US = "Hour", // 英文描述
                },
        },
};

menu_t m_clock_time_settings_minute = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .nextMenu = &m_clock_time_settings_second, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "分钟设置",        // 中文标题
            .str_en_US = "Minute", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "5.分钟设置",        // 中文描述
            .str_en_US = "5.Minute", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                               // 整数最小值
            .max = 59,                              // 整数最大值
            .pvalue = &g_app_clock_minute,          // 当前值
            .End_tip_func = &app_clock_set_minute,  // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "分钟",   // 中文描述
                    .str_en_US = "Minute", // 英文描述
                },
        },
};

menu_t m_clock_time_settings_second = {
    .fatherMenu = &m_clock_time_settings, // 父菜单
    .titel =
        {
            .str_zh_CN = "秒数设置",        // 中文标题
            .str_en_US = "Second", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "6.秒数设置",        // 中文描述
            .str_en_US = "6.Second", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                               // 整数最小值
            .max = 59,                              // 整数最大值
            .pvalue = &g_app_clock_second,          // 当前值
            .End_tip_func = &app_clock_set_second,  // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "秒数",   // 中文描述
                    .str_en_US = "Second", // 英文描述
                },
        },
};

/* 音乐 */

#if APP_PLAYER_EN
menu_t m_music = {
    .fatherMenu = &m_main,
    .subMenu = &m_music_browse,
    .nextMenu = &m_games,
    .titel =
        {
            .str_zh_CN = "音乐",
            .str_en_US = "Music",
        },
    .discribe =
        {
            .str_zh_CN = "2.音乐",
            .str_en_US = "2.Music",
        },
    .menuType = mList,
};

menu_t m_music_browse = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_favorites,
    .titel =
        {
            .str_zh_CN = "浏览音乐",
            .str_en_US = "Browse Music",
        },
    .discribe =
        {
            .str_zh_CN = "1.浏览音乐",
            .str_en_US = "1.Browse Music",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_browser_begin,
            .loop_fun = app_player_ui_browser_loop,
            .quit_fun = app_player_ui_browser_quit,
        },
};

menu_t m_music_now_playing = {
    .fatherMenu = &m_music,
    .nextMenu = &m_music_stop,
    .titel =
        {
            .str_zh_CN = "返回播放",
            .str_en_US = "Now Playing",
        },
    .discribe =
        {
            .str_zh_CN = "4.返回播放",
            .str_en_US = "4.Now Playing",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_now_playing,
        },
};

menu_t m_music_stop = {
    .fatherMenu = &m_music,
    .nextMenu = &m_music_settings,
    .titel =
        {
            .str_zh_CN = "结束播放",
            .str_en_US = "Stop",
        },
    .discribe =
        {
            .str_zh_CN = "5.结束播放",
            .str_en_US = "5.Stop",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_stop,
        },
};

menu_t m_music_settings = {
    .fatherMenu = &m_music,
    .subMenu = &m_music_mode,
    .nextMenu = &m_music_listening_time,
    .titel =
        {
            .str_zh_CN = "播放设置",
            .str_en_US = "Playback",
        },
    .discribe =
        {
            .str_zh_CN = "6.播放设置",
            .str_en_US = "6.Playback",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
            .quit_fun = app_player_ui_settings_save,
        },
};

menu_t m_music_mode = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_mode_sequence,
    .nextMenu = &m_music_scope,
    .titel =
        {
            .str_zh_CN = "播放模式",
            .str_en_US = "Play Mode",
        },
    .discribe =
        {
            .str_zh_CN = "1.播放模式",
            .str_en_US = "1.Play Mode",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
        },
};

menu_t m_music_mode_sequence = {
    .fatherMenu = &m_music_mode,
    .nextMenu = &m_music_mode_directory,
    .titel =
        {
            .str_zh_CN = "顺序播放",
            .str_en_US = "Sequential",
        },
    .discribe =
        {
            .str_zh_CN = "1.顺序播放",
            .str_en_US = "1.Sequential",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_SEQUENCE],
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_mode_directory = {
    .fatherMenu = &m_music_mode,
    .nextMenu = &m_music_mode_single,
    .titel =
        {
            .str_zh_CN = "目录循环",
            .str_en_US = "Folder Loop",
        },
    .discribe =
        {
            .str_zh_CN = "2.目录循环",
            .str_en_US = "2.Folder Loop",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_DIRECTORY_LOOP],
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_mode_single = {
    .fatherMenu = &m_music_mode,
    .nextMenu = &m_music_mode_random,
    .titel =
        {
            .str_zh_CN = "单曲循环",
            .str_en_US = "Repeat One",
        },
    .discribe =
        {
            .str_zh_CN = "3.单曲循环",
            .str_en_US = "3.Repeat One",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_SINGLE_LOOP],
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_mode_random = {
    .fatherMenu = &m_music_mode,
    .titel =
        {
            .str_zh_CN = "随机播放",
            .str_en_US = "Random",
        },
    .discribe =
        {
            .str_zh_CN = "4.随机播放",
            .str_en_US = "4.Random",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_RANDOM],
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_scope = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_scope_folder,
    .nextMenu = &m_music_display,
    .titel = { .str_zh_CN = "播放范围", .str_en_US = "Play Scope" },
    .discribe = { .str_zh_CN = "2.播放范围", .str_en_US = "2.Play Scope" },
    .menuType = mList,
    .menuPar.mList_Par.begin_fun = app_player_ui_settings_begin,
};

menu_t m_music_scope_folder = {
    .fatherMenu = &m_music_scope,
    .nextMenu = &m_music_scope_recursive,
    .titel =
        {
            .str_zh_CN = "当前文件夹",
            .str_en_US = "Current Folder",
        },
    .discribe =
        {
            .str_zh_CN = "1.当前文件夹",
            .str_en_US = "1.Current Folder",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_scope_selected[APP_PLAYER_SCOPE_FOLDER],
            .Change_Value = app_player_ui_scope_change,
        },
};

menu_t m_music_scope_recursive = {
    .fatherMenu = &m_music_scope,
    .titel =
        {
            .str_zh_CN = "全部文件夹",
            .str_en_US = "All Folders",
        },
    .discribe =
        {
            .str_zh_CN = "2.全部文件夹",
            .str_en_US = "2.All Folders",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_scope_selected[APP_PLAYER_SCOPE_RECURSIVE],
            .Change_Value = app_player_ui_scope_change,
        },
};

static menu_t s_music_play_sound = {
    .fatherMenu = &m_music_settings,
    .subMenu = &s_play_sound_volume,
    .nextMenu = &m_music_timer,
    .titel = { .str_zh_CN = "播放声音", .str_en_US = "Playback Sound" },
    .discribe = { .str_zh_CN = "4.播放声音", .str_en_US = "4.Playback Sound" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = play_sound_begin },
};

menu_t m_music_display = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_display_lyric,
    .nextMenu = &s_music_play_sound,
    .titel = { .str_zh_CN = "播放显示", .str_en_US = "Player View" },
    .discribe = { .str_zh_CN = "3.播放显示", .str_en_US = "3.Player View" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_player_ui_settings_begin },
};

menu_t m_music_timer = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_timer_remaining,
    .titel =
        {
            .str_zh_CN = "定时停止",
            .str_en_US = "Stop Timer",
        },
    .discribe =
        {
            .str_zh_CN = "5.定时停止",
            .str_en_US = "5.Stop Timer",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_timer_begin,
            .loop_fun = app_player_ui_timer_loop,
        },
};

/* 描述文字随定时器状态变化，故不用 const menu_t。 */
struct menu_t m_music_timer_remaining = {
    .fatherMenu = &m_music_timer,
    .nextMenu = &m_music_timer_finish,
    .titel =
        {
            .str_zh_CN = "剩余分钟",
            .str_en_US = "Minutes Left",
        },
    .discribe =
        {
            .str_zh_CN = "1.剩余分钟",
            .str_en_US = "1.Minutes Left",
        },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par =
        {
            .min = 0,
            .max = APP_PLAYER_TIMER_MAX_MINUTES,
            .pvalue = &g_app_player_timer_minutes,
            .Push_tip_func = app_player_ui_timer_edit_begin,
            .Change_Value_func = app_player_ui_timer_edit_change,
            .End_tip_func = app_player_ui_timer_edit_save,
            .tip_string =
                {
                    .str_zh_CN = "分钟(0关闭)",
                    .str_en_US = "Min (0=off)",
                },
        },
};

menu_t m_music_timer_finish = {
    .fatherMenu = &m_music_timer,
#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    .nextMenu = &m_music_timer_sleep,
#endif
    .titel =
        {
            .str_zh_CN = "到时播完本曲",
            .str_en_US = "Finish Track",
        },
    .discribe =
        {
            .str_zh_CN = "2.到时播完本曲",
            .str_en_US = "2.Finish Track",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_finish_track,
            .Change_Value = app_player_ui_finish_track_change,
        },
};

#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
menu_t m_music_timer_sleep = {
    .fatherMenu = &m_music_timer,
    .titel = { .str_zh_CN = "停止后休眠", .str_en_US = "Sleep After Stop" },
    .discribe = { .str_zh_CN = "3.停止后休眠", .str_en_US = "3.Sleep On Stop" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_timer_sleep,
        .Change_Value = app_ui_screen_save_timer_sleep,
    },
};
#endif

static menu_t m_music_scroll_title_pace;

menu_t m_music_display_inline = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_scroll_title_pace,
    .titel =
        {
            .str_zh_CN = "歌名歌手同行",
            .str_en_US = "Title + Artist",
        },
    .discribe =
        {
            .str_zh_CN = "4.歌名歌手同行",
            .str_en_US = "4.Title + Artist",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_inline_selected,
            .Change_Value = app_player_ui_display_change,
        },
};

static menu_t m_music_scroll_title_wait = {
    .fatherMenu = &m_music_display,
    .titel = { .str_zh_CN = "标题滚动等待", .str_en_US = "Title Wait" },
    .discribe = { .str_zh_CN = "7.标题滚动等待", .str_en_US = "7.Title Wait" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = APP_PLAYER_SCROLL_WAIT_MIN_S, .max = APP_PLAYER_SCROLL_WAIT_MAX_S, .step = 1,
        .pvalue = &g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_WAIT],
        .End_tip_func = app_player_ui_settings_save,
        .tip_string = { .str_zh_CN = "等待 (秒)", .str_en_US = "Wait (s)" },
    },
};

static menu_t m_music_scroll_lyric_pace = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_scroll_title_wait,
    .titel = { .str_zh_CN = "歌词速度", .str_en_US = "Lyric Speed" },
    .discribe = { .str_zh_CN = "6.歌词速度", .str_en_US = "6.Lyric Speed" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = APP_PLAYER_SCROLL_PACE_MIN_MS, .max = APP_PLAYER_SCROLL_PACE_MAX_MS, .step = 1,
        .pvalue = &g_app_player_scroll[APP_PLAYER_SCROLL_LYRIC_PACE],
        .End_tip_func = app_player_ui_settings_save,
        .tip_string = { .str_zh_CN = "歌词 ms/px", .str_en_US = "Lyric ms/px" },
    },
};

static menu_t m_music_scroll_title_pace = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_scroll_lyric_pace,
    .titel = { .str_zh_CN = "标题速度", .str_en_US = "Title Speed" },
    .discribe = { .str_zh_CN = "5.标题速度", .str_en_US = "5.Title Speed" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = APP_PLAYER_SCROLL_PACE_MIN_MS, .max = APP_PLAYER_SCROLL_PACE_MAX_MS, .step = 1,
        .pvalue = &g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_PACE],
        .End_tip_func = app_player_ui_settings_save,
        .tip_string = { .str_zh_CN = "标题 ms/px", .str_en_US = "Title ms/px" },
    },
};

menu_t m_music_display_lyric = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_lyric_offset,
    .titel =
        {
            .str_zh_CN = "显示歌词",
            .str_en_US = "Show Lyrics",
        },
    .discribe =
        {
            .str_zh_CN = "1.显示歌词",
            .str_en_US = "1.Show Lyrics",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_lyric_selected,
            .Change_Value = app_player_ui_display_change,
        },
};

menu_t m_music_display_spectrum = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_display_inline,
    .titel =
        {
            .str_zh_CN = "显示频谱",
            .str_en_US = "Show Spectrum",
        },
    .discribe =
        {
            .str_zh_CN = "3.显示频谱",
            .str_en_US = "3.Show Spectrum",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_spectrum_selected,
            .Change_Value = app_player_ui_display_change,
        },
};

menu_t m_music_lyric_offset = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_display_spectrum,
    .titel =
        {
            .str_zh_CN = "歌词偏移",
            .str_en_US = "Lyric Offset",
        },
    .discribe =
        {
            .str_zh_CN = "2.歌词偏移",
            .str_en_US = "2.Lyric Shift",
        },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par =
        {
            .min = -APP_PLAYER_LYRIC_OFFSET_MAX_MS,
            .max = APP_PLAYER_LYRIC_OFFSET_MAX_MS,
            .step = 100,
            .pvalue = &g_app_player_lyric_offset,
            .Change_Value_func = app_player_ui_lyric_offset_change,
            .End_tip_func = app_player_ui_settings_save,
            .tip_string =
                {
                    .str_zh_CN = "+提前 -延后\nms",
                    .str_en_US = "+early -late\nms",
                },
        },
};

menu_t m_music_listening_time = {
    .fatherMenu = &m_music,
    .nextMenu = &m_music_info,
    .titel =
        {
            .str_zh_CN = "累计听歌时间",
            .str_en_US = "Listening Time",
        },
    .discribe =
        {
            .str_zh_CN = "7.累计听歌时间",
            .str_en_US = "7.Listening Time",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_listening_time,
        },
};

static menu_t s_music_locate_track = {
    .fatherMenu = &m_music,
    .titel = { .str_zh_CN = "定位当前曲目", .str_en_US = "Locate Track" },
    .discribe = { .str_zh_CN = "10.定位当前曲目", .str_en_US = "10.Locate Track" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_player_ui_reveal_current_track },
};

static menu_t s_music_controls = {
    .fatherMenu = &m_music,
    .nextMenu = &s_music_locate_track,
    .titel = { .str_zh_CN = "按键说明", .str_en_US = "Controls" },
    .discribe = { .str_zh_CN = "9.按键说明", .str_en_US = "9.Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info = {
    .fatherMenu = &m_music,
    .subMenu = &m_music_info_mp3,
    .nextMenu = &s_music_controls,
    .titel = { .str_zh_CN = "音乐说明", .str_en_US = "Format Guide" },
    .discribe = { .str_zh_CN = "8.音乐说明", .str_en_US = "8.Format Guide" },
    .menuType = mList,
};

menu_t m_music_info_mp3 = {
    .fatherMenu = &m_music_info,
    .nextMenu = &m_music_info_flac,
    .titel = { .str_zh_CN = "MP3", .str_en_US = "MP3" },
    .discribe = { .str_zh_CN = "1.MP3", .str_en_US = "1.MP3" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info_flac = {
    .fatherMenu = &m_music_info,
    .nextMenu = &m_music_info_wav,
    .titel = { .str_zh_CN = "FLAC", .str_en_US = "FLAC" },
    .discribe = { .str_zh_CN = "2.FLAC", .str_en_US = "2.FLAC" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info_wav = {
    .fatherMenu = &m_music_info,
    .titel = { .str_zh_CN = "WAV", .str_en_US = "WAV" },
    .discribe = { .str_zh_CN = "3.WAV", .str_en_US = "3.WAV" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_favorites = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_playlists,
    .titel = { .str_zh_CN = "我的收藏", .str_en_US = "Favorites" },
    .discribe = { .str_zh_CN = "2.我的收藏", .str_en_US = "2.Favorites" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
    },
};

menu_t m_music_playlists = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_now_playing,
    .titel = { .str_zh_CN = "我的歌单", .str_en_US = "Playlists" },
    .discribe = { .str_zh_CN = "3.我的歌单", .str_en_US = "3.Playlists" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
    },
};

struct menu_t m_music_playlist_tracks = {
    .fatherMenu = &m_music_playlists,
    .subMenu = APP_STORAGE_FB_ROOT,
    .titel = { .str_zh_CN = "歌单曲目", .str_en_US = "Playlist Tracks" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
    },
};

menu_t m_music_playlist_add = {
    .fatherMenu = &m_music_playlist_tracks,
    .subMenu = APP_STORAGE_FB_ROOT,
    .titel = { .str_zh_CN = "添加歌曲", .str_en_US = "Add Tracks" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
    },
};

struct menu_t m_music_playlist_remove = {
    .fatherMenu = &m_music_playlist_tracks,
    .subMenu = APP_STORAGE_FB_ROOT,
    .titel = { .str_zh_CN = "移出歌曲", .str_en_US = "Remove Tracks" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
    },
};

static menu_t m_music_playlist_accept = {
    .fatherMenu = &m_music_playlist_confirm,
    .discribe = { .str_zh_CN = "确认", .str_en_US = "Confirm" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_player_ui_playlist_confirm },
};

menu_t m_music_playlist_confirm = {
    .fatherMenu = &m_music_playlist_tracks,
    .subMenu = &m_music_playlist_accept,
    .titel = { .str_zh_CN = "删除歌单？", .str_en_US = "Delete playlist?" },
    .menuType = mList,
};

/* 运行期改写返回目标，故不用 const menu_t。 */
struct menu_t m_music_play = {
    .fatherMenu = &m_music_browse,
    .titel =
        {
            .str_zh_CN = "",
            .str_en_US = "",
        },
    .discribe =
        {
            .str_zh_CN = "",
            .str_en_US = "",
        },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par =
        {
            .begin_fun = app_player_ui_play_begin,
            .loop_fun = app_player_ui_play_loop,
            .quit_fun = app_player_ui_play_quit,
            .refresh_fun = app_player_ui_play_refresh,
        },
};
#endif /* APP_PLAYER_EN */

/* 显示 */

menu_t m_sys_display = {
    .fatherMenu = &m_main,
    .subMenu = &m_sys_brightness,
    .nextMenu = &m_project_resources,
    .titel =
        {
            .str_zh_CN = "显示",
            .str_en_US = "Display",
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "7.显示",
            .str_en_US = "7.Display",
#else
            .str_zh_CN = "6.显示",
            .str_en_US = "6.Display",
#endif
        },
    .menuType = mList, // 菜单类型
};

menu_t m_sys_brightness = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_dim_time,
    .titel =
        {
            .str_zh_CN = "亮度",
            .str_en_US = "Brightness",
        },
    .discribe =
        {
            .str_zh_CN = "1.亮度",
            .str_en_US = "1.Brightness",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                                     // 整数最小值
            .max = 255,                                   // 整数最大值
            .pvalue = &wegui.setting.brightness,          // 当前值
            .Change_Value_func = &app_sys_set_brightness, // 值被修改 执行一次（实时预览）
            .End_tip_func = &app_sys_save_brightness,     // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "亮度1-255",   // 中文描述
                    .str_en_US = "Level 1-255", // 英文描述
                },
        },
};

menu_t m_sys_dim_time = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_off_time,
    .titel =
        {
            .str_zh_CN = "暗屏时间",
            .str_en_US = "Dim Time",
        },
    .discribe =
        {
            .str_zh_CN = "2.暗屏时间",
            .str_en_US = "2.Dim Time",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                                // 整数最小值
            .max = APP_UI_SCREEN_DIM_MAX_MINUTES,    // 整数最大值
            .step = 1,                               // 每次按键变化 1 分钟
            .pvalue = &g_app_sys_dim_minutes,        // 当前值
            .Push_tip_func = &app_sys_dim_time_edit_begin, // 进入时记录旧值
            .End_tip_func = &app_sys_save_dim_time,  // 确认退出 执行一次（校验并保存）
            .tip_string =
                {
                    .str_zh_CN = "分钟(0关闭)",     // 中文描述
                    .str_en_US = "Min (0=off)", // 英文描述
                },
        },
};

menu_t m_sys_off_time = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_screen_fps,
    .titel =
        {
            .str_zh_CN = "熄屏时间",
            .str_en_US = "Off Time",
        },
    .discribe =
        {
            .str_zh_CN = "3.熄屏时间",
            .str_en_US = "3.Off Time",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                                // 整数最小值
            .max = APP_UI_SCREEN_OFF_MAX_MINUTES,    // 整数最大值
            .step = 1,                               // 每次按键变化 1 分钟
            .pvalue = &g_app_sys_off_minutes,        // 当前值
            .Push_tip_func = &app_sys_off_time_edit_begin, // 进入时记录旧值
            .End_tip_func = &app_sys_save_off_time,  // 确认退出 执行一次（校验并保存）
            .tip_string =
                {
                    .str_zh_CN = "分钟(0关闭)",     // 中文描述
                    .str_en_US = "Min (0=off)", // 英文描述
                },
        },
};

menu_t m_sys_screen_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .nextMenu = &m_sys_ui_fps,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "屏幕帧率",
            .str_en_US = "Screen FPS",
        },
    .discribe =
        {
            .str_zh_CN = "4.屏幕帧率",
            .str_en_US = "4.Screen FPS",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 30,                                // 整数最小值
            .max = 120,                               // 整数最大值
            .pvalue = &wegui.setting.screen_fps,      // 当前值
            .End_tip_func = &app_sys_save_screen_fps, // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "屏幕帧率",    // 中文描述
                    .str_en_US = "Screen FPS", // 英文描述
                },
        },
};

menu_t m_sys_ui_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .nextMenu = &m_sys_screen_off,
    .titel =
        {
            .str_zh_CN = "动画帧率",
            .str_en_US = "UI FPS",
        },
    .discribe =
        {
            .str_zh_CN = "5.动画帧率",
            .str_en_US = "5.UI FPS",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 30,                            // 整数最小值
            .max = 120,                           // 整数最大值
            .pvalue = &wegui.setting.ui_fps,      // 当前值
            .End_tip_func = &app_sys_save_ui_fps, // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "动画帧率",   // 中文描述
                    .str_en_US = "UI FPS", // 英文描述
                },
        },
};

menu_t m_sys_screen_off = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_wake,
    .titel = { .str_zh_CN = "立即熄屏", .str_en_US = "Screen Off" },
    .discribe = { .str_zh_CN = "6.立即熄屏", .str_en_US = "6.Screen Off" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ui_screen_off_now },
};

static menu_t m_sys_manual_guard;

menu_t m_sys_wake = {
    .fatherMenu = &m_sys_display,
    .subMenu = &m_sys_wake_low,
    .nextMenu = &m_sys_manual_guard,
    .titel = { .str_zh_CN = "事件亮屏", .str_en_US = "Event Wake" },
    .discribe = { .str_zh_CN = "7.事件亮屏", .str_en_US = "7.Event Wake" },
    .menuType = mList,
};

static menu_t m_sys_manual_guard = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_screen_light,
    .titel = { .str_zh_CN = "长按中键唤醒", .str_en_US = "Hold to Wake" },
    .discribe = { .str_zh_CN = "8.长按中键唤醒", .str_en_US = "8.Hold to Wake" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_manual_guard,
        .Change_Value = app_ui_screen_save_manual_guard,
    },
};

menu_t m_sys_screen_light = {
    .fatherMenu = &m_sys_display,
    .discribe = { .str_zh_CN = "9.屏幕照明", .str_en_US = "9.Screen Light" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_screen_light_begin,
        .loop_fun = app_ui_screen_light_loop,
        .quit_fun = app_ui_screen_light_quit,
        .refresh_fun = app_ui_screen_light_refresh,
    },
};

menu_t m_sys_wake_low = {
    .fatherMenu = &m_sys_wake,
    .nextMenu = &m_sys_wake_external,
    .titel = { .str_zh_CN = "低电量20%", .str_en_US = "Battery 20%" },
    .discribe = { .str_zh_CN = "1.低电量20%", .str_en_US = "1.Battery 20%" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_low,
        .Change_Value = app_ui_screen_save_wake_low,
    },
};

menu_t m_sys_wake_external = {
    .fatherMenu = &m_sys_wake,
    .nextMenu = &m_sys_wake_player,
    .titel = { .str_zh_CN = "外部供电", .str_en_US = "External Power" },
    .discribe = { .str_zh_CN = "2.外部供电", .str_en_US = "2.External Power" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_external,
        .Change_Value = app_ui_screen_save_wake_external,
    },
};

menu_t m_sys_wake_player = {
    .fatherMenu = &m_sys_wake,
    .nextMenu = &m_sys_wake_sd,
    .titel = { .str_zh_CN = "播放失败", .str_en_US = "Playback Error" },
    .discribe = { .str_zh_CN = "3.播放失败", .str_en_US = "3.Playback Error" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_player,
        .Change_Value = app_ui_screen_save_wake_player,
    },
};

menu_t m_sys_wake_sd = {
    .fatherMenu = &m_sys_wake,
    .titel = { .str_zh_CN = "SD卡插拔", .str_en_US = "SD Card" },
    .discribe = { .str_zh_CN = "4.SD卡插拔", .str_en_US = "4.SD Card" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_sd,
        .Change_Value = app_ui_screen_save_wake_sd,
    },
};

/* SD 卡 */

#if WEGUI_FB_EN
static menu_t m_storage_browse;
#endif

menu_t m_storage = {
    .fatherMenu = &m_main,
#if WEGUI_FB_EN
    .subMenu = &m_storage_browse,
#else
    .subMenu = &m_storage_sd_stat,
#endif
#if APP_USB_EN
    .nextMenu = &m_usb,
#else
    .nextMenu = &m_sys_display,
#endif
    .titel =
        {
            .str_zh_CN = "SD卡",
            .str_en_US = "SD Card",
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "5.SD卡",
            .str_en_US = "5.SD Card",
#else
            .str_zh_CN = "4.SD卡",
            .str_en_US = "4.SD Card",
#endif
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = app_storage_begin,
            .loop_fun = app_storage_loop,
        },
};

#if WEGUI_FB_EN
static menu_t m_storage_browse = {
    .fatherMenu = &m_storage,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_storage_sd_stat,
    .titel = { .str_zh_CN = "文件浏览", .str_en_US = "Browse Files" },
    .discribe = { .str_zh_CN = "1.文件浏览", .str_en_US = "1.Browse Files" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .loop_fun = app_storage_browse_loop,
        .quit_fun = app_storage_browse_quit,
    },
};
#endif

menu_t m_storage_sd_stat = {
    .fatherMenu = &m_storage,
    .nextMenu = &m_storage_sd_capacity,
    .titel =
        {
            .str_zh_CN = "卡状态",
            .str_en_US = "SD Status",
        },
    .discribe =
        {
#if WEGUI_FB_EN
            .str_zh_CN = "2.卡状态",
            .str_en_US = "2.Status",
#else
            .str_zh_CN = "1.卡状态",
            .str_en_US = "1.Status",
#endif
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                    // 按下执行一次
            .Value_string = g_app_storage_sd_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_storage_sd_stat, // 中文描述
                    .str_en_US = g_app_storage_sd_stat, // 英文描述
                },
        },
};

menu_t m_storage_sd_capacity = {
    .fatherMenu = &m_storage,
    .nextMenu = &m_storage_sd_free,
    .titel = { .str_zh_CN = "总容量", .str_en_US = "Total Capacity" },
#if WEGUI_FB_EN
    .discribe = { .str_zh_CN = "3.总容量", .str_en_US = "3.Total" },
#else
    .discribe = { .str_zh_CN = "2.总容量", .str_en_US = "2.Total" },
#endif
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_storage_show_capacity,
        .Value_string = g_app_storage_sd_total,
    },
};

menu_t m_storage_sd_free = {
    .fatherMenu = &m_storage,
    .titel = { .str_zh_CN = "可用空间", .str_en_US = "Free Space" },
#if WEGUI_FB_EN
    .discribe = { .str_zh_CN = "4.可用空间", .str_en_US = "4.Free Space" },
#else
    .discribe = { .str_zh_CN = "3.可用空间", .str_en_US = "3.Free Space" },
#endif
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_storage_show_capacity,
        .Value_string = g_app_storage_sd_free,
    },
};

/* USB功能 */

#if APP_USB_AUDIO_EN
static menu_t m_usb_audio;
#endif

#if APP_USB_EN
static menu_t s_usb_help = {
    .fatherMenu = &m_usb,
    .titel = { .str_zh_CN = "USB操作", .str_en_US = "USB" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_usb = {
    .fatherMenu = &m_main,
#if APP_USB_MSC_EN
    .subMenu = &m_storage_sd_reader,
#elif APP_USB_VCP_EN
    .subMenu = &m_usb_cdc,
#else
    .subMenu = &m_usb_audio,
#endif
    .nextMenu = &m_sys_display,
    .titel = { .str_zh_CN = "USB功能", .str_en_US = "USB" },
    .discribe = {
#if APP_PLAYER_EN
        .str_zh_CN = "6.USB功能", .str_en_US = "6.USB",
#else
        .str_zh_CN = "5.USB功能", .str_en_US = "5.USB",
#endif
    },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_storage_begin,
        .loop_fun = app_storage_loop,
    },
};

#if APP_USB_MSC_EN
menu_t m_storage_sd_reader = {
    .fatherMenu = &m_usb,
#if APP_USB_VCP_EN
    .nextMenu = &m_usb_cdc,
#elif APP_USB_AUDIO_EN
    .nextMenu = &m_usb_audio,
#else
    .nextMenu = &s_usb_help,
#endif
    .titel =
        {
            .str_zh_CN = "读卡器",
            .str_en_US = "Card Reader",
        },
    .discribe =
        {
            .str_zh_CN = "1.读卡器",
            .str_en_US = "1.Card Reader",
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_storage_usb_on, // 开关状态
            .Change_Value = app_storage_set_usb_mode,
        },
};
#endif

#if APP_USB_VCP_EN
menu_t m_usb_cdc = {
    .fatherMenu = &m_usb,
#if APP_USB_AUDIO_EN
    .nextMenu = &m_usb_audio,
#else
    .nextMenu = &s_usb_help,
#endif
    .titel = { .str_zh_CN = "虚拟串口", .str_en_US = "Serial Console" },
#if APP_USB_MSC_EN
    .discribe = { .str_zh_CN = "2.虚拟串口", .str_en_US = "2.Serial Console" },
#else
    .discribe = { .str_zh_CN = "1.虚拟串口", .str_en_US = "1.Serial Console" },
#endif
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_cdc_on,
        .Change_Value = app_storage_set_cdc_mode,
    },
};
#endif

#if APP_USB_AUDIO_EN
#if APP_USB_MSC_EN && APP_USB_VCP_EN
#define USB_AUDIO_MENU_NUMBER     "3."
#define USB_SOUND_MENU_NUMBER     "4."
#elif APP_USB_MSC_EN || APP_USB_VCP_EN
#define USB_AUDIO_MENU_NUMBER     "2."
#define USB_SOUND_MENU_NUMBER     "3."
#else
#define USB_AUDIO_MENU_NUMBER     "1."
#define USB_SOUND_MENU_NUMBER     "2."
#endif

static menu_t s_usb_play_sound = {
    .fatherMenu = &m_usb,
    .subMenu = &s_play_sound_volume,
    .nextMenu = &s_usb_help,
    .titel = { .str_zh_CN = "播放声音", .str_en_US = "Playback Sound" },
    .discribe = { .str_zh_CN = USB_SOUND_MENU_NUMBER "播放声音",
                  .str_en_US = USB_SOUND_MENU_NUMBER "Playback Sound" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = play_sound_begin },
};

static menu_t m_usb_audio = {
    .fatherMenu = &m_usb,
    .nextMenu = &s_usb_play_sound,
    .titel = { .str_zh_CN = "声卡", .str_en_US = "Sound Card" },
    .discribe = { .str_zh_CN = USB_AUDIO_MENU_NUMBER "声卡",
                  .str_en_US = USB_AUDIO_MENU_NUMBER "Sound Card" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_audio_on,
        .Change_Value = app_storage_set_audio_mode,
    },
};

#endif /* APP_USB_AUDIO_EN */
#endif /* APP_USB_EN */

/* 每个画面最多四行。中英文独立断行，说明内容存放在片内 Flash。 */
#if APP_PLAYER_EN || APP_USB_AUDIO_EN
static const wegui_string_t s_eq_help_pages[] = {
    { .str_zh_CN = "低音听底鼓和贝斯\n中音听人声和吉他\n高音听镲片和齿音\n频率标的是参考点",
      .str_en_US = "Low shapes the kick\nMid shapes vocals\nHigh shapes cymbals\nHz marks each band" },
    { .str_zh_CN = "每段 -10 到 +10 dB\n左右键调节增益\n改动后立即试听",
      .str_en_US = "-10 to +10 dB/band\nLeft / right to tune\nHear changes live" },
    { .str_zh_CN = "对比上次切换试听\nA 上次 B 当前\n开机时 A 为零\n返回启用自定义",
      .str_en_US = "Compare Last toggles\nA Last / B Current\nA starts flat\nBack uses Custom" },
    { .str_zh_CN = "增强前先降电平\n给峰值预留余量\n整首可能变小\n同音量比较音色",
      .str_en_US = "Boost lowers preamp\nLeaves peak headroom\nMay sound quieter\nMatch volume to test" },
};
#endif

static const wegui_string_t s_ebook_controls_pages[] = {
    { .str_zh_CN = "上/左键翻上一页\n下/右键翻下一页\n浏览书籍可选文本\n最近阅读可续读",
      .str_en_US = "Up/Left: prev page\nDown/Right: next\nBrowse to pick a TXT\nRecent Books resumes" },
    { .str_zh_CN = "短按中键保存\n长按回书籍菜单\n返回前自动保存\n阅读中也定时保存",
      .str_en_US = "Tap center to save\nHold for book menu\nSaves before exit\nAuto-saves as you go" },
    { .str_zh_CN = "书籍菜单可选\n章节目录或百分比\n百分比左右调整\n上确认 下取消",
      .str_en_US = "Open book menu for\nChapters or Percent\nL/R adjust percent\nUp OK / Down cancel" },
    { .str_zh_CN = "章节按标题识别\n用上下键选章节\n右键打开章节\n打开后继续翻页",
      .str_en_US = "Chapters by heading\nUp/Down select\nRight opens chapter\nArrows turn pages" },
};

static const wegui_string_t s_ebook_format_pages[] = {
    { .str_zh_CN = "支持 TXT 文本\nUTF-8 和 GBK\n也支持 GB2312\nUTF-16 需带 BOM",
      .str_en_US = "TXT text files\nUTF-8 and GBK\nGB2312 also works\nUTF-16 needs BOM" },
    { .str_zh_CN = "文字乱码时\n打开书籍菜单\n手动选择文本编码\n其他格式请转TXT",
      .str_en_US = "If text looks wrong:\nOpen the book menu\nPick an encoding\nConvert if needed" },
};

static const wegui_string_t s_snake_help_pages[] = {
    { .str_zh_CN = "方向键控制转向\n吃食物长一格\n每个食物加10分\n蛇会逐步加速",
      .str_en_US = "Arrows steer\nFood adds a segment\n10 points per food\nEat more to speed up" },
    { .str_zh_CN = "撞墙或撞身结束\n填满棋盘即获胜\n结算后可查看榜单",
      .str_en_US = "Hitting wall/body\nends the game\nFill board to win\nSee scores afterward" },
    { .str_zh_CN = "中键打开暂停菜单\n左右选择，中键确认\n继续时倒数1秒",
      .str_en_US = "Center: pause menu\nL/R, tap center\nResume after 1 sec" },
};

static const wegui_string_t s_tetris_help_pages[] = {
    { .str_zh_CN = "按设置方向竖握\n左右移动方块\n上键旋转方块\n下键加速下落",
      .str_en_US = "Hold upright\nL/R moves the piece\nUp rotates clockwise\nDown speeds up drop" },
    { .str_zh_CN = "填满一行即消除\n消1/2/3/4行得\n100/300/500/800分\n实际得分乘等级",
      .str_en_US = "Fill a row to clear\nClear 1/2/3/4 rows:\n100/300/500/800 pts\nMultiply by level" },
    { .str_zh_CN = "每消10行升一级\n堆到顶时结束\n中键打开暂停菜单\n上下选择，中键确认",
      .str_en_US = "Level up per 10 rows\nStack to top to end\nCenter: pause menu\nUp/Down, tap center" },
};

static const wegui_string_t s_sokoban_help_pages[] = {
    { .str_zh_CN = "方向键控制移动\n推动箱子到目标格\n带叉方框是箱子\n小方框是目标格",
      .str_en_US = "Arrows move you\nPush boxes to goals\nBox with X: crate\nSmall square: goal" },
    { .str_zh_CN = "箱子全部归位过关\n步数越少越好\n每关单独记成绩",
      .str_en_US = "All boxes on goals:\nlevel complete\nFewest moves saved" },
    { .str_zh_CN = "单击中键暂停\n双击中键撤销一步\n可继续、重玩或退出\n在游戏外选择关卡",
      .str_en_US = "Tap center: pause\nDouble tap: undo\nResume, retry, exit\nPick levels outside" },
};

static const wegui_string_t s_2048_help_pages[] = {
    { .str_zh_CN = "方向键滑动方块\n相同数字相碰合并\n合成数字就是分数\n如2+2加4分",
      .str_en_US = "Arrows slide tiles\nEqual tiles merge\nGain that tile value\n2+2 adds 4 points" },
    { .str_zh_CN = "有移动才生成新块\n无路可走即结束\n达到2048后可选\n继续游戏或结算",
      .str_en_US = "A valid move adds\none new tile\nNo moves ends play\nAt 2048: play or end" },
    { .str_zh_CN = "中键打开暂停菜单\n左右选择，中键确认\n可继续、重玩或退出\n结算后可查看榜单",
      .str_en_US = "Center: pause menu\nL/R, tap center\nResume, retry, exit\nSee scores afterward" },
};

static const wegui_string_t s_breakout_help_pages[] = {
    { .str_zh_CN = "开始游戏进上次关卡\n首次从第1关开始\n选择关卡可上下选\n右键开始此关",
      .str_en_US = "Play: last level\nFirst play: level 1\nUp/Down picks level\nRight starts level" },
    { .str_zh_CN = "左右长按移动挡板\n短按中键发球\n发球前长按可暂停",
      .str_en_US = "Hold L/R to move\nTap center to serve\nHold before serving\nto pause" },
    { .str_zh_CN = "实心砖可以击碎\n空心挡墙打不碎\n清掉实心砖过关\n落球损失一条命",
      .str_en_US = "Solid bricks break\nHollow walls remain\nClear solids to win\nMiss: lose one life" },
    { .str_zh_CN = "每关有3条命\n用完即结束\n打球时中键暂停\n结束后可回看棋盘",
      .str_en_US = "3 lives per level\nLose all to end play\nCenter pauses play\nReview final board" },
    { .str_zh_CN = "每块实心砖加10分\n通关后保存记录\n选关可看最佳命数\n清除记录重置进度",
      .str_en_US = "10 points per brick\nClears save records\nBest lives on select\nClear resets progress" },
};

static const wegui_string_t s_clock_help_pages[] = {
    { .str_zh_CN = "时钟首页\n左键打开时间设置\n右键进入主菜单\n改完时间后保存",
      .str_en_US = "Clock face\nLeft: time settings\nRight: main menu\nSave after editing" },
#if APP_AUDIO_EN
#if APP_PLAYER_EN
    { .str_zh_CN = "时钟首页\n长按中键返回播放\n上键加音量\n下键减音量",
      .str_en_US = "Clock face\nHold OK: now playing\nUp: volume up\nDown: volume down" },
#else
    { .str_zh_CN = "时钟首页\n上键加音量\n下键减音量",
      .str_en_US = "Clock face\nUp: volume up\nDown: volume down" },
#endif
#endif
    { .str_zh_CN = "秒表\n中键开始或暂停\n再按继续计时\n右键清零",
      .str_en_US = "Stopwatch\nCenter: start/pause\nTap again to resume\nRight: clear" },
    { .str_zh_CN = "倒计时\n上下选时间 右编辑\n中键开始或暂停\n到点亮屏提醒",
      .str_en_US = "Countdown\nUp/Down: choose time\nR edits / OK starts\nScreen lights at end" },
    { .str_zh_CN = "亮屏闹钟\n右键编辑 中键开关\n编辑时右键换时分\n中键保存 到点亮屏",
      .str_en_US = "Visual alarm\nR edit / OK toggle\nR switches H/M\nOK saves; light only" },
};

#if APP_PLAYER_EN
static const wegui_string_t s_music_controls_pages[] = {
    { .str_zh_CN = "浏览音乐\n上下选择文件\n右键进文件夹或播\n左键返回上一级",
      .str_en_US = "Browse Music\nUp/Down select\nRight opens or plays\nLeft goes back" },
    { .str_zh_CN = "左短按上一曲\n右短按下一曲\n长按预览快退快进\n松开后跳到预览处",
      .str_en_US = "Tap L: previous song\nTap R: next song\nHold L/R: seek\nRelease to jump" },
    { .str_zh_CN = "播放页 上下键\n上键加音量\n下键减音量\n长按连续调整",
      .str_en_US = "Player: Up/Down\nUp raises volume\nDown lowers volume\nHold to adjust" },
    { .str_zh_CN = "播放页 中键\n短按暂停或继续\n双击收藏或取消\n长按打开播放操作",
      .str_en_US = "Player: center key\nTap: pause or resume\nDouble tap: favorite\nHold: playback menu" },
    { .str_zh_CN = "左右选 中键确认\n继续关闭菜单\n上级返回上一页\n熄屏只关闭屏幕",
      .str_en_US = "L/R, tap center\nStay closes menu\nBack to source\nOff: display only" },
    { .str_zh_CN = "播放范围\n全部文件夹是全卡\n包括根目录和子目录\n随机仅当前文件夹",
      .str_en_US = "Play scope\nAll Folders: all SD\nRoot and subfolders\nRandom: current only" },
    { .str_zh_CN = "单曲循环\n自然播完重复本曲\n手动切歌按范围\n收藏和歌单各自播放",
      .str_en_US = "Repeat One\nTrack repeats at end\nSkips use scope\nLists stay separate" },
};

static const wegui_string_t s_mp3_help_pages[] = {
    { .str_zh_CN = "MP3 最高320kbps\n采样最高48kHz\n输出16bit\n单声道或双声道",
      .str_en_US = "MP3 up to 320 kbps\nRate up to 48 kHz\n16-bit output\nMono or stereo" },
};

static const wegui_string_t s_flac_help_pages[] = {
    { .str_zh_CN = "FLAC 可变码率\n最高48kHz\n支持16/24bit源\n单声道或双声道",
      .str_en_US = "FLAC variable rate\nRate up to 48 kHz\n16/24-bit source\nMono or stereo" },
    { .str_zh_CN = "统一输出16bit\n最大块长4608\n需要歌曲采样总数",
      .str_en_US = "16-bit output\nMax block: 4608\nNeeds sample count" },
};

static const wegui_string_t s_wav_help_pages[] = {
    { .str_zh_CN = "WAV 仅支持PCM16\n采样最高96kHz\n最高3072kbps\n单声道或双声道",
      .str_en_US = "WAV PCM16 only\nRate up to 96 kHz\nUp to 3072 kbps\nMono or stereo" },
};

#endif

#if APP_USB_EN
static const wegui_string_t s_usb_help_pages[] = {
#if APP_USB_MSC_EN
    { .str_zh_CN = "读卡器\n连接电脑再开启\n开启时自动结束播放\n此时电脑访问SD卡",
      .str_en_US = "Card reader\nConnect PC to enable\nAuto-stops SD music\nPC can access SD" },
    { .str_zh_CN = "用完读卡器\n先在电脑安全弹出\n等设备恢复SD卡\n再浏览或播放",
      .str_en_US = "When finished:\nSafely eject on PC\nWait for the SD card\nThen browse or play" },
#endif
#if APP_USB_AUDIO_EN
    { .str_zh_CN = "USB声卡\n接电脑并关闭读卡器\n开启时自动结束播放\n在电脑选本机输出",
      .str_en_US = "USB audio\nPlug in, reader off\nAuto-stops SD music\nSelect Pebby on PC" },
    { .str_zh_CN = "耳机插本机耳机口\n声卡下一项播放声音\n设置与音乐共用\n关声卡可本地播放",
      .str_en_US = "Plug headphones here\nPlayback Sound below\nShared with Music\nTurn off for SD play" },
#endif
#if APP_USB_VCP_EN
    { .str_zh_CN = "虚拟串口\n供电脑查看日志\n使用USB数据线\n开启后在电脑连接",
      .str_en_US = "Serial console\nView logs on a PC\nUse a USB data cable\nEnable and open port" },
#endif
};
#endif

static const struct {
    menu_t *menu;
    const wegui_string_t *pages;
    uint8_t count;
} s_help[] = {
#define HELP_ENTRY(menu, pages) { &(menu), (pages), sizeof(pages) / sizeof((pages)[0]) }
    HELP_ENTRY(m_ebook_controls, s_ebook_controls_pages),
    HELP_ENTRY(m_ebook_format, s_ebook_format_pages),
    HELP_ENTRY(s_snake_help, s_snake_help_pages),
    HELP_ENTRY(s_tetris_help, s_tetris_help_pages),
    HELP_ENTRY(s_sokoban_help, s_sokoban_help_pages),
    HELP_ENTRY(s_2048_help, s_2048_help_pages),
    HELP_ENTRY(s_breakout_help, s_breakout_help_pages),
    HELP_ENTRY(s_clock_help, s_clock_help_pages),
#if APP_PLAYER_EN
    HELP_ENTRY(s_music_controls, s_music_controls_pages),
    HELP_ENTRY(m_music_info_mp3, s_mp3_help_pages),
    HELP_ENTRY(m_music_info_flac, s_flac_help_pages),
    HELP_ENTRY(m_music_info_wav, s_wav_help_pages),
#endif
#if APP_USB_EN
    HELP_ENTRY(s_usb_help, s_usb_help_pages),
#endif
#if APP_PLAYER_EN || APP_USB_AUDIO_EN
    HELP_ENTRY(s_eq_help, s_eq_help_pages),
#endif
#undef HELP_ENTRY
};

const wegui_string_t *app_ui_help_pages(menu_t *menu, uint8_t *count)
{
    for (uint8_t i = 0u; i < sizeof(s_help) / sizeof(s_help[0]); i++) {
        if (s_help[i].menu == menu) {
            *count = s_help[i].count;
            return s_help[i].pages;
        }
    }
    return NULL;
}

/* 语言 */

menu_t m_sys_language = {
    .fatherMenu = &m_system,
    .subMenu = &m_sys_language_zh,
#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    .nextMenu = &m_sys_auto_sleep,
#else
    .nextMenu = &m_sys_menu_loop,
#endif
    .titel =
        {
            .str_zh_CN = "语言/Language",
            .str_en_US = "Language",
        },
    .discribe =
        {
            .str_zh_CN = "语言/Language",
            .str_en_US = "Language",
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par = { .begin_fun = app_sys_language_begin },
};

#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
menu_t m_sys_auto_sleep = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_menu_loop,
    .titel = { .str_zh_CN = "熄屏后自动休眠", .str_en_US = "Sleep After Screen Off" },
    .discribe = { .str_zh_CN = "熄屏后自动休眠", .str_en_US = "Off Then Sleep" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = 0,
        .max = APP_UI_SCREEN_OFF_MAX_MINUTES,
        .step = 1,
        .pvalue = &g_app_screen_sleep_minutes,
        .Push_tip_func = app_ui_screen_edit_sleep,
        .End_tip_func = app_ui_screen_save_sleep,
        .tip_string = { .str_zh_CN = "分钟(0关闭)", .str_en_US = "Min (0=off)" },
    },
};
#endif

menu_t m_sys_language_zh = {
    .fatherMenu = &m_sys_language, // 父菜单
    .nextMenu = &m_sys_language_en,
    .titel =
        {
            .str_zh_CN = "中文",    // 中文标题
            .str_en_US = "中文", // 各语言名称固定使用自身文字
        },
    .discribe =
        {
            .str_zh_CN = "1.中文",    // 中文描述
            .str_en_US = "1.中文",
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_sys_lang_selected[APP_UI_LANGUAGE_ZH_CN],
            .Change_Value = app_sys_select_language_zh,
        },
};

menu_t m_sys_language_en = {
    .fatherMenu = &m_sys_language,
    .titel = { .str_zh_CN = "English", .str_en_US = "English" },
    .discribe = { .str_zh_CN = "2.English", .str_en_US = "2.English" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_sys_lang_selected[APP_UI_LANGUAGE_EN_US],
        .Change_Value = app_sys_select_language_en,
    },
};

/* 系统设置 */

static menu_t m_sys_model;
static menu_t m_sys_version;
static menu_t m_sys_author;
static menu_t m_sys_voltage;

menu_t m_system = {
    .fatherMenu = &m_main,
    .subMenu = &m_sys_model,
    .nextMenu = &m_sys_reboot,
    .titel =
        {
            .str_zh_CN = "系统设置",
            .str_en_US = "System Settings",
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "9.系统设置",
            .str_en_US = "9.Settings",
#else
            .str_zh_CN = "8.系统设置",
            .str_en_US = "8.Settings",
#endif
        },
    .menuType = mList, // 菜单类型
};

static menu_t m_sys_model = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_version,
    .titel = { .str_zh_CN = "型号", .str_en_US = "Model" },
    .discribe = { .str_zh_CN = "型号", .str_en_US = "Model" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_sys_model,
        .Tip_string = { .str_zh_CN = g_app_sys_model, .str_en_US = g_app_sys_model },
    },
};

static menu_t m_sys_version = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_author,
    .titel = { .str_zh_CN = "版本", .str_en_US = "Version" },
    .discribe = { .str_zh_CN = "版本", .str_en_US = "Version" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_sys_version,
        .Tip_string = { .str_zh_CN = g_app_sys_version, .str_en_US = g_app_sys_version },
    },
};

static menu_t m_sys_author = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_language,
    .titel = { .str_zh_CN = "作者", .str_en_US = "Author" },
    .discribe = { .str_zh_CN = "作者", .str_en_US = "Author" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = "零壹实验室",
        .Tip_string = { .str_zh_CN = "零壹实验室", .str_en_US = "ZeroOneLab" },
    },
};

menu_t m_sys_menu_loop = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_debug_win,
    .titel = { .str_zh_CN = "菜单循环", .str_en_US = "Menu Loop" },
    .discribe = { .str_zh_CN = "菜单循环", .str_en_US = "Menu Loop" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &wegui.setting.menu_loop_en,
        .Change_Value = app_sys_save_menu_loop,
    },
};

static menu_t m_sys_chip_uid = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_factory_reset,
    .titel = { .str_zh_CN = "芯片唯一ID", .str_en_US = "Chip UID" },
    .discribe = { .str_zh_CN = "芯片唯一ID", .str_en_US = "Chip UID" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_sys_show_chip_id },
};

static menu_t m_sys_chip_temp = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_chip_uid,
    .titel = { .str_zh_CN = "芯片温度", .str_en_US = "Chip Temp" },
    .discribe = { .str_zh_CN = "芯片温度", .str_en_US = "Chip Temp" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_sys_temp,
        .Tip_string = { .str_zh_CN = g_app_sys_temp, .str_en_US = g_app_sys_temp },
    },
};

static menu_t m_sys_battery = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_voltage,
    .titel = { .str_zh_CN = "电池电量", .str_en_US = "Battery Level" },
    .discribe = { .str_zh_CN = "电池电量", .str_en_US = "Battery" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_sys_show_battery,
        .Value_string = g_app_sys_battery,
    },
};

static menu_t m_sys_voltage = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_chip_temp,
    .titel = { .str_zh_CN = "电池电压", .str_en_US = "Battery Voltage" },
    .discribe = { .str_zh_CN = "电池电压", .str_en_US = "Voltage" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_sys_show_voltage,
        .Value_string = g_app_sys_voltage,
    },
};

static menu_t m_sys_uart_debug = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_battery,
    .titel = { .str_zh_CN = "串口调试", .str_en_US = "UART Debug" },
    .discribe = { .str_zh_CN = "串口调试", .str_en_US = "UART Debug" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_sys_uart_debug,
        .Change_Value = app_sys_uart_debug_change,
    },
};

menu_t m_sys_debug_win = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_uart_debug,
    .titel =
        {
            .str_zh_CN = "性能显示",
            .str_en_US = "Performance",
        },
    .discribe =
        {
            .str_zh_CN = "性能显示",
            .str_en_US = "Performance",
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &wegui.setting.debug_windows_en, // 复选框控制的数据指针
            .Change_Value = app_sys_performance_change,
        },
};

menu_t m_sys_factory_reset = {
    .fatherMenu = &m_system,
    .titel =
        {
            .str_zh_CN = "恢复出厂设置",
            .str_en_US = "Factory Reset",
        },
    .discribe =
        {
            .str_zh_CN = "恢复出厂设置",
            .str_en_US = "Factory Reset",
        },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = { .refresh_fun = app_sys_factory_reset_refresh },
};

/* 重启 */

menu_t m_sys_reboot = {
    .fatherMenu = &m_main,
    .subMenu = &m_sys_reboot_confirm,
    .titel =
        {
            .str_zh_CN = "重启",
            .str_en_US = "Reboot",
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "10.重启",
            .str_en_US = "10.Reboot",
#else
            .str_zh_CN = "9.重启",
            .str_en_US = "9.Reboot",
#endif
        },
    .menuType = mList,
};

menu_t m_sys_reboot_confirm = {
    .fatherMenu = &m_sys_reboot,
    .titel = { .str_zh_CN = "确认重启", .str_en_US = "Confirm Reboot" },
    .discribe = { .str_zh_CN = "1.确认重启", .str_en_US = "1.Confirm Reboot" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_sys_reboot },
};
