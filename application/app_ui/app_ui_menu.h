#ifndef APP_UI_MENU_H
#define APP_UI_MENU_H

#include "app_config.h"
#include "lcd_wegui_driver.h"

/* 全部静态菜单节点集中在本文件声明；
 * 页面行为（数据源 / 回调）分散在 app_ui_xxx.c，通过函数指针挂到菜单上 */

extern menu_t m_main;

const wegui_string_t *app_ui_help_pages(menu_t *menu, uint8_t *count);

#if APP_PLAYER_EN || APP_USB_AUDIO_EN
#include "app_settings_audio.h"
uint8_t app_ui_custom_eq_menu_contains(menu_t *menu);
void app_ui_eq_compare_side(char side);
void app_ui_audio_eq_toggle_preset(app_eq_preset_t preset);
#endif

/* ── 电子书与游戏 ── */
extern menu_t m_ebook;
extern menu_t m_ebook_browse;
extern menu_t m_ebook_recent;
extern menu_t m_ebook_controls;
extern menu_t m_ebook_format;
extern struct menu_t m_ebook_book;
extern menu_t m_ebook_chapters;
extern menu_t m_ebook_read;
extern menu_t m_games;
extern menu_t m_game_breakout;
extern menu_t m_game_breakout_play;
extern menu_t m_game_breakout_levels;
extern menu_t m_game_breakout_scores;
extern menu_t m_game_breakout_clear;
extern menu_t m_game_snake;
extern menu_t m_game_snake_play;
extern menu_t m_game_snake_scores;
extern menu_t m_game_snake_clear;
extern menu_t m_game_tetris;
extern menu_t m_game_tetris_play;
extern menu_t m_game_tetris_scores;
extern menu_t m_game_tetris_clear;
extern menu_t m_game_tetris_direction;
extern menu_t m_game_tetris_left;
extern menu_t m_game_tetris_right;
extern menu_t m_game_sokoban;
extern menu_t m_game_sokoban_play;
extern menu_t m_game_sokoban_levels;
extern menu_t m_game_sokoban_scores;
extern menu_t m_game_sokoban_clear;
extern menu_t m_game_2048;
extern menu_t m_game_2048_play;
extern menu_t m_game_2048_scores;
extern menu_t m_game_2048_clear;

/* ── 时钟 ── */
extern menu_t m_clock;
extern menu_t m_clock_show;
extern menu_t m_clock_stopwatch;
extern menu_t m_clock_countdown;
extern menu_t m_clock_alarm;
extern menu_t m_clock_time_settings;
extern menu_t m_clock_time_settings_year;
extern menu_t m_clock_time_settings_month;
extern menu_t m_clock_time_settings_day;
extern menu_t m_clock_time_settings_hour;
extern menu_t m_clock_time_settings_minute;
extern menu_t m_clock_time_settings_second;

/* ── 音乐播放器 ── */
extern menu_t m_music;
extern menu_t m_music_browse;
extern menu_t m_music_now_playing;
extern menu_t m_music_stop;
extern menu_t m_music_listening_time;
extern menu_t m_music_info;
extern menu_t m_music_info_mp3;
extern menu_t m_music_info_flac;
extern menu_t m_music_info_wav;
extern menu_t m_music_favorites;
extern menu_t m_music_playlists;
extern struct menu_t m_music_playlist_tracks; /**< 标题显示当前歌单编号 */
extern menu_t m_music_playlist_add;
extern struct menu_t m_music_playlist_remove; /**< 空歌单时显示空列表提示 */
extern struct menu_t m_music_playlist_remove_confirm; /**< 由曲目页或移出页进入 */
extern menu_t m_music_playlist_confirm;
extern menu_t m_music_settings;
extern menu_t m_music_mode;
extern menu_t m_music_mode_sequence;
extern menu_t m_music_mode_directory;
extern menu_t m_music_mode_single;
extern menu_t m_music_mode_random;
extern menu_t m_music_scope;
extern menu_t m_music_scope_folder;
extern menu_t m_music_scope_recursive;
extern menu_t m_music_display;
extern menu_t m_music_display_inline;
extern menu_t m_music_display_lyric;
extern menu_t m_music_display_spectrum;
extern menu_t m_music_lyric_offset;
extern menu_t m_music_timer;
/* 描述文字随定时器状态更新，故不用 const menu_t */
extern struct menu_t m_music_timer_remaining;
extern menu_t m_music_timer_finish;
/* 唯一在运行期改写 fatherMenu 的菜单（浏览/播放两级返回目标） */
extern struct menu_t m_music_play;

/* ── 存储 ── */
extern menu_t m_storage;
extern menu_t m_storage_sd_stat;
extern menu_t m_storage_sd_capacity;
extern menu_t m_storage_sd_free;
#if APP_USB_MSC_EN
extern menu_t m_storage_sd_reader;
#endif

/* ── 系统 ── */
#if APP_USB_EN
extern menu_t m_usb;
#endif
#if APP_USB_VCP_EN
extern menu_t m_usb_cdc;
#endif
extern menu_t m_system;
extern menu_t m_sys_display;
extern menu_t m_sys_brightness;
extern menu_t m_sys_dim_time;
extern menu_t m_sys_off_time;
extern menu_t m_sys_screen_fps;
extern menu_t m_sys_ui_fps;
extern menu_t m_sys_screen_off;
extern menu_t m_sys_screen_light;
extern menu_t m_sys_wake;
extern menu_t m_sys_wake_low;
extern menu_t m_sys_wake_external;
extern menu_t m_sys_wake_player;
extern menu_t m_sys_wake_sd;
extern menu_t m_sys_language;
extern menu_t m_sys_language_zh;
extern menu_t m_sys_language_en;
extern menu_t m_sys_menu_loop;
extern menu_t m_sys_auto_sleep;
extern menu_t m_music_timer_sleep;
extern menu_t m_sys_debug_win;
extern menu_t m_sys_about;
extern menu_t m_sys_about_model;
extern menu_t m_sys_about_version;
extern menu_t m_sys_about_author;
extern menu_t m_sys_about_project;
extern menu_t m_sys_about_temp;
extern menu_t m_sys_battery;
extern menu_t m_sys_voltage;
extern menu_t m_sys_reboot;
extern menu_t m_sys_reboot_confirm;
extern menu_t m_sys_factory_reset;

#endif /* APP_UI_MENU_H */
