#ifndef APP_UI_MENU_H
#define APP_UI_MENU_H

#include "lcd_wegui_driver.h"

extern menu_t m_main;

extern menu_t m_clock;
extern menu_t m_clock_show;
extern menu_t m_clock_stopwatch;
extern menu_t m_clock_alarm;
extern menu_t m_clock_time_settings;
extern menu_t m_clock_time_settings_year;
extern menu_t m_clock_time_settings_month;
extern menu_t m_clock_time_settings_day;
extern menu_t m_clock_time_settings_hour;
extern menu_t m_clock_time_settings_minute;
extern menu_t m_clock_time_settings_second;

extern menu_t m_settings;
extern menu_t m_sleep_timer;
extern menu_t m_sound_settings;
extern menu_t m_developer_mode;
extern menu_t m_language_settings;
extern menu_t m_about_device;

extern menu_t m_output_ctrl;
extern menu_t m_out_led1;
extern menu_t m_out_relay;
extern menu_t m_out_lamp;
extern menu_t m_out_rgb;
extern menu_t m_out_rgb_red;
extern menu_t m_out_rgb_green;
extern menu_t m_out_rgb_blue;
extern menu_t m_out_rgb_bright;

extern menu_t m_sensor;
extern menu_t m_sensor_env;
extern menu_t m_sensor_env_temp;
extern menu_t m_sensor_env_humi;
extern menu_t m_sensor_env_stat;
extern menu_t m_sensor_light;
extern menu_t m_sensor_light_volt;
extern menu_t m_sensor_light_stat;
extern menu_t m_sensor_wind;
extern menu_t m_sensor_wind_speed;
extern menu_t m_sensor_wind_force;
extern menu_t m_sensor_wind_stat;

extern menu_t m_net;
extern menu_t m_net_status;
extern menu_t m_net_mod_stat;
extern menu_t m_net_wifi_stat;
extern menu_t m_net_ip;
extern menu_t m_net_account;
extern menu_t m_net_ssid;
extern menu_t m_net_pwd;

extern menu_t m_storage;
extern menu_t m_storage_sd;
extern menu_t m_storage_sd_stat;
extern menu_t m_storage_sd_total;
extern menu_t m_storage_sd_free;
extern menu_t m_storage_browse;
extern menu_t m_storage_flash;
extern menu_t m_storage_flash_size;
extern menu_t m_storage_usb;

extern menu_t m_system;
extern menu_t m_sys_display;
extern menu_t m_sys_brightness;
extern menu_t m_sys_screen_fps;
extern menu_t m_sys_ui_fps;
extern menu_t m_sys_language;
extern menu_t m_sys_language_zh;
extern menu_t m_sys_about;
extern menu_t m_sys_about_model;
extern menu_t m_sys_about_version;
extern menu_t m_sys_debug_win;
extern menu_t m_sys_factory;
extern menu_t m_sys_reboot;

#endif
