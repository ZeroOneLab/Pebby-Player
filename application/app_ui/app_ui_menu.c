#include "app_ui_menu.h"

#include "lcd_wegui_menu_mlist.h"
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

#define HELP_PAGE_CALLBACKS { .begin_fun = app_ui_help_begin, .refresh_fun = app_ui_help_refresh }
#define SHORT_LABEL(zh, en) .short_label = { .str_zh_CN = (zh), .str_en_US = (en) }

#if APP_PLAYER_EN || APP_USB_AUDIO_EN
/* 音乐、连接电脑和设置共用的音量与音效控件。 */
static menu_t s_play_sound_swap = {
    .titel = { .str_zh_CN = "声道互换", .str_en_US = "Swap Channels" },
    .discribe = { .str_zh_CN = "声道互换", .str_en_US = "Swap Channels" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_ui_audio_swap,
        .Change_Value = app_ui_audio_swap_change,
    },
};

static menu_t s_play_sound_mono = {
    .nextMenu = &s_play_sound_swap,
    .titel = { .str_zh_CN = "单声道", .str_en_US = "Mono" },
    .discribe = { .str_zh_CN = "单声道", .str_en_US = "Mono" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_ui_audio_mono,
        .Change_Value = app_ui_audio_mono_change,
    },
};

/* 音量模式和均衡器在进入时绑定返回目标，见 play_sound_begin。 */
static struct menu_t s_play_sound_eq;
static menu_t s_play_sound_stereo, s_play_sound_volume;

static menu_t s_eq_help = {
    .fatherMenu = &s_play_sound_eq,
    .titel = { .str_zh_CN = "操作说明", .str_en_US = "Help" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Help" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

static menu_t s_eq_save = {
    .discribe = { .str_zh_CN = "保存并启用", .str_en_US = "Save and Apply" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ui_audio_eq_save },
};

static menu_t s_eq_compare = {
    .nextMenu = &s_eq_save,
    .discribe = { .str_zh_CN = "对比上次", .str_en_US = "Compare Last" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_ui_audio_eq_side,
        .Press_func = app_ui_audio_eq_compare,
    },
};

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

static menu_t s_eq_high = EQ_BAND_SLIDER(&s_eq_compare, AUDIO_EQ_TREBLE, AUDIO_EQ_TREBLE_HZ, "高音", "Treble");
static menu_t s_eq_mid = EQ_BAND_SLIDER(&s_eq_high, AUDIO_EQ_MID, AUDIO_EQ_MID_HZ, "中音", "Mid");
static menu_t s_eq_low = EQ_BAND_SLIDER(&s_eq_mid, AUDIO_EQ_BASS, AUDIO_EQ_BASS_HZ, "低音", "Bass");
#undef EQ_BAND_SLIDER
#undef EQ_HZ_TEXT
#undef EQ_HZ_TEXT_IMPL

static menu_t s_eq_editor = {
    .fatherMenu = &s_play_sound_eq,
    .subMenu = &s_eq_low,
    .nextMenu = &s_eq_help,
    .titel = { .str_zh_CN = "编辑自定义", .str_en_US = "Edit Custom" },
    .discribe = { .str_zh_CN = "编辑自定义", .str_en_US = "Edit Custom" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_ui_audio_eq_begin, .quit_fun = app_ui_audio_eq_end },
};

static uint8_t s_eq_preset_enabled[APP_EQ_PRESET_COUNT];

static void eq_sync_presets(void)
{
    const app_eq_preset_t selected = app_settings_audio_eq_preset();

    for (unsigned i = 0u; i < APP_EQ_PRESET_COUNT; i++)
        s_eq_preset_enabled[i] = i == (unsigned)selected;
}

/* 方框切换后按实际生效的预设重新勾选，重复确认不会取消当前项。 */
#define EQ_PRESET_ITEM(name, next, preset, zh, en, short_zh, short_en) \
    static void name##_select(void) \
    { \
        app_ui_audio_eq_select_preset(preset); \
        eq_sync_presets(); \
    } \
    static menu_t name = { \
        .nextMenu = (next), \
        .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .menuType = wCheckBox, \
        .menuPar.wCheckBox_Par = { .radio = 1u, .pstr = &s_eq_preset_enabled[(preset)], \
                                   SHORT_LABEL(short_zh, short_en), \
                                   .Change_Value = name##_select }, \
    }

EQ_PRESET_ITEM(s_eq_custom, &s_eq_editor, APP_EQ_CUSTOM, "自定义", "Custom", "自定义", "Custom");
EQ_PRESET_ITEM(s_eq_soft, &s_eq_custom, APP_EQ_SOFT_TREBLE, "柔和高音", "Soft Treble", "柔和", "Soft");
EQ_PRESET_ITEM(s_eq_vocals, &s_eq_soft, APP_EQ_VOCALS, "人声突出", "Vocals", "人声", "Vocals");
EQ_PRESET_ITEM(s_eq_extra, &s_eq_vocals, APP_EQ_BASS_EXTRA, "超重低音", "Extra Bass", "超重低音", "Bass+");
EQ_PRESET_ITEM(s_eq_boost, &s_eq_extra, APP_EQ_BASS_BOOST, "重低音", "Bass Boost", "重低音", "Bass");
EQ_PRESET_ITEM(s_eq_flat, &s_eq_boost, APP_EQ_FLAT, "原始", "Flat", "原始", "Flat");
#undef EQ_PRESET_ITEM

static struct menu_t s_play_sound_eq = {
    .subMenu = &s_eq_flat,
    .nextMenu = &s_play_sound_stereo,
    .titel = { .str_zh_CN = "均衡器", .str_en_US = "Equalizer" },
    .discribe = { .str_zh_CN = "均衡器", .str_en_US = "Equalizer" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = eq_sync_presets, .show_selection = 1u },
};

static menu_t s_play_sound_stereo = {
    .nextMenu = &s_play_sound_volume,
    .titel = { .str_zh_CN = "立体声增强", .str_en_US = "Stereo Boost" },
    .discribe = { .str_zh_CN = "立体声增强", .str_en_US = "Stereo Boost" },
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

/* 重复点击或保存失败时恢复原选中项。 */
#define VOLUME_MODE_ITEM(name, next, mode, zh, en, short_zh, short_en) \
    static void name##_select(void) \
    { \
        app_ui_audio_select_volume_mode(mode); \
        volume_mode_sync(); \
    } \
    static menu_t name = { \
        .nextMenu = (next), \
        .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .menuType = wCheckBox, \
        .menuPar.wCheckBox_Par = { .radio = 1u, .pstr = &s_volume_mode_checked[(mode)], \
                                   SHORT_LABEL(short_zh, short_en), \
                                   .Change_Value = name##_select }, \
    }

VOLUME_MODE_ITEM(s_vol_hybrid, NULL, AUDIO_VOLUME_HYBRID, "混合调节", "Hybrid", "混合", "Mix");
VOLUME_MODE_ITEM(s_vol_digital, &s_vol_hybrid, AUDIO_VOLUME_DIGITAL, "数字调节", "Digital", "数字", "Dig");
VOLUME_MODE_ITEM(s_vol_analog, &s_vol_digital, AUDIO_VOLUME_ANALOG, "模拟调节", "Analog", "模拟", "Ana");

#undef VOLUME_MODE_ITEM

static struct menu_t s_play_sound_mode = {
    .subMenu = &s_vol_analog,
    .nextMenu = &s_play_sound_mono,
    .titel = { .str_zh_CN = "音量模式", .str_en_US = "Volume Mode" },
    .discribe = { .str_zh_CN = "音量模式", .str_en_US = "Volume Mode" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = volume_mode_sync, .show_selection = 1u },
};

static menu_t s_play_sound_volume = {
    .nextMenu = &s_play_sound_mode,
    .titel = { .str_zh_CN = "设备音量", .str_en_US = "Volume" },
    .discribe = { .str_zh_CN = "设备音量", .str_en_US = "Volume" },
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
    eq_sync_presets();
    volume_mode_sync();
    app_ui_audio_stereo_sync();
}

static menu_t s_sys_sound = {
    .fatherMenu = &m_system,
    .subMenu = &s_play_sound_eq,
    .nextMenu = &m_sys_language,
    .titel = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .discribe = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = play_sound_begin },
};
#endif

/* 按实际启用的入口排列图标。序号由列表生成，菜单名称只保留文字。 */
static const uint8_t s_main_icons[][22] = {
#if APP_PLAYER_EN
    {0x00, 0x00, 0x80, 0xFC, 0x0C, 0x0C, 0x0C, 0x86, 0xC6, 0xFE, 0x00,  /* 音乐 */
     0x00, 0x03, 0x03, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00},
#endif
    {0xFC, 0x02, 0x02, 0x02, 0x04, 0xFC, 0x04, 0x02, 0x02, 0x02, 0xFC,  /* 电子书 */
     0x01, 0x02, 0x02, 0x02, 0x02, 0x05, 0x02, 0x02, 0x02, 0x02, 0x01},
    {0xF0, 0x08, 0x24, 0x74, 0xA4, 0x84, 0x84, 0x44, 0x14, 0x08, 0xF0,  /* 游戏 */
     0x01, 0x02, 0x02, 0x01, 0x00, 0x00, 0x00, 0x01, 0x02, 0x02, 0x01},
    {0xF8, 0x04, 0x02, 0x01, 0x01, 0x3D, 0x21, 0x21, 0x02, 0x04, 0xF8,  /* 时钟 */
     0x00, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04, 0x04, 0x02, 0x01, 0x00},
    {0x00, 0xFE, 0x02, 0x1A, 0x02, 0x1A, 0x02, 0x1A, 0x04, 0xF8, 0x00,  /* SD 卡 */
     0x00, 0x03, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x03, 0x00},
#if APP_USB_EN
    {0xFE, 0x82, 0x82, 0x82, 0x82, 0x82, 0x82, 0x82, 0x82, 0x82, 0xFE,  /* 连接电脑 */
     0x00, 0x00, 0x00, 0x02, 0x02, 0x03, 0x02, 0x02, 0x00, 0x00, 0x00},
#endif
    {0x70, 0x54, 0x8E, 0x04, 0x73, 0x51, 0x73, 0x04, 0x8E, 0x54, 0x70,  /* 设置 */
     0x00, 0x01, 0x03, 0x01, 0x06, 0x04, 0x06, 0x01, 0x03, 0x01, 0x00},
};

#if APP_PLAYER_EN
void app_ui_draw_music_note(int16_t x, int16_t y)
{
    lcd_draw_bitmap(x, y, 11, 11, s_main_icons[0]);
}
#endif

static void main_menu_layout(wegui_list_row_t *row, uint8_t index, int16_t y, uint8_t draw_prefix)
{
    row->cursor_x = row->text_x - 1;
    if (!g_app_sys_menu_icons || !index || index > sizeof(s_main_icons) / sizeof(s_main_icons[0])) return;
    if (draw_prefix) lcd_draw_bitmap(row->text_x, y + 1, 11, 11, s_main_icons[index - 1u]);
    row->text_x += 15;
}

/* 主菜单 */
menu_t m_main = {
#if APP_PLAYER_EN
    .subMenu = &m_music,
#else
    .subMenu = &m_ebook,
#endif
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
    .menuPar.mList_Par = {
        .back_fun = app_clock_main_back,
        .layout_row = main_menu_layout,
    },
};

/* 电子书 */
menu_t m_ebook = {
    .fatherMenu = &m_main,
    .subMenu = &m_ebook_browse,
    .nextMenu = &m_games,
    .titel = { .str_zh_CN = "电子书", .str_en_US = "E-books" },
    .discribe = { .str_zh_CN = "电子书", .str_en_US = "E-books" },
    .menuType = mList,
};

/* 电子书浏览与音乐浏览互斥复用四个文件槽位。 */
menu_t m_ebook_browse = {
    .fatherMenu = &m_ebook,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_ebook_recent,
    .titel = { .str_zh_CN = "浏览书籍", .str_en_US = "Books" },
    .discribe = { .str_zh_CN = "浏览书籍", .str_en_US = "Browse Books" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_browser_begin,
        .loop_fun = app_ebook_ui_browser_loop,
        .quit_fun = app_ebook_ui_browser_quit,
        .file_icon = APP_STORAGE_FB_ICON,
    },
};

menu_t m_ebook_recent = {
    .fatherMenu = &m_ebook,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_ebook_controls,
    .titel = { .str_zh_CN = "最近阅读", .str_en_US = "Recent" },
    .discribe = { .str_zh_CN = "最近阅读", .str_en_US = "Recent Books" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_browser_begin,
        .loop_fun = app_ebook_ui_browser_loop,
        .quit_fun = app_ebook_ui_browser_quit,
        .file_icon = APP_STORAGE_FB_ICON,
    },
};

menu_t m_ebook_controls = {
    .fatherMenu = &m_ebook,
    .nextMenu = &m_ebook_format,
    .titel = { .str_zh_CN = "阅读操作", .str_en_US = "Reading" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_ebook_format = {
    .fatherMenu = &m_ebook,
    .titel = { .str_zh_CN = "书籍格式", .str_en_US = "Formats" },
    .discribe = { .str_zh_CN = "格式说明", .str_en_US = "Format Guide" },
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
    .nextMenu = &s_ebook_chapter_entry,
    .discribe = { .str_zh_CN = g_app_ebook_read_label, .str_en_US = g_app_ebook_read_label },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ebook_ui_continue },
};

static menu_t s_ebook_end = {
    .fatherMenu = &m_ebook_book,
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
    .nextMenu = &s_ebook_end,
    .fatherMenu = &m_ebook_book,
    .subMenu = &s_ebook_auto,
    .titel = { .str_zh_CN = "文本编码", .str_en_US = "Encoding" },
    .discribe = { .str_zh_CN = "文本编码", .str_en_US = "Encoding" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_ebook_ui_encoding_begin,
        .show_selection = 1u,
        .loop_fun = app_ebook_ui_book_loop,
    },
};

static menu_t s_ebook_auto = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf8,
    .discribe = { .str_zh_CN = "自动", .str_en_US = "Auto" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_ebook_encoding_selected[BOOK_AUTO], .Change_Value = app_ebook_ui_encoding_apply,
        SHORT_LABEL("自动", "Auto"),
    },
};

static menu_t s_ebook_utf8 = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_gbk,
    .discribe = { .str_zh_CN = "UTF-8", .str_en_US = "UTF-8" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_ebook_encoding_selected[BOOK_UTF8], .Change_Value = app_ebook_ui_encoding_apply,
        SHORT_LABEL("UTF-8", "UTF-8"),
    },
};

static menu_t s_ebook_gbk = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf16_le,
    .discribe = { .str_zh_CN = "GBK / GB2312", .str_en_US = "GBK / GB2312" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_ebook_encoding_selected[BOOK_GBK], .Change_Value = app_ebook_ui_encoding_apply,
        SHORT_LABEL("GBK", "GBK"),
    },
};

static menu_t s_ebook_utf16_le = {
    .fatherMenu = &s_ebook_encoding, .nextMenu = &s_ebook_utf16_be,
    .discribe = { .str_zh_CN = "UTF-16 LE", .str_en_US = "UTF-16 LE" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_ebook_encoding_selected[BOOK_UTF16_LE], .Change_Value = app_ebook_ui_encoding_apply,
        SHORT_LABEL("UTF-16LE", "UTF-16LE"),
    },
};

static menu_t s_ebook_utf16_be = {
    .fatherMenu = &s_ebook_encoding,
    .discribe = { .str_zh_CN = "UTF-16 BE", .str_en_US = "UTF-16 BE" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_ebook_encoding_selected[BOOK_UTF16_BE], .Change_Value = app_ebook_ui_encoding_apply,
        SHORT_LABEL("UTF-16BE", "UTF-16BE"),
    },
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

/* 游戏 */
menu_t m_games = {
    .fatherMenu = &m_main,
    .subMenu = &m_game_snake,
    .nextMenu = &m_clock,
    .titel = { .str_zh_CN = "游戏", .str_en_US = "Games" },
    .discribe = { .str_zh_CN = "游戏", .str_en_US = "Games" },
    .menuType = mList,
};

/* 危险操作先落在取消。每个入口只需要独立的下一行指针。 */
static void menu_cancel(void)
{
    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
}

#define CANCEL_ITEM(name, accept) \
    static menu_t name = { \
        .nextMenu = &(accept), \
        .discribe = { .str_zh_CN = "取消", .str_en_US = "Cancel" }, \
        .menuType = wMessage, .menuPar.wMessage_Par.Press_func = menu_cancel, \
    }

/* 消息控件在清除菜单内执行，当前菜单决定清除哪一款游戏的记录。 */
static menu_t s_game_clear_confirm = {
    .discribe = { .str_zh_CN = "确认清除", .str_en_US = "Confirm Clear" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ui_game_clear_records },
};

CANCEL_ITEM(s_game_cancel, s_game_clear_confirm);

#define GAME_HELP_ENTRY(name, parent, next, zh, en) \
    static menu_t name = { \
        .fatherMenu = &(parent), .nextMenu = (next), \
        .titel = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .discribe = { .str_zh_CN = "游戏说明", .str_en_US = "How to Play" }, \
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
    .discribe = { .str_zh_CN = "贪吃蛇", .str_en_US = "Snake" },
    .menuType = mList,
};

menu_t m_game_snake_play = {
    .fatherMenu = &m_game_snake,
    .nextMenu = &s_snake_help,
    .titel = { .str_zh_CN = "贪吃蛇", .str_en_US = "Snake" },
    .discribe = { .str_zh_CN = "开始游戏", .str_en_US = "Play" },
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
    .discribe = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_snake_clear = {
    .fatherMenu = &m_game_snake,
    .subMenu = &s_game_cancel,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear all?" },
    .discribe = { .str_zh_CN = "清除记录", .str_en_US = "Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_tetris = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_tetris_play,
    .nextMenu = &m_game_sokoban,
    .titel = { .str_zh_CN = "俄罗斯方块", .str_en_US = "Tetris" },
    .discribe = { .str_zh_CN = "俄罗斯方块", .str_en_US = "Tetris" },
    .menuType = mList,
    .menuPar.mList_Par.begin_fun = app_tetris_ui_direction_begin,
};

menu_t m_game_tetris_play = {
    .fatherMenu = &m_game_tetris,
    .nextMenu = &m_game_tetris_direction,
    .titel = { .str_zh_CN = "俄罗斯方块", .str_en_US = "Tetris" },
    .discribe = { .str_zh_CN = "开始游戏", .str_en_US = "Play" },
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
    .discribe = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_tetris_clear = {
    .fatherMenu = &m_game_tetris,
    .subMenu = &s_game_cancel,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear all?" },
    .discribe = { .str_zh_CN = "清除记录", .str_en_US = "Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_tetris_direction = {
    .nextMenu = &s_tetris_help,
    .fatherMenu = &m_game_tetris,
    .subMenu = &m_game_tetris_left,
    .titel = { .str_zh_CN = "屏幕方向", .str_en_US = "Orientation" },
    .discribe = { .str_zh_CN = "屏幕方向", .str_en_US = "Orientation" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_tetris_ui_direction_begin, .show_selection = 1u },
};

menu_t m_game_tetris_left = {
    .fatherMenu = &m_game_tetris_direction,
    .nextMenu = &m_game_tetris_right,
    .titel = { .str_zh_CN = "屏幕在左", .str_en_US = "Screen left" },
    .discribe = { .str_zh_CN = "屏幕在左", .str_en_US = "Screen left" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_tetris_direction_selected[APP_TETRIS_SCREEN_LEFT],
        SHORT_LABEL("左", "Left"),
        .Change_Value = app_tetris_ui_select_left,
    },
};

menu_t m_game_tetris_right = {
    .fatherMenu = &m_game_tetris_direction,
    .titel = { .str_zh_CN = "屏幕在右", .str_en_US = "Screen right" },
    .discribe = { .str_zh_CN = "屏幕在右", .str_en_US = "Screen right" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_tetris_direction_selected[APP_TETRIS_SCREEN_RIGHT],
        SHORT_LABEL("右", "Right"),
        .Change_Value = app_tetris_ui_select_right,
    },
};

menu_t m_game_sokoban = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_sokoban_play,
    .nextMenu = &m_game_2048,
    .titel = { .str_zh_CN = "推箱子", .str_en_US = "Sokoban" },
    .discribe = { .str_zh_CN = "推箱子", .str_en_US = "Sokoban" },
    .menuType = mList,
};

menu_t m_game_sokoban_play = {
    .fatherMenu = &m_game_sokoban,
    .nextMenu = &m_game_sokoban_levels,
    .titel = { .str_zh_CN = "推箱子", .str_en_US = "Sokoban" },
    .discribe = { .str_zh_CN = "开始游戏", .str_en_US = "Play" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_sokoban_ui_begin,
        .loop_fun = app_sokoban_ui_loop,
        .quit_fun = app_sokoban_ui_quit,
        .refresh_fun = app_sokoban_ui_refresh,
    },
};

menu_t m_game_sokoban_levels = {
    .nextMenu = &s_sokoban_help,
    .fatherMenu = &m_game_sokoban,
    .titel = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
    .discribe = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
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
    .discribe = { .str_zh_CN = "历史榜单", .str_en_US = "Best Moves" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_sokoban_clear = {
    .fatherMenu = &m_game_sokoban,
    .subMenu = &s_game_cancel,
    .titel = { .str_zh_CN = "清除进度?", .str_en_US = "Clear all?" },
    .discribe = { .str_zh_CN = "清除记录", .str_en_US = "Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_2048 = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_2048_play,
    .nextMenu = &m_game_breakout,
    .titel = { .str_zh_CN = "2048", .str_en_US = "2048" },
    .discribe = { .str_zh_CN = "2048", .str_en_US = "2048" },
    .menuType = mList,
};

menu_t m_game_breakout = {
    .fatherMenu = &m_games,
    .subMenu = &m_game_breakout_play,
    .titel = { .str_zh_CN = "打砖块", .str_en_US = "Breakout" },
    .discribe = { .str_zh_CN = "打砖块", .str_en_US = "Breakout" },
    .menuType = mList,
};

menu_t m_game_breakout_play = {
    .fatherMenu = &m_game_breakout,
    .nextMenu = &m_game_breakout_levels,
    .titel = { .str_zh_CN = "打砖块", .str_en_US = "Breakout" },
    .discribe = { .str_zh_CN = "开始游戏", .str_en_US = "Play" },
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
    .discribe = { .str_zh_CN = "历史榜单", .str_en_US = "Best Lives" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_breakout_clear = {
    .fatherMenu = &m_game_breakout,
    .subMenu = &s_game_cancel,
    .titel = { .str_zh_CN = "清除进度?", .str_en_US = "Clear all?" },
    .discribe = { .str_zh_CN = "清除记录", .str_en_US = "Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

menu_t m_game_breakout_levels = {
    .nextMenu = &s_breakout_help,
    .fatherMenu = &m_game_breakout,
    .titel = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
    .discribe = { .str_zh_CN = "选择关卡", .str_en_US = "Select level" },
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
    .discribe = { .str_zh_CN = "开始游戏", .str_en_US = "Play" },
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
    .discribe = { .str_zh_CN = "历史榜单", .str_en_US = "Top 5" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_ui_game_records_begin,
        .quit_fun = app_ui_game_records_quit,
        .refresh_fun = app_ui_game_records_refresh,
    },
};

menu_t m_game_2048_clear = {
    .fatherMenu = &m_game_2048,
    .subMenu = &s_game_cancel,
    .titel = { .str_zh_CN = "清除记录?", .str_en_US = "Clear all?" },
    .discribe = { .str_zh_CN = "清除记录", .str_en_US = "Clear Records" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = wegui_wait_key_release },
};

/* 时钟 */

static menu_t s_clock_help = {
    .fatherMenu = &m_clock,
    .titel = { .str_zh_CN = "时钟操作", .str_en_US = "Clock" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_clock = {
    .fatherMenu = &m_main,
    .subMenu = &m_clock_alarm,
    .nextMenu = &m_storage,
    .titel = { .str_zh_CN = "时钟", .str_en_US = "Clock" },
    .discribe = { .str_zh_CN = "时钟", .str_en_US = "Clock" },
    .menuType = mList,
};

#define CLOCK_FACE_CALLBACKS { .begin_fun = app_clock_begin, .loop_fun = app_clock_loop, \
                               .quit_fun = app_clock_quit, .refresh_fun = app_clock_refresh }

menu_t m_clock_show = {
    .fatherMenu = &m_clock,
    .nextMenu = &s_clock_help,
    .titel = { .str_zh_CN = "", .str_en_US = "" },
    .discribe = { .str_zh_CN = "时钟显示", .str_en_US = "Clock" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = CLOCK_FACE_CALLBACKS,
};

menu_t m_clock_time_settings = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_show,
    .titel = { .str_zh_CN = "时钟设置", .str_en_US = "Set Time" },
    .discribe = { .str_zh_CN = "时钟设置", .str_en_US = "Set Time" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = CLOCK_FACE_CALLBACKS,
};

menu_t m_clock_stopwatch = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_time_settings,
    .discribe = { .str_zh_CN = "秒表", .str_en_US = "Stopwatch" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_tools_begin,
        .refresh_fun = app_clock_tools_refresh,
    },
};

menu_t m_clock_countdown = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_stopwatch,
    .discribe = { .str_zh_CN = "倒计时", .str_en_US = "Countdown" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_tools_begin,
        .refresh_fun = app_clock_tools_refresh,
    },
};

menu_t m_clock_alarm = {
    .fatherMenu = &m_clock,
    .nextMenu = &m_clock_countdown,
    .titel = { .str_zh_CN = "亮屏闹钟", .str_en_US = "Light Alarm" },
    .discribe = { .str_zh_CN = "亮屏闹钟", .str_en_US = "Light Alarm" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = app_clock_alarm_begin,
        .refresh_fun = app_clock_alarm_refresh,
    },
};

/* 音乐 */

#if APP_PLAYER_EN
menu_t m_music = {
    .fatherMenu = &m_main,
    .subMenu = &m_music_browse,
    .nextMenu = &m_ebook,
    .titel =
        {
            .str_zh_CN = "音乐",
            .str_en_US = "Music",
        },
    .discribe =
        {
            .str_zh_CN = "音乐",
            .str_en_US = "Music",
        },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_player_ui_music_begin, .back_fun = app_player_ui_music_back },
};

menu_t m_music_browse = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_favorites,
    .titel =
        {
            .str_zh_CN = "浏览音乐",
            .str_en_US = "Music",
        },
    .discribe =
        {
            .str_zh_CN = "浏览音乐",
            .str_en_US = "Browse Music",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_browser_begin,
            .loop_fun = app_player_ui_browser_loop,
            .quit_fun = app_player_ui_browser_quit,
            .file_icon = APP_STORAGE_FB_ICON,
        },
};

static menu_t s_music_locate_track, s_music_controls;

menu_t m_music_now_playing = {
    .fatherMenu = &m_music,
    .nextMenu = &s_music_locate_track,
    .titel =
        {
            .str_zh_CN = "返回播放",
            .str_en_US = "Now Playing",
        },
    .discribe =
        {
            .str_zh_CN = "返回播放",
            .str_en_US = "Now Playing",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_now_playing,
        },
};

menu_t m_music_stop = {
    .fatherMenu = &m_music,
    .nextMenu = &m_music_listening_time,
    .titel =
        {
            .str_zh_CN = "结束播放",
            .str_en_US = "Stop",
        },
    .discribe =
        {
            .str_zh_CN = "结束播放",
            .str_en_US = "Stop",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_stop,
        },
};

struct menu_t m_music_settings = {
    .fatherMenu = &m_music,
    .subMenu = &m_music_mode,
    .nextMenu = &m_music_stop,
    .titel =
        {
            .str_zh_CN = "播放设置",
            .str_en_US = "Playback",
        },
    .discribe =
        {
            .str_zh_CN = "播放设置",
            .str_en_US = "Playback",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
            .loop_fun = app_player_ui_settings_loop,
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
            .str_zh_CN = "播放模式",
            .str_en_US = "Play Mode",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
            .show_selection = 1u,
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
            .str_zh_CN = "顺序播放",
            .str_en_US = "Sequential",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_SEQUENCE],
            SHORT_LABEL("顺序", "Seq"),
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_mode_directory = {
    .fatherMenu = &m_music_mode,
    .nextMenu = &m_music_mode_single,
    .titel =
        {
            .str_zh_CN = "循环播放",
            .str_en_US = "Repeat All",
        },
    .discribe =
        {
            .str_zh_CN = "循环播放",
            .str_en_US = "Repeat All",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_DIRECTORY_LOOP],
            SHORT_LABEL("循环", "Loop"),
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
            .str_zh_CN = "单曲循环",
            .str_en_US = "Repeat One",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_SINGLE_LOOP],
            SHORT_LABEL("单曲", "One"),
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
            .str_zh_CN = g_app_player_random_label,
            .str_en_US = g_app_player_random_label,
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_mode_selected[APP_PLAYER_MODE_RANDOM],
            SHORT_LABEL("随机", "Shuffle"),
            .Change_Value = app_player_ui_mode_change,
        },
};

menu_t m_music_scope = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_scope_folder,
    .nextMenu = &m_music_timer,
    .titel = { .str_zh_CN = "播放范围", .str_en_US = "Play Scope" },
    .discribe = { .str_zh_CN = "播放范围", .str_en_US = "Play Scope" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_settings_begin,
        .show_selection = 1u,
    },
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
            .str_zh_CN = "当前文件夹",
            .str_en_US = "Current Folder",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_scope_selected[APP_PLAYER_SCOPE_FOLDER],
            SHORT_LABEL("本目录", "Here"),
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
            .str_zh_CN = "全部文件夹",
            .str_en_US = "All Folders",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_player_scope_selected[APP_PLAYER_SCOPE_RECURSIVE],
            SHORT_LABEL("全卡", "All"),
            .Change_Value = app_player_ui_scope_change,
        },
};

static menu_t s_music_play_sound = {
    .fatherMenu = &m_music_settings,
    .subMenu = &s_play_sound_eq,
    .nextMenu = &m_music_display,
    .titel = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .discribe = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = play_sound_begin },
};

static menu_t s_lyrics;

menu_t m_music_display = {
    .fatherMenu = &m_music_settings,
    .subMenu = &s_lyrics,
    .titel = { .str_zh_CN = "播放显示", .str_en_US = "Player View" },
    .discribe = { .str_zh_CN = "播放显示", .str_en_US = "Player View" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_player_ui_settings_begin, .show_selection = 1u },
};

menu_t m_music_timer = {
    .nextMenu = &s_music_play_sound,
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_timer_remaining,
    .titel =
        {
            .str_zh_CN = "定时停止",
            .str_en_US = "Stop Timer",
        },
    .discribe =
        {
            .str_zh_CN = "定时停止",
            .str_en_US = "Stop Timer",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_timer_begin,
            .loop_fun = app_player_ui_timer_loop,
            .value_string = g_app_player_timer_text,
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
            .str_zh_CN = "剩余分钟",
            .str_en_US = "Minutes Left",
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
            .str_zh_CN = "到时播完本曲",
            .str_en_US = "Finish Track",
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
    .discribe = { .str_zh_CN = "停止后休眠", .str_en_US = "Sleep On Stop" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_timer_sleep,
        .Change_Value = app_ui_screen_save_timer_sleep,
    },
};
#endif

static menu_t m_music_scroll_title_pace, m_music_scroll_lyric_pace;

menu_t m_music_display_inline = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_lyric_offset,
    .discribe = { .str_zh_CN = g_app_player_inline_label, .str_en_US = g_app_player_inline_label },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_player_inline_selected,
        .Change_Value = app_player_ui_inline_change,
    },
};

#define DISPLAY_OPTION(name, next, index, zh, en, short_zh, short_en) \
    static menu_t name = { \
        .fatherMenu = &m_music_display, .nextMenu = &(next), \
        .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
        .menuType = wCheckBox, \
        .menuPar.wCheckBox_Par = { .radio = 1u, .pstr = &g_app_player_display_selected[index], \
                                   SHORT_LABEL(short_zh, short_en), \
                                   .Change_Value = app_player_ui_display_change }, \
    }

DISPLAY_OPTION(s_info_only, m_music_display_inline, 3, "仅曲目信息", "Track info only", "信息", "Info");
DISPLAY_OPTION(s_both, s_info_only, 2, "歌词+频谱", "Lyrics + bars", "双显", "Both");
DISPLAY_OPTION(s_spectrum, s_both, 1, "仅频谱", "Spectrum only", "频谱", "Bars");
DISPLAY_OPTION(s_lyrics, s_spectrum, 0, "仅歌词", "Lyrics only", "歌词", "LRC");
#undef DISPLAY_OPTION

static menu_t m_music_scroll_title_wait = {
    .fatherMenu = &m_music_display,
    .titel = { .str_zh_CN = "标题滚动等待", .str_en_US = "Title Wait" },
    .discribe = { .str_zh_CN = "标题滚动等待", .str_en_US = "Title Wait" },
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
    .nextMenu = &m_music_scroll_title_pace,
    .titel = { .str_zh_CN = "歌词滚动速度", .str_en_US = "Lyric Speed" },
    .discribe = { .str_zh_CN = "歌词滚动速度", .str_en_US = "Lyric Speed" },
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
    .nextMenu = &m_music_scroll_title_wait,
    .titel = { .str_zh_CN = "标题滚动速度", .str_en_US = "Title Speed" },
    .discribe = { .str_zh_CN = "标题滚动速度", .str_en_US = "Title Speed" },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par = {
        .min = APP_PLAYER_SCROLL_PACE_MIN_MS, .max = APP_PLAYER_SCROLL_PACE_MAX_MS, .step = 1,
        .pvalue = &g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_PACE],
        .End_tip_func = app_player_ui_settings_save,
        .tip_string = { .str_zh_CN = "标题 ms/px", .str_en_US = "Title ms/px" },
    },
};

menu_t m_music_lyric_offset = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_scroll_lyric_pace,
    .titel =
        {
            .str_zh_CN = "歌词偏移",
            .str_en_US = "Lyric Offset",
        },
    .discribe =
        {
            .str_zh_CN = "歌词偏移",
            .str_en_US = "Lyric Shift",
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
    .nextMenu = &s_music_controls,
    .titel =
        {
            .str_zh_CN = "累计听歌时间",
            .str_en_US = "Listening Time",
        },
    .discribe =
        {
            .str_zh_CN = "累计听歌时间",
            .str_en_US = "Listening Time",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_listening_time,
        },
};

static menu_t s_music_locate_track = {
    .nextMenu = &m_music_settings,
    .fatherMenu = &m_music,
    .titel = { .str_zh_CN = "所在文件夹", .str_en_US = "Show Folder" },
    .discribe = { .str_zh_CN = "所在文件夹", .str_en_US = "Show Folder" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_player_ui_reveal_current_track },
};

static menu_t s_music_controls = {
    .fatherMenu = &m_music,
    .nextMenu = &m_music_info,
    .titel = { .str_zh_CN = "按键说明", .str_en_US = "Controls" },
    .discribe = { .str_zh_CN = "按键说明", .str_en_US = "Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info = {
    .fatherMenu = &m_music,
    .subMenu = &m_music_info_mp3,
    .titel = { .str_zh_CN = "格式说明", .str_en_US = "Formats" },
    .discribe = { .str_zh_CN = "格式说明", .str_en_US = "Format Guide" },
    .menuType = mList,
};

menu_t m_music_info_mp3 = {
    .fatherMenu = &m_music_info,
    .nextMenu = &m_music_info_flac,
    .titel = { .str_zh_CN = "MP3", .str_en_US = "MP3" },
    .discribe = { .str_zh_CN = "MP3", .str_en_US = "MP3" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info_flac = {
    .fatherMenu = &m_music_info,
    .nextMenu = &m_music_info_wav,
    .titel = { .str_zh_CN = "FLAC", .str_en_US = "FLAC" },
    .discribe = { .str_zh_CN = "FLAC", .str_en_US = "FLAC" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_info_wav = {
    .fatherMenu = &m_music_info,
    .titel = { .str_zh_CN = "WAV", .str_en_US = "WAV" },
    .discribe = { .str_zh_CN = "WAV", .str_en_US = "WAV" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

menu_t m_music_favorites = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_playlists,
    .titel = { .str_zh_CN = "我的收藏", .str_en_US = "Favorites" },
    .discribe = { .str_zh_CN = "我的收藏", .str_en_US = "Favorites" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
        .file_icon = APP_STORAGE_FB_ICON,
    },
};

menu_t m_music_playlists = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_now_playing,
    .titel = { .str_zh_CN = "我的歌单", .str_en_US = "Playlists" },
    .discribe = { .str_zh_CN = "我的歌单", .str_en_US = "Playlists" },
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
    .titel = { .str_zh_CN = "歌单曲目", .str_en_US = "Tracks" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
        .file_icon = APP_STORAGE_FB_ICON,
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
        .file_icon = APP_STORAGE_FB_ICON,
    },
};

struct menu_t m_music_playlist_remove = {
    .fatherMenu = &m_music_playlist_tracks,
    .subMenu = APP_STORAGE_FB_ROOT,
    .titel = { .str_zh_CN = "移出歌曲", .str_en_US = "Remove" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .begin_fun = app_player_ui_browser_begin,
        .loop_fun = app_player_ui_browser_loop,
        .quit_fun = app_player_ui_browser_quit,
        .file_icon = APP_STORAGE_FB_ICON,
    },
};

static menu_t m_music_playlist_accept = {
    .fatherMenu = &m_music_playlist_confirm,
    .discribe = { .str_zh_CN = "确认删除", .str_en_US = "Confirm" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_player_ui_playlist_confirm },
};

CANCEL_ITEM(s_playlist_cancel, m_music_playlist_accept);

menu_t m_music_playlist_confirm = {
    .fatherMenu = &m_music_playlist_tracks,
    .subMenu = &s_playlist_cancel,
    .titel = { .str_zh_CN = "删除歌单？", .str_en_US = "Delete?" },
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

/* 显示与休眠 */

menu_t m_sys_display = {
    .fatherMenu = &m_system,
    .subMenu = &m_sys_brightness,
#if APP_PLAYER_EN || APP_USB_AUDIO_EN
    .nextMenu = &s_sys_sound,
#else
    .nextMenu = &m_sys_language,
#endif
    .titel = { .str_zh_CN = "显示与休眠", .str_en_US = "Display" },
    .discribe = { .str_zh_CN = "显示与休眠", .str_en_US = "Display & Sleep" },
    .menuType = mList,
    .menuPar.mList_Par.begin_fun = app_sys_display_begin,
};

/* 先列出时钟主页选项，再列出主菜单选项。各开关独立保存。 */
static menu_t s_ui_style;
static menu_t s_menu_icons = {
    .fatherMenu = &s_ui_style,
    .discribe = { .str_zh_CN = "主菜单图标", .str_en_US = "Menu icons" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { .pstr = &g_app_sys_menu_icons, .Change_Value = app_sys_save_menu_icons },
};
static menu_t s_menu_numbers = {
    .fatherMenu = &s_ui_style,
    .nextMenu = &s_menu_icons,
    .discribe = { .str_zh_CN = "菜单序号", .str_en_US = "Menu numbers" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { .pstr = &wegui.setting.menu_numbers_en, .Change_Value = app_sys_save_menu_numbers },
};
static menu_t s_home_key_icons = {
    .fatherMenu = &s_ui_style,
    .nextMenu = &s_menu_numbers,
    .discribe = { .str_zh_CN = "首页按键图标", .str_en_US = "Home key icons" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { .pstr = &g_app_sys_home_key_icons, .Change_Value = app_sys_save_home_key_icons },
};
static menu_t s_small_seconds = {
    .fatherMenu = &s_ui_style,
    .nextMenu = &s_home_key_icons,
    .discribe = { .str_zh_CN = "缩小秒钟", .str_en_US = "Small seconds" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = { .pstr = &g_app_sys_small_seconds, .Change_Value = app_sys_save_small_seconds },
};
static menu_t s_ui_style = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_dim_time,
    .subMenu = &s_small_seconds,
    .titel = { .str_zh_CN = "界面样式", .str_en_US = "Style" },
    .discribe = { .str_zh_CN = "界面样式", .str_en_US = "UI Style" },
    .menuType = mList,
};

menu_t m_sys_brightness = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &s_ui_style,
    .titel =
        {
            .str_zh_CN = "亮度",
            .str_en_US = "Brightness",
        },
    .discribe =
        {
            .str_zh_CN = "亮度 (%)",
            .str_en_US = "Brightness %",
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                                     // 整数最小值
        .max = 100,
        .pvalue = &g_app_brightness_percent,
            .Change_Value_func = &app_sys_set_brightness, // 值被修改 执行一次（实时预览）
            .End_tip_func = &app_sys_save_brightness,     // 确认退出 执行一次（保存）
            .tip_string =
                {
            .str_zh_CN = "亮度 (%)",
            .str_en_US = "Brightness %",
                },
        },
};

menu_t m_sys_dim_time = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_off_time,
    .titel =
        {
            .str_zh_CN = "自动调暗(分)",
            .str_en_US = "Dim (min)",
        },
    .discribe =
        {
        .str_zh_CN = "自动调暗(分)",
        .str_en_US = "Dim (min)",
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

static menu_t m_sys_manual_guard;

menu_t m_sys_off_time = {
    .fatherMenu = &m_sys_display,
#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    .nextMenu = &m_sys_auto_sleep,
#else
    .nextMenu = &m_sys_screen_off,
#endif
    .titel =
        {
            .str_zh_CN = "熄屏时间(分)",
            .str_en_US = "Off (min)",
        },
    .discribe =
        {
        .str_zh_CN = "熄屏时间(分)",
        .str_en_US = "Off (min)",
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
    .nextMenu = &m_sys_ui_fps,
    .titel =
        {
            .str_zh_CN = "屏幕帧率",
            .str_en_US = "Screen FPS",
        },
    .discribe =
        {
            .str_zh_CN = "屏幕帧率",
            .str_en_US = "Screen FPS",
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
    .titel =
        {
            .str_zh_CN = "动画帧率",
            .str_en_US = "UI FPS",
        },
    .discribe =
        {
            .str_zh_CN = "动画帧率",
            .str_en_US = "UI FPS",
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
    .nextMenu = &m_sys_manual_guard,
    .titel = { .str_zh_CN = "立即熄屏", .str_en_US = "Screen Off" },
    .discribe = { .str_zh_CN = "立即熄屏", .str_en_US = "Screen Off" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_ui_screen_off_now },
};

menu_t m_sys_wake = {
    .fatherMenu = &m_sys_display,
    .subMenu = &m_sys_wake_low,
    .nextMenu = &m_sys_screen_light,
    .titel = { .str_zh_CN = "事件亮屏", .str_en_US = "Event Wake" },
    .discribe = { .str_zh_CN = "事件亮屏", .str_en_US = "Event Wake" },
    .menuType = mList,
};

static menu_t m_sys_manual_guard = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_wake,
    .titel = { .str_zh_CN = "手动熄屏锁键", .str_en_US = "Manual Lock" },
    .discribe = { .str_zh_CN = "手动熄屏锁键", .str_en_US = "Manual off lock" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_manual_guard,
        .Change_Value = app_ui_screen_save_manual_guard,
    },
};

menu_t m_sys_screen_light = {
    .nextMenu = &m_sys_screen_fps,
    .fatherMenu = &m_sys_display,
    .discribe = { .str_zh_CN = "屏幕照明", .str_en_US = "Screen Light" },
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
    .discribe = { .str_zh_CN = "低电量20%", .str_en_US = "Battery 20%" },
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
    .discribe = { .str_zh_CN = "外部供电", .str_en_US = "External Power" },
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
    .discribe = { .str_zh_CN = "播放失败", .str_en_US = "Playback Error" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_player,
        .Change_Value = app_ui_screen_save_wake_player,
    },
};

menu_t m_sys_wake_sd = {
    .fatherMenu = &m_sys_wake,
    .titel = { .str_zh_CN = "SD卡插拔", .str_en_US = "SD Card" },
    .discribe = { .str_zh_CN = "SD卡插拔", .str_en_US = "SD Card" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_screen_wake_sd,
        .Change_Value = app_ui_screen_save_wake_sd,
    },
};

/* SD 卡 */

#if APP_USB_MSC_EN
/* 从 SD 卡也能找到读卡器。状态和预检与连接电脑页共用。 */
static menu_t s_sd_reader = {
    .fatherMenu = &m_storage,
    .nextMenu = &m_storage_sd_stat,
    .discribe = { .str_zh_CN = g_app_storage_reader_label, .str_en_US = g_app_storage_reader_label },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_usb_on,
        .Change_Value = app_storage_set_usb_mode,
    },
};
#define SD_FIRST_CONTROL (&s_sd_reader)
#else
#define SD_FIRST_CONTROL (&m_storage_sd_stat)
#endif

#if WEGUI_FB_EN
static menu_t m_storage_browse = {
    .fatherMenu = &m_storage,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = SD_FIRST_CONTROL,
    .titel = { .str_zh_CN = "文件浏览", .str_en_US = "Browse" },
    .discribe = { .str_zh_CN = "文件浏览", .str_en_US = "Browse Files" },
    .menuType = mList,
    .menuPar.mList_Par = {
        .loop_fun = app_storage_browse_loop,
        .quit_fun = app_storage_browse_quit,
        .file_icon = APP_STORAGE_FB_ICON,
    },
};
#endif

menu_t m_storage = {
    .fatherMenu = &m_main,
#if WEGUI_FB_EN
    .subMenu = &m_storage_browse,
#else
    .subMenu = SD_FIRST_CONTROL,
#endif
#if APP_USB_EN
    .nextMenu = &m_usb,
#else
    .nextMenu = &m_system,
#endif
    .titel = { .str_zh_CN = "SD卡", .str_en_US = "SD Card" },
    .discribe = { .str_zh_CN = "SD卡", .str_en_US = "SD Card" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_storage_begin, .loop_fun = app_storage_loop },
};
#undef SD_FIRST_CONTROL

menu_t m_storage_sd_stat = {
    .fatherMenu = &m_storage,
    .nextMenu = &m_storage_sd_free,
    .titel =
        {
            .str_zh_CN = "卡状态",
            .str_en_US = "SD Status",
        },
    .discribe =
        {
            .str_zh_CN = "卡状态",
            .str_en_US = "Card",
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
    .titel = { .str_zh_CN = "总容量", .str_en_US = "Total Capacity" },
    .discribe = { .str_zh_CN = "总容量", .str_en_US = "Total" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_storage_show_capacity,
        .Value_string = g_app_storage_sd_total,
    },
};

menu_t m_storage_sd_free = {
    .nextMenu = &m_storage_sd_capacity,
    .fatherMenu = &m_storage,
    .titel = { .str_zh_CN = "可用空间", .str_en_US = "Free Space" },
    .discribe = { .str_zh_CN = "可用空间", .str_en_US = "Free" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_storage_show_capacity,
        .Value_string = g_app_storage_sd_free,
    },
};

/* 连接电脑。虚拟串口独立于系统调试页的硬件串口。 */
#if APP_USB_EN
static menu_t s_usb_help = {
    .fatherMenu = &m_usb,
    .titel = { .str_zh_CN = "USB操作", .str_en_US = "USB" },
    .discribe = { .str_zh_CN = "操作说明", .str_en_US = "Controls" },
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = HELP_PAGE_CALLBACKS,
};

#if APP_USB_VCP_EN
menu_t m_usb_cdc = {
    .fatherMenu = &m_usb,
    .nextMenu = &s_usb_help,
    .discribe = { .str_zh_CN = "虚拟串口", .str_en_US = "Serial Console" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_cdc_on,
        .Change_Value = app_storage_set_cdc_mode,
    },
};
#define USB_AFTER_AUDIO (&m_usb_cdc)
#else
#define USB_AFTER_AUDIO (&s_usb_help)
#endif

#if APP_USB_AUDIO_EN
static menu_t s_usb_play_sound = {
    .fatherMenu = &m_usb_audio,
    .subMenu = &s_play_sound_eq,
    .titel = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .discribe = { .str_zh_CN = "音量与音效", .str_en_US = "Sound" },
    .menuType = mList,
    .menuPar.mList_Par.begin_fun = play_sound_begin,
};

static menu_t s_usb_audio_auto = {
    .fatherMenu = &m_usb_audio,
    .nextMenu = &s_usb_play_sound,
    .discribe = { .str_zh_CN = "连接时自动开启", .str_en_US = "Auto on connect" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_audio_auto,
        .Change_Value = app_storage_set_audio_auto,
    },
};

static menu_t s_usb_audio_enable = {
    .fatherMenu = &m_usb_audio,
    .nextMenu = &s_usb_audio_auto,
    .discribe = { .str_zh_CN = g_app_storage_audio_label, .str_en_US = g_app_storage_audio_label },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_audio_on,
        .Change_Value = app_storage_set_audio_mode,
    },
};

menu_t m_usb_audio = {
    .fatherMenu = &m_usb,
    .subMenu = &s_usb_audio_enable,
    .nextMenu = USB_AFTER_AUDIO,
    .titel = { .str_zh_CN = "声卡", .str_en_US = "Sound Card" },
    .discribe = { .str_zh_CN = "声卡", .str_en_US = "Sound Card" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_storage_begin, .loop_fun = app_storage_loop },
};
#endif

#if APP_USB_MSC_EN
menu_t m_storage_sd_reader = {
    .fatherMenu = &m_usb,
#if APP_USB_AUDIO_EN
    .nextMenu = &m_usb_audio,
#else
    .nextMenu = USB_AFTER_AUDIO,
#endif
    .discribe = { .str_zh_CN = g_app_storage_reader_label, .str_en_US = g_app_storage_reader_label },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_storage_usb_on,
        .Change_Value = app_storage_set_usb_mode,
    },
};
#endif

menu_t m_usb = {
    .fatherMenu = &m_main,
#if APP_USB_MSC_EN
    .subMenu = &m_storage_sd_reader,
#elif APP_USB_AUDIO_EN
    .subMenu = &m_usb_audio,
#else
    .subMenu = USB_AFTER_AUDIO,
#endif
    .nextMenu = &m_system,
    .titel = { .str_zh_CN = "连接电脑", .str_en_US = "USB" },
    .discribe = { .str_zh_CN = "连接电脑", .str_en_US = "Connect to PC" },
    .menuType = mList,
    .menuPar.mList_Par = { .begin_fun = app_storage_begin, .loop_fun = app_storage_loop },
};
#undef USB_AFTER_AUDIO
#endif /* APP_USB_EN */

/* 每个画面最多四行。中英文独立断行，说明内容存放在片内 Flash。 */
#if APP_PLAYER_EN || APP_USB_AUDIO_EN
static const wegui_string_t s_eq_help_pages[] = {
    { .str_zh_CN = "低音听底鼓和贝斯\n中音听人声和吉他\n高音听镲片和齿音\n频率标的是参考点",
      .str_en_US = "Low shapes the kick\nMid shapes vocals\nHigh shapes cymbals\nHz marks each band" },
    { .str_zh_CN = "每段 -10 到 +10 dB\n中键或右键调节\n左右调整并试听\n中键或上键返回",
      .str_en_US = "-10 to +10 dB/band\nOK or Right to edit\nLeft/right to adjust\nOK or Up to return" },
    { .str_zh_CN = "对比上次切换试听\nA 上次自定义\nB 当前编辑值\n开机时 A 为零",
      .str_en_US = "Compare Last\nA Last custom EQ\nB Current edits\nA starts flat" },
    { .str_zh_CN = "选择保存并启用\n保存 B 为自定义\n在编辑列表按左键\n取消并恢复原音效",
      .str_en_US = "Save and Apply\nSaves B as Custom\nLeft from edit list\ncancels changes" },
    { .str_zh_CN = "增强前先降电平\n给峰值预留余量\n整首可能变小\n同音量比较音色",
      .str_en_US = "Boost lowers preamp\nLeaves peak headroom\nMay sound quieter\nMatch volume to test" },
};
#endif

static const wegui_string_t s_ebook_controls_pages[] = {
    { .str_zh_CN = "上/左键翻上一页\n下/右键翻下一页\n浏览书籍可选文本\n最近阅读可续读",
      .str_en_US = "Up/Left: prev page\nDown/Right: next\nBrowse to pick a TXT\nRecent Books resumes" },
    { .str_zh_CN = "短按中键保存进度\n长按中键打开操作\n上键看书籍信息\n下键回书籍菜单",
      .str_en_US = "Tap OK to save\nHold OK for actions\nUp for book info\nDown for book menu" },
    { .str_zh_CN = "左右选择 中键确认\n可回列表或选章节\n更多里可按百分比\n左右调 中键确认",
      .str_en_US = "L/R pick, OK select\nList or chapters\nMore has Go to %\nL/R edit, OK set" },
    { .str_zh_CN = "章节按标题识别\n首次使用建立索引\n同时统计非空白字\n按任意键取消",
      .str_en_US = "Chapters by heading\nFirst use builds an\nindex + text count\nAny key cancels" },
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
    { .str_zh_CN = "开始游戏进上次关卡\n首次从第1关开始\n上下选关\n中键或右键开始",
      .str_en_US = "Play: last level\nFirst play: level 1\nUp/Down pick level\nOK or Right to play" },
    { .str_zh_CN = "左右长按移动挡板\n短按中键发球\n发球前长按可暂停",
      .str_en_US = "Hold L/R to move\nTap center to serve\nHold before serving\nto pause" },
    { .str_zh_CN = "实心砖可以击碎\n空心挡墙打不碎\n清掉实心砖过关\n落球损失一条命",
      .str_en_US = "Solid bricks break\nHollow walls remain\nClear solids to win\nMiss: lose one life" },
    { .str_zh_CN = "每关有3条命\n用完即结束\n打球时中键暂停\n结束后可回看棋盘",
      .str_en_US = "3 lives per level\nLose all to end play\nCenter pauses play\nReview final board" },
    { .str_zh_CN = "每块实心砖加10分\n通关后保存记录\n选关可看最佳命数\n清除记录重置进度",
      .str_en_US = "10 points per brick\nWin to save a record\nBest lives on select\nClear erases saves" },
};

static const wegui_string_t s_clock_help_pages[] = {
    { .str_zh_CN = "首页右键进主菜单\n左键调时 先调小时\n上下调整 右键换项\n中键保存 左键取消",
      .str_en_US = "Home: R opens menu\nL sets hours first\nUp/Down edit, R next\nOK saves, L cancels" },
#if APP_AUDIO_EN
#if APP_PLAYER_EN
    { .str_zh_CN = "首页短按中键进音乐\n长按中键回播放页\n上键加音量\n下键减音量",
      .str_en_US = "Tap OK for Music\nHold OK for player\nUp: volume up\nDown: volume down" },
#else
    { .str_zh_CN = "时钟首页\n上键加音量\n下键减音量",
      .str_en_US = "Clock face\nUp: volume up\nDown: volume down" },
#endif
#endif
    { .str_zh_CN = "秒表\n中键开始或暂停\n再按继续计时\n暂停后右键清零",
      .str_en_US = "Stopwatch\nOK starts or pauses\nTap again to resume\nPause then R resets" },
    { .str_zh_CN = "倒计时\n上下选时间 右编辑\n中键开始或暂停\n到点亮屏提醒",
      .str_en_US = "Countdown\nUp/Down: choose time\nR edits / OK starts\nScreen lights at end" },
    { .str_zh_CN = "亮屏闹钟\n右键编辑 中键开关\n编辑时右键换时分\n中键保存 到点亮屏",
      .str_en_US = "Visual alarm\nR edit / OK toggle\nR switches H/M\nOK saves; light only" },
};

#if APP_PLAYER_EN
static const wegui_string_t s_music_controls_pages[] = {
    { .str_zh_CN = "浏览音乐\n上下选择文件\n中键或右键打开\n左键返回上一级",
      .str_en_US = "Browse Music\nUp/Down select\nOK or Right opens\nLeft goes back" },
    { .str_zh_CN = "左短按上一曲\n右短按下一曲\n长按预览快退快进\n松开后跳到预览处",
      .str_en_US = "Tap L: previous song\nTap R: next song\nHold L/R: seek\nRelease to jump" },
    { .str_zh_CN = "播放页 上下键\n上键加音量\n下键减音量\n长按连续调整",
      .str_en_US = "Player: Up/Down\nUp raises volume\nDown lowers volume\nHold to adjust" },
    { .str_zh_CN = "播放页 中键\n短按暂停或继续\n双击收藏或取消\n长按打开播放操作",
      .str_en_US = "Player: center key\nTap: pause or resume\nDouble tap: favorite\nHold: playback menu" },
    { .str_zh_CN = "左右选 中键确认\n返回后可继续听歌\n上键查看曲目信息\n下键进入播放设置",
      .str_en_US = "L/R pick, OK select\nBack keeps playing\nUp: track info\nDown: settings" },
    { .str_zh_CN = "在收藏或歌单内\n长按中键移出歌曲\n保留原文件\n删除歌单也不删歌",
      .str_en_US = "Favorites and lists\nHold OK to remove\nFiles stay on SD\neven if list deleted" },
    { .str_zh_CN = "随机也按范围选歌\n左键最多回看三首\n右键沿原顺序前进\n到最新后再随机",
      .str_en_US = "Shuffle uses scope\nLeft: back up to 3\nRight: go forward\nThen shuffle again" },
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
    { .str_zh_CN = "读卡器\n连接电脑或手机\n手机请先开启OTG\n播放中需确认停播",
      .str_en_US = "Card reader\nConnect PC or phone\nEnable OTG on phone\nConfirm to stop play" },
    { .str_zh_CN = "用完读卡器\n请先安全弹出\n等设备恢复SD卡\n再浏览或播放",
      .str_en_US = "After use\nEject safely first\nWait for the SD card\nThen browse or play" },
#endif
#if APP_USB_AUDIO_EN
    { .str_zh_CN = "连接电脑后启用声卡\n在电脑选本机输出\n耳机插本机耳机口\n音量与音效共用",
      .str_en_US = "PC: enable USB audio\nSelect Pebby output\nUse headphone jack\nShared sound options" },
    { .str_zh_CN = "连接时自动开启\n下次接电脑生效\n播放或读卡时跳过\n手动关闭只管本次",
      .str_en_US = "Auto on connect\nNext PC connection\nSkips music/reader\nOff for this session" },
#endif
#if APP_USB_VCP_EN
    { .str_zh_CN = "虚拟串口\n供电脑查看日志\n读卡时暂停串口\n退出读卡器后恢复",
      .str_en_US = "Serial console\nView logs on a PC\nPaused while reading\nResumes after eject" },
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
    .nextMenu = &m_sys_menu_loop,
    .titel =
        {
            .str_zh_CN = "语言",
            .str_en_US = "Language",
        },
    .discribe =
        {
            .str_zh_CN = "语言/Lang.",
            .str_en_US = "Language",
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par = { .begin_fun = app_sys_language_begin, .show_selection = 1u },
};

#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
menu_t m_sys_auto_sleep = {
    .fatherMenu = &m_sys_display,
    .nextMenu = &m_sys_screen_off,
    .titel = { .str_zh_CN = "无操作休眠", .str_en_US = "Idle Sleep" },
    .discribe = { .str_zh_CN = "无操作休眠(分)", .str_en_US = "Sleep (min)" },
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
            .str_zh_CN = "中文",    // 中文描述
            .str_en_US = "中文",
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .radio = 1u, .pstr = &g_app_sys_lang_selected[APP_UI_LANGUAGE_ZH_CN],
            SHORT_LABEL("中文", "中文"),
            .Change_Value = app_sys_select_language_zh,
        },
};

menu_t m_sys_language_en = {
    .fatherMenu = &m_sys_language,
    .titel = { .str_zh_CN = "English", .str_en_US = "English" },
    .discribe = { .str_zh_CN = "English", .str_en_US = "English" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .radio = 1u, .pstr = &g_app_sys_lang_selected[APP_UI_LANGUAGE_EN_US],
        SHORT_LABEL("EN", "English"),
        .Change_Value = app_sys_select_language_en,
    },
};

/* 系统设置 */

static menu_t m_sys_author, m_sys_voltage, m_sys_battery, m_sys_chip_temp;

menu_t m_system = {
    .fatherMenu = &m_main,
    .subMenu = &m_sys_display,
    .titel = { .str_zh_CN = "设置", .str_en_US = "Settings" },
    .discribe = { .str_zh_CN = "设置", .str_en_US = "Settings" },
    .menuType = mList,
};

static menu_t s_debug = {
    .fatherMenu = &m_system,
    .subMenu = &m_sys_debug_win,
    .nextMenu = &m_sys_reboot,
    .titel = { .str_zh_CN = "调试选项", .str_en_US = "Debug" },
    .discribe = { .str_zh_CN = "调试选项", .str_en_US = "Debug" },
    .menuType = mList,
};

menu_t m_sys_device = {
    .fatherMenu = &m_system,
    .subMenu = &m_sys_version,
    .nextMenu = &s_debug,
    .titel = { .str_zh_CN = "设备信息", .str_en_US = "Device Info" },
    .discribe = { .str_zh_CN = "设备信息", .str_en_US = "Device Info" },
    .menuType = mList,
};

menu_t m_sys_model = {
    .fatherMenu = &m_sys_device,
    .nextMenu = &m_sys_battery,
    .titel = { .str_zh_CN = "型号", .str_en_US = "Model" },
    .discribe = { .str_zh_CN = "型号", .str_en_US = "Model" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_sys_model,
        .Tip_string = { .str_zh_CN = g_app_sys_model, .str_en_US = g_app_sys_model },
    },
};

static menu_t m_sys_author = {
    .fatherMenu = &m_sys_device,
    .nextMenu = &m_project_resources,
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
    .nextMenu = &m_sys_device,
    .titel = { .str_zh_CN = "菜单循环", .str_en_US = "Menu Loop" },
    .discribe = { .str_zh_CN = "菜单循环", .str_en_US = "Menu Loop" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &wegui.setting.menu_loop_en,
        .Change_Value = app_sys_save_menu_loop,
    },
};

static menu_t m_sys_chip_uid = {
    .fatherMenu = &s_debug,
    .titel = { .str_zh_CN = "芯片唯一ID", .str_en_US = "Chip UID" },
    .discribe = { .str_zh_CN = "芯片唯一ID", .str_en_US = "Chip UID" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_sys_show_chip_id },
};

static menu_t m_sys_chip_temp = {
    .fatherMenu = &s_debug,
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
    .fatherMenu = &m_sys_device,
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
    .fatherMenu = &m_sys_device,
    .nextMenu = &m_sys_author,
    .titel = { .str_zh_CN = "系统电压", .str_en_US = "SYS Voltage" },
    .discribe = { .str_zh_CN = "系统电压", .str_en_US = "Voltage" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Press_func = app_sys_show_voltage,
        .Value_string = g_app_sys_voltage,
    },
};

static menu_t m_sys_uart_debug = {
    .fatherMenu = &s_debug,
    .nextMenu = &m_sys_chip_temp,
    .titel = { .str_zh_CN = "串口调试", .str_en_US = "UART Debug" },
    .discribe = { .str_zh_CN = "串口调试", .str_en_US = "UART Debug" },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par = {
        .pstr = &g_app_sys_uart_debug,
        .Change_Value = app_sys_uart_debug_change,
    },
};

menu_t m_sys_debug_win = {
    .fatherMenu = &s_debug,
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
    .menuPar.mPorgram_Par = { .begin_fun = app_sys_factory_reset_begin, .refresh_fun = app_sys_factory_reset_refresh },
};

/* 重启 */

CANCEL_ITEM(s_reboot_cancel, m_sys_reboot_confirm);
#undef CANCEL_ITEM

menu_t m_sys_reboot = {
    .fatherMenu = &m_system,
    .subMenu = &s_reboot_cancel,
    .nextMenu = &m_sys_factory_reset,
    .titel = { .str_zh_CN = "重启", .str_en_US = "Reboot" },
    .discribe = { .str_zh_CN = "重启", .str_en_US = "Reboot" },
    .menuType = mList,
};

menu_t m_sys_reboot_confirm = {
    .fatherMenu = &m_sys_reboot,
    .titel = { .str_zh_CN = "确认重启", .str_en_US = "Confirm Reboot" },
    .discribe = { .str_zh_CN = "确认重启", .str_en_US = "Confirm Reboot" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = { .Press_func = app_sys_reboot },
};
