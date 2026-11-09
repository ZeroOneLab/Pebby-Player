#include "app_ui_menu.h"

#include "app_ui_clock.h"
#include "app_ui_storage.h"
#include "app_ui_system.h"
#include "app_config.h"
#if APP_PLAYER_EN
#include "app_ui_player.h"
#endif

/* ================================================================
 *  主菜单
 * ================================================================ */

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
};

/* ================================================================
 *  时钟
 * ================================================================ */

// 时钟标题（进入即显示时钟页）
menu_t m_clock = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_clock_show, //(首个)子菜单
#if APP_PLAYER_EN
    .nextMenu = &m_music,
#else
    .nextMenu = &m_storage,
#endif
    .titel =
        {
            .str_zh_CN = "时钟",  // 中文标题
            .str_en_US = "Clock", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.时钟",  // 中文描述
            .str_en_US = "1.Clock", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 时钟显示（自绘页面，同时是开机首页）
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
            .str_en_US = "1.Clock Display", // 英文描述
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

// 时间设置
menu_t m_clock_time_settings = {
    .fatherMenu = &m_clock,                 // 父菜单
    .subMenu = &m_clock_time_settings_year, //(首个)子菜单
    .titel =
        {
            .str_zh_CN = "时间设置",      // 中文标题
            .str_en_US = "Time Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.时间设置",      // 中文描述
            .str_en_US = "2.Time Settings", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 年份
menu_t m_clock_time_settings_year = {
    .fatherMenu = &m_clock_time_settings,     // 父菜单
    .nextMenu = &m_clock_time_settings_month, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "年份设置",      // 中文标题
            .str_en_US = "Year Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.年份设置",      // 中文描述
            .str_en_US = "1.Year Settings", // 英文描述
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

// 月份
menu_t m_clock_time_settings_month = {
    .fatherMenu = &m_clock_time_settings,   // 父菜单
    .nextMenu = &m_clock_time_settings_day, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "月份设置",       // 中文标题
            .str_en_US = "Month Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.月份设置",       // 中文描述
            .str_en_US = "2.Month Settings", // 英文描述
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

// 日期
menu_t m_clock_time_settings_day = {
    .fatherMenu = &m_clock_time_settings,    // 父菜单
    .nextMenu = &m_clock_time_settings_hour, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "日期设置",     // 中文标题
            .str_en_US = "Day Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.日期设置",     // 中文描述
            .str_en_US = "3.Day Settings", // 英文描述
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

// 小时
menu_t m_clock_time_settings_hour = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .nextMenu = &m_clock_time_settings_minute, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "小时设置",      // 中文标题
            .str_en_US = "Hour Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.小时设置",      // 中文描述
            .str_en_US = "4.Hour Settings", // 英文描述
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

// 分钟
menu_t m_clock_time_settings_minute = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .nextMenu = &m_clock_time_settings_second, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "分钟设置",        // 中文标题
            .str_en_US = "Minute Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "5.分钟设置",        // 中文描述
            .str_en_US = "5.Minute Settings", // 英文描述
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

// 秒
menu_t m_clock_time_settings_second = {
    .fatherMenu = &m_clock_time_settings, // 父菜单
    .titel =
        {
            .str_zh_CN = "秒数设置",        // 中文标题
            .str_en_US = "Second Settings", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "6.秒数设置",        // 中文描述
            .str_en_US = "6.Second Settings", // 英文描述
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

/* ================================================================
 *  音乐播放器
 * ================================================================ */

#if APP_PLAYER_EN
menu_t m_music = {
    .fatherMenu = &m_main,
    .subMenu = &m_music_browse,
    .nextMenu = &m_storage,
    .titel =
        {
            .str_zh_CN = "音乐播放器",
            .str_en_US = "Music Player",
        },
    .discribe =
        {
            .str_zh_CN = "2.音乐播放器",
            .str_en_US = "2.Music Player",
        },
    .menuType = mList,
};

menu_t m_music_browse = {
    .fatherMenu = &m_music,
    .subMenu = APP_STORAGE_FB_ROOT,
    .nextMenu = &m_music_settings,
    .titel =
        {
            .str_zh_CN = "音乐文件",
            .str_en_US = "Music Files",
        },
    .discribe =
        {
            .str_zh_CN = "1.音乐文件",
            .str_en_US = "1.Music Files",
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
            .str_en_US = "Back to Player",
        },
    .discribe =
        {
            .str_zh_CN = "3.返回播放",
            .str_en_US = "3.Back to Player",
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
            .str_zh_CN = "停止播放",
            .str_en_US = "Stop Playback",
        },
    .discribe =
        {
            .str_zh_CN = "4.停止播放",
            .str_en_US = "4.Stop Playback",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_stop,
        },
};

menu_t m_music_listening_time = {
    .fatherMenu = &m_music,
    .titel =
        {
            .str_zh_CN = "累计听歌时长",
            .str_en_US = "Listening Time",
        },
    .discribe =
        {
            .str_zh_CN = "5.累计听歌时长",
            .str_en_US = "5.Listening Time",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_listening_time,
        },
};

menu_t m_music_settings = {
    .fatherMenu = &m_music,
    .subMenu = &m_music_mode,
    .nextMenu = &m_music_now_playing,
    .titel =
        {
            .str_zh_CN = "音乐设置",
            .str_en_US = "Music Settings",
        },
    .discribe =
        {
            .str_zh_CN = "2.音乐设置",
            .str_en_US = "2.Music Settings",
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
            .str_en_US = "Directory Loop",
        },
    .discribe =
        {
            .str_zh_CN = "2.目录循环",
            .str_en_US = "2.Directory Loop",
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
    .nextMenu = &m_music_volume,
    .titel =
        {
            .str_zh_CN = "播放范围",
            .str_en_US = "Play Scope",
        },
    .discribe =
        {
            .str_zh_CN = "2.播放范围",
            .str_en_US = "2.Play Scope",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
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
            .str_zh_CN = "全部歌曲",
            .str_en_US = "All Songs",
        },
    .discribe =
        {
            .str_zh_CN = "2.全部歌曲",
            .str_en_US = "2.All Songs",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_scope_selected[APP_PLAYER_SCOPE_RECURSIVE],
            .Change_Value = app_player_ui_scope_change,
        },
};

menu_t m_music_volume = {
    .fatherMenu = &m_music_settings,
    .nextMenu = &m_music_display,
    .titel =
        {
            .str_zh_CN = "音量",
            .str_en_US = "Volume",
        },
    .discribe =
        {
            .str_zh_CN = "3.音量",
            .str_en_US = "3.Volume",
        },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par =
        {
            .min = 0,
            .max = AUDIO_DEV_VOLUME_MAX,
            .pvalue = &g_app_player_volume,
            .Change_Value_func = app_player_ui_volume_change,
            .End_tip_func = app_player_ui_settings_save,
            .tip_string =
                {
                    .str_zh_CN = "音量",
                    .str_en_US = "Volume",
                },
        },
};

menu_t m_music_display = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_display_inline,
    .nextMenu = &m_music_lyric_offset,
    .titel =
        {
            .str_zh_CN = "显示模式",
            .str_en_US = "Display Mode",
        },
    .discribe =
        {
            .str_zh_CN = "4.显示模式",
            .str_en_US = "4.Display Mode",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_settings_begin,
        },
};

menu_t m_music_display_inline = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_display_lyric,
    .titel =
        {
            .str_zh_CN = "歌名歌手同行",
            .str_en_US = "Title + Artist",
        },
    .discribe =
        {
            .str_zh_CN = "1.歌名歌手同行",
            .str_en_US = "1.Title + Artist",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_inline_selected,
            .Change_Value = app_player_ui_display_change,
        },
};

menu_t m_music_display_lyric = {
    .fatherMenu = &m_music_display,
    .nextMenu = &m_music_display_spectrum,
    .titel =
        {
            .str_zh_CN = "显示歌词",
            .str_en_US = "Show Lyrics",
        },
    .discribe =
        {
            .str_zh_CN = "2.显示歌词",
            .str_en_US = "2.Show Lyrics",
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
    .fatherMenu = &m_music_settings,
    .nextMenu = &m_music_timer,
    .titel =
        {
            .str_zh_CN = "歌词偏移",
            .str_en_US = "Lyric Offset",
        },
    .discribe =
        {
            .str_zh_CN = "5.歌词偏移",
            .str_en_US = "5.Lyric Offset",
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
                    .str_zh_CN = "偏移(ms)",
                    .str_en_US = "Offset (ms)",
                },
        },
};

menu_t m_music_timer = {
    .fatherMenu = &m_music_settings,
    .nextMenu = &m_music_effects,
    .subMenu = &m_music_timer_remaining,
    .titel =
        {
            .str_zh_CN = "定时停止",
            .str_en_US = "Sleep Timer",
        },
    .discribe =
        {
            .str_zh_CN = "6.定时停止",
            .str_en_US = "6.Sleep Timer",
        },
    .menuType = mList,
    .menuPar.mList_Par =
        {
            .begin_fun = app_player_ui_timer_begin,
            .loop_fun = app_player_ui_timer_loop,
        },
};

/* 描述文字随定时器状态变化，故不用 const menu_t */
struct menu_t m_music_timer_remaining = {
    .fatherMenu = &m_music_timer,
    .nextMenu = &m_music_timer_finish,
    .titel =
        {
            .str_zh_CN = "剩余分钟",
            .str_en_US = "Remaining Minutes",
        },
    .discribe =
        {
            .str_zh_CN = "1.剩余分钟",
            .str_en_US = "1.Remaining Minutes",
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
                    .str_en_US = "Minutes (0=off)",
                },
        },
};

menu_t m_music_timer_finish = {
    .fatherMenu = &m_music_timer,
    .titel =
        {
            .str_zh_CN = "到时播完本曲",
            .str_en_US = "Finish Current Song",
        },
    .discribe =
        {
            .str_zh_CN = "2.到时播完本曲",
            .str_en_US = "2.Finish Current Song",
        },
    .menuType = wCheckBox,
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_player_finish_track,
            .Change_Value = app_player_ui_finish_track_change,
        },
};

menu_t m_music_effects = {
    .fatherMenu = &m_music_settings,
    .subMenu = &m_music_stereo_strength,
    .titel =
        {
            .str_zh_CN = "音效设置",
            .str_en_US = "Sound Effects",
        },
    .discribe =
        {
            .str_zh_CN = "7.音效设置",
            .str_en_US = "7.Sound Effects",
        },
    .menuType = mList,
};

menu_t m_music_stereo_strength = {
    .fatherMenu = &m_music_effects,
    .nextMenu = &m_music_effects_default,
    .titel =
        {
            .str_zh_CN = "立体声增强",
            .str_en_US = "Stereo Enhancement",
        },
    .discribe =
        {
            .str_zh_CN = "1.立体声增强",
            .str_en_US = "1.Stereo Enhancement",
        },
    .menuType = wSlider,
    .menuPar.wSliderTip_Par =
        {
            .min = 0,
            .max = AUDIO_DEV_STEREO_STRENGTH_MAX,
            .step = 1,
            .pvalue = &g_app_player_stereo_strength,
            .Push_tip_func = app_player_ui_stereo_begin,
            .End_tip_func = app_player_ui_stereo_save,
            .tip_string =
                {
                    .str_zh_CN = "SE 0-7 步长1\n0关闭 7最强",
                    .str_en_US = "SE 0-7 step1\n0 off / 7 max",
                },
        },
};

menu_t m_music_effects_default = {
    .fatherMenu = &m_music_effects,
    .titel =
        {
            .str_zh_CN = "恢复默认",
            .str_en_US = "Reset Effects",
        },
    .discribe =
        {
            .str_zh_CN = "2.恢复默认",
            .str_en_US = "2.Reset Effects",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_player_ui_effects_reset,
        },
};

/* 运行期改写 fatherMenu（浏览/播放两级返回目标），故不用 const menu_t */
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

/* ================================================================
 *  存储
 * ================================================================ */

menu_t m_storage = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_storage_sd, //(首个)子菜单
    .nextMenu = &m_system,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "存储",    // 中文标题
            .str_en_US = "Storage", // 英文标题
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "3.存储",
            .str_en_US = "3.Storage",
#else
            .str_zh_CN = "2.存储",    // 中文描述
            .str_en_US = "2.Storage", // 英文描述
#endif
        },
    .menuType = mList, // 菜单类型
};

// SD卡
menu_t m_storage_sd = {
    .fatherMenu = &m_storage,      // 父菜单
    .subMenu = &m_storage_sd_stat, //(首个)子菜单
    .nextMenu = &m_storage_browse, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "SD卡",    // 中文标题
            .str_en_US = "SD Card", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.SD卡",    // 中文描述
            .str_en_US = "1.SD Card", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .loop_fun = app_storage_loop, // 菜单功能 持续执行：刷新状态/容量
        },
};

// 状态
menu_t m_storage_sd_stat = {
    .fatherMenu = &m_storage_sd,     // 父菜单
    .nextMenu = &m_storage_sd_total, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "状态",   // 中文标题
            .str_en_US = "Status", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.状态",   // 中文描述
            .str_en_US = "1.Status", // 英文描述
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

// 总容量
menu_t m_storage_sd_total = {
    .fatherMenu = &m_storage_sd,    // 父菜单
    .nextMenu = &m_storage_sd_free, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "总容量", // 中文标题
            .str_en_US = "Total",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.总容量", // 中文描述
            .str_en_US = "2.Total",  // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                     // 按下执行一次
            .Value_string = g_app_storage_sd_total, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_storage_sd_total, // 中文描述
                    .str_en_US = g_app_storage_sd_total, // 英文描述
                },
        },
};

// 剩余容量
menu_t m_storage_sd_free = {
    .fatherMenu = &m_storage_sd, // 父菜单
    .titel =
        {
            .str_zh_CN = "剩余容量", // 中文标题
            .str_en_US = "Free",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.剩余容量", // 中文描述
            .str_en_US = "3.Free",    // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                    // 按下执行一次
            .Value_string = g_app_storage_sd_free, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_storage_sd_free, // 中文描述
                    .str_en_US = g_app_storage_sd_free, // 英文描述
                },
        },
};

// 文件浏览（子项为文件浏览器动态槽位）
menu_t m_storage_browse = {
    .fatherMenu = &m_storage,       // 父菜单
    .subMenu = APP_STORAGE_FB_ROOT, //(首个)子菜单：文件浏览器动态槽位
    .nextMenu = &m_storage_sd_reader,
    .titel =
        {
            .str_zh_CN = "文件列表", // 中文标题（"浏"不在 12X12 全字库内，故用"列表"）
            .str_en_US = "Files",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.文件列表", // 中文描述
            .str_en_US = "2.Files",   // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = app_storage_browse_begin, // 菜单进入 执行一次：进入浏览器
            .quit_fun = app_storage_browse_quit,   // 菜单退出 执行一次：清理浏览状态
        },
};

// SD 读卡器（默认关闭，仅 RAM 状态）
menu_t m_storage_sd_reader = {
    .fatherMenu = &m_storage, // 父菜单
    .titel =
        {
            .str_zh_CN = "SD读卡器",       // 中文标题
            .str_en_US = "SD Card Reader", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.SD读卡器",       // 中文描述
            .str_en_US = "3.SD Card Reader", // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_storage_usb_on, // 开关状态
            .Change_Value = app_storage_set_usb_mode,
        },
};

/* ================================================================
 *  系统设置
 * ================================================================ */

menu_t m_system = {
    .fatherMenu = &m_main,     // 父菜单
    .subMenu = &m_sys_display, //(首个)子菜单
    .titel =
        {
            .str_zh_CN = "系统",   // 中文标题
            .str_en_US = "System", // 英文标题
        },
    .discribe =
        {
#if APP_PLAYER_EN
            .str_zh_CN = "4.系统",
            .str_en_US = "4.System",
#else
            .str_zh_CN = "3.系统",   // 中文描述
            .str_en_US = "3.System", // 英文描述
#endif
        },
    .menuType = mList, // 菜单类型
};

// 显示
menu_t m_sys_display = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_brightness,  //(首个)子菜单
    .nextMenu = &m_sys_language,   // 同级下一个菜单（系统音量入口暂隐藏）
    .titel =
        {
            .str_zh_CN = "显示",    // 中文标题
            .str_en_US = "Display", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.显示",    // 中文描述
            .str_en_US = "1.Display", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 屏幕亮度
menu_t m_sys_brightness = {
    .fatherMenu = &m_sys_display,          // 父菜单
    .nextMenu = &m_sys_screen_settings,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "屏幕亮度",   // 中文标题
            .str_en_US = "Brightness", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.屏幕亮度",   // 中文描述
            .str_en_US = "1.Brightness", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                                     // 整数最小值
            .max = 255,                                   // 整数最大值
            .pvalue = &wegui.setting.brightness,          // 当前值
            .Change_Value_func = &app_sys_set_brightness, // 值被修改 执行一次（实时预览）
            .End_tip_func = &app_sys_save_brightness,     // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "屏幕亮度",   // 中文描述
                    .str_en_US = "Brightness", // 英文描述
                },
        },
};

// 熄屏设置
menu_t m_sys_screen_settings = {
    .fatherMenu = &m_sys_display,       // 父菜单
    .subMenu = &m_sys_dim_time,         //(首个)子菜单
    .nextMenu = &m_sys_screen_fps,      // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "熄屏设置", // 中文标题
            .str_en_US = "Screen Off", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.熄屏设置",      // 中文描述
            .str_en_US = "2.Screen Off", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 暗屏时间（到点降亮；是否随后熄屏由熄屏时间决定）
menu_t m_sys_dim_time = {
    .fatherMenu = &m_sys_screen_settings, // 父菜单
    .nextMenu = &m_sys_off_time,          // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "暗屏时间", // 中文标题
            .str_en_US = "Dim Time", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.暗屏时间", // 中文描述
            .str_en_US = "1.Dim Time",   // 英文描述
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
                    .str_en_US = "Minutes (0=off)", // 英文描述
                },
        },
};

// 熄屏时间（到点关闭显示输出）
menu_t m_sys_off_time = {
    .fatherMenu = &m_sys_screen_settings, // 父菜单
    .nextMenu = &m_sys_dim_brightness,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "熄屏时间", // 中文标题
            .str_en_US = "Off Time", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.熄屏时间", // 中文描述
            .str_en_US = "2.Off Time", // 英文描述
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
                    .str_en_US = "Minutes (0=off)", // 英文描述
                },
        },
};

// 暗屏亮度（降亮阶段使用的对比度目标）
menu_t m_sys_dim_brightness = {
    .fatherMenu = &m_sys_screen_settings, // 父菜单
    .titel =
        {
            .str_zh_CN = "暗屏亮度", // 中文标题
            .str_en_US = "Dim Level",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.暗屏亮度", // 中文描述
            .str_en_US = "3.Dim Level",  // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                               // 整数最小值
            .max = 255,                             // 整数最大值
            .step = 1,                               // 每次按键变化 1
            .pvalue = &g_app_sys_dim_brightness,     // 当前值
            .End_tip_func = &app_sys_save_dim_brightness, // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "亮度",     // 中文描述
                    .str_en_US = "Level", // 英文描述
                },
        },
};

// 屏幕帧率
menu_t m_sys_screen_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .nextMenu = &m_sys_ui_fps,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "屏幕帧率",    // 中文标题
            .str_en_US = "Screen FPS", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.屏幕帧率",    // 中文描述
            .str_en_US = "3.Screen FPS", // 英文描述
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

// UI帧率
menu_t m_sys_ui_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .titel =
        {
            .str_zh_CN = "UI帧率",   // 中文标题
            .str_en_US = "UI FPS", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.UI帧率",   // 中文描述
            .str_en_US = "4.UI FPS", // 英文描述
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
                    .str_zh_CN = "UI帧率",   // 中文描述
                    .str_en_US = "UI FPS", // 英文描述
                },
        },
};

// 音频
menu_t m_sys_audio = {
    .fatherMenu = &m_system,    // 父菜单
    /* 系统音量预留给以后的提示音功能，当前硬件无蜂鸣器，整个音频入口暂隐藏 */
    .nextMenu = &m_sys_language, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "音频",   // 中文标题
            .str_en_US = "Audio", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.音频",   // 中文描述
            .str_en_US = "2.Audio", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 系统音量仅修改界面设置变量，播放器音量由播放业务独立管理
menu_t m_sys_volume = {
    .fatherMenu = &m_sys_audio, // 父菜单
    .titel =
        {
            .str_zh_CN = "音量",     // 中文标题
            .str_en_US = "Volume", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.音量",     // 中文描述
            .str_en_US = "1.Volume", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 1,                            // 整数最小值
            .max = 32,                           // 整数最大值
            .pvalue = &wegui.setting.voice_volume, // 当前值
            .tip_string =
                {
                    .str_zh_CN = "音量",     // 中文描述
                    .str_en_US = "Volume", // 英文描述
                },
        },
};

// 语言
menu_t m_sys_language = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_language_zh, //(首个)子菜单
    .nextMenu = &m_sys_developer,  // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "语言",     // 中文标题
            .str_en_US = "Language", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.语言",     // 中文描述
            .str_en_US = "3.Language", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 中文（勾选=中文，取消=English）
menu_t m_sys_language_zh = {
    .fatherMenu = &m_sys_language, // 父菜单
    .titel =
        {
            .str_zh_CN = "中文",    // 中文标题
            .str_en_US = "Chinese", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.中文",    // 中文描述
            .str_en_US = "1.Chinese", // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_sys_lang,           // 复选框控制的数据指针
            .Change_Value = &app_sys_set_lang, // 值被修改 执行一次
        },
};

// 开发者选项
menu_t m_sys_developer = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_debug_win,   //(首个)子菜单
    .nextMenu = &m_sys_about,      // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "开发者选项",         // 中文标题
            .str_en_US = "Developer Options", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.开发者选项",         // 中文描述
            .str_en_US = "4.Developer Options", // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 调试窗口（勾选后开机右下角显示调试信息）
menu_t m_sys_debug_win = {
    .fatherMenu = &m_sys_developer, // 父菜单
    .titel =
        {
            .str_zh_CN = "调试窗口", // 中文标题
            .str_en_US = "Debug",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.调试窗口", // 中文描述
            .str_en_US = "1.Debug",    // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &wegui.setting.debug_windows_en, // 复选框控制的数据指针
            .Change_Value = 0x00,                    // 值被修改 执行一次
        },
};

// 关于设备
menu_t m_sys_about = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_about_model, //(首个)子菜单
    .nextMenu = &m_sys_reboot,     // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "关于设备", // 中文标题
            .str_en_US = "About",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "5.关于设备", // 中文描述
            .str_en_US = "5.About",   // 英文描述
        },
    .menuType = mList, // 菜单类型
};

// 型号
menu_t m_sys_about_model = {
    .fatherMenu = &m_sys_about,       // 父菜单
    .nextMenu = &m_sys_about_version, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "型号",   // 中文标题
            .str_en_US = "Model", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.型号",   // 中文描述
            .str_en_US = "1.Model", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,              // 按下执行一次
            .Value_string = g_app_sys_model, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sys_model, // 中文描述
                    .str_en_US = g_app_sys_model, // 英文描述
                },
        },
};

// 版本
menu_t m_sys_about_version = {
    .fatherMenu = &m_sys_about,       // 父菜单
    .nextMenu = &m_sys_about_temp,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "版本",     // 中文标题
            .str_en_US = "Version", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.版本",     // 中文描述
            .str_en_US = "2.Version", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                // 按下执行一次
            .Value_string = g_app_sys_version, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sys_version, // 中文描述
                    .str_en_US = g_app_sys_version, // 英文描述
                },
        },
};

// 芯片温度（字库无度数符号，数值用 "42C" 形式）
menu_t m_sys_about_temp = {
    .fatherMenu = &m_sys_about, // 父菜单
    .titel =
        {
            .str_zh_CN = "芯片温度",   // 中文标题
            .str_en_US = "Chip Temp", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.芯片温度",   // 中文描述
            .str_en_US = "3.Chip Temp", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,             // 按下执行一次
            .Value_string = g_app_sys_temp, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sys_temp, // 中文描述
                    .str_en_US = g_app_sys_temp, // 英文描述
                },
        },
};

// 重启
menu_t m_sys_reboot = {
    .fatherMenu = &m_system,
    .nextMenu = &m_sys_factory_reset, // 父菜单
    .titel =
        {
            .str_zh_CN = "重启",   // 中文标题
            .str_en_US = "Reboot", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "6.重启",   // 中文描述
            .str_en_US = "6.Reboot", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = &app_sys_reboot, // 按下执行一次：软件复位
            .Value_string = 0x00,          // 末尾显示的值

        },
};

/* 进入此页不执行恢复；再次确认才清除参数并重启，返回则不操作。 */
menu_t m_sys_factory_reset = {
    .fatherMenu = &m_system,
    .subMenu = &m_sys_factory_reset_confirm,
    .titel =
        {
            .str_zh_CN = "恢复出厂",
            .str_en_US = "Factory Reset",
        },
    .discribe =
        {
            .str_zh_CN = "7.恢复出厂",
            .str_en_US = "7.Factory Reset",
        },
    .menuType = mList,
};

menu_t m_sys_factory_reset_confirm = {
    .fatherMenu = &m_sys_factory_reset,
    .titel =
        {
            .str_zh_CN = "恢复并重启",
            .str_en_US = "Reset and Reboot",
        },
    .discribe =
        {
            .str_zh_CN = "1.恢复并重启",
            .str_en_US = "1.Reset and Reboot",
        },
    .menuType = wMessage,
    .menuPar.wMessage_Par =
        {
            .Press_func = app_sys_factory_reset,
        },
};
