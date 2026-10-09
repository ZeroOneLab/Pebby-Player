#include "lcd_wegui_driver.h"

#include "app_ui_menu.h"

#include "app_ui_clock.h"
#include "app_ui_output.h"
#include "app_ui_sensor.h"
#include "app_ui_net.h"
#include "app_ui_system.h"
#include "app_settings_ui.h"
#include "app_ui_storage.h"

/* ================================================================
 *  主菜单
 * ================================================================ */

menu_t m_main = {
    .fatherMenu = 0x00,
    .subMenu = &m_clock,
    .nextMenu = 0x00,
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
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,
            .loop_fun = 0x00,
            .quit_fun = 0x00,
        },
};

/* ================================================================
 *  时钟菜单
 * ================================================================ */
menu_t m_clock = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_clock_show, //(首个)子菜单
    .nextMenu = &m_output_ctrl,  // 同级下一个菜单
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
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

menu_t m_clock_show = {
    .fatherMenu = &m_clock,             // 父菜单
    .subMenu = 0x00,                    //(首个)子菜单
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
            .refresh_fun = app_clock_refresh, // 刷新屏幕时执行,放绘图函数
        },
};

menu_t m_clock_time_settings = {
    .fatherMenu = &m_clock,                 // 父菜单
    .subMenu = &m_clock_time_settings_year, //(首个)子菜单
    .nextMenu = 0x00,                       // 同级下一个菜单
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
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 年份
menu_t m_clock_time_settings_year = {
    .fatherMenu = &m_clock_time_settings,     // 父菜单
    .subMenu = 0x00,                          //(首个)子菜单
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
            .min = 2000,                            // 整数最小值
            .max = 2099,                            // 整数最大值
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
    .subMenu = 0x00,                        //(首个)子菜单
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
            .min = 1,                                // 整数最小值
            .max = 12,                               // 整数最大值
            .pvalue = &g_app_clock_month,         // 当前值
            .End_tip_func = &app_clock_set_month, // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "月份",  // 中文描述
                    .str_en_US = "Month", // 英文描述
                },
        },
};

// 日
menu_t m_clock_time_settings_day = {
    .fatherMenu = &m_clock_time_settings,    // 父菜单
    .subMenu = 0x00,                         //(首个)子菜单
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
            .min = 1,                              // 整数最小值
            .max = 31,                             // 整数最大值
            .pvalue = &g_app_clock_day,         // 当前值
            .End_tip_func = &app_clock_set_day, // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "日期", // 中文描述
                    .str_en_US = "Day",  // 英文描述
                },
        },
};

// 时
menu_t m_clock_time_settings_hour = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .subMenu = 0x00,                           //(首个)子菜单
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
            .min = 0,                               // 整数最小值
            .max = 23,                              // 整数最大值
            .pvalue = &g_app_clock_hour,         // 当前值
            .End_tip_func = &app_clock_set_hour, // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "小时", // 中文描述
                    .str_en_US = "Hour", // 英文描述
                },
        },
};

// 分
menu_t m_clock_time_settings_minute = {
    .fatherMenu = &m_clock_time_settings,      // 父菜单
    .subMenu = 0x00,                           //(首个)子菜单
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
            .min = 0,                                 // 整数最小值
            .max = 59,                                // 整数最大值
            .pvalue = &g_app_clock_minute,         // 当前值
            .End_tip_func = &app_clock_set_minute, // 控件退出 执行一次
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
    .subMenu = 0x00,                      //(首个)子菜单
    .nextMenu = 0x00,                     // 同级下一个菜单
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
            .min = 0,                                 // 整数最小值
            .max = 59,                                // 整数最大值
            .pvalue = &g_app_clock_second,         // 当前值
            .End_tip_func = &app_clock_set_second, // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "秒数",   // 中文描述
                    .str_en_US = "Second", // 英文描述
                },
        },
};

/* ================================================================
 *  输出控制菜单
 * ================================================================ */

menu_t m_output_ctrl = {
    .fatherMenu = &m_main,     // 父菜单
    .subMenu = &m_out_led1,    //(首个)子菜单
    .nextMenu = &m_sensor,     // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "输出控制",   // 中文标题
            .str_en_US = "Output",    // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.输出控制",       // 中文描述
            .str_en_US = "2.Output Control", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,        // 菜单进入 执行一次
            .loop_fun = app_out_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,         // 菜单退出 执行一次
        },
};

// LED1
menu_t m_out_led1 = {
    .fatherMenu = &m_output_ctrl, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_out_relay,     // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "LED1", // 中文标题
            .str_en_US = "LED1", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.LED1", // 中文描述
            .str_en_US = "1.LED1", // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_out_led1,          // 复选框控制的数据指针
            .Change_Value = &app_out_set_led1, // 值被修改 执行一次
        },
};

// 继电器
menu_t m_out_relay = {
    .fatherMenu = &m_output_ctrl, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_out_lamp,      // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "继电器",     // 中文标题
            .str_en_US = "Relay",     // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.继电器",   // 中文描述
            .str_en_US = "2.Relay",   // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_out_relay,            // 复选框控制的数据指针
            .Change_Value = &app_out_set_relay,  // 值被修改 执行一次
        },
};

// 灯珠亮度
menu_t m_out_lamp = {
    .fatherMenu = &m_output_ctrl, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_out_rgb,       // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "灯珠亮度",        // 中文标题
            .str_en_US = "Lamp Brightness", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.灯珠亮度(%)",      // 中文描述
            .str_en_US = "3.Lamp Brightness", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                              // 整数最小值
            .max = 100,                            // 整数最大值
            .pvalue = &g_app_out_lamp,             // 当前值
            .Change_Value_func = &app_out_set_lamp, // 值被修改 执行一次
            .tip_string =
                {
                    .str_zh_CN = "灯珠亮度",  // 中文描述
                    .str_en_US = "Brightness", // 英文描述
                },
        },
};

// RGB 彩灯
menu_t m_out_rgb = {
    .fatherMenu = &m_output_ctrl, // 父菜单
    .subMenu = &m_out_rgb_red,    //(首个)子菜单
    .nextMenu = 0x00,             // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "RGB彩灯",  // 中文标题
            .str_en_US = "RGB LED", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.RGB彩灯", // 中文描述
            .str_en_US = "4.RGB LED", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,        // 菜单进入 执行一次
            .loop_fun = app_out_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,         // 菜单退出 执行一次
        },
};

// 红色
menu_t m_out_rgb_red = {
    .fatherMenu = &m_out_rgb,      // 父菜单
    .subMenu = 0x00,               //(首个)子菜单
    .nextMenu = &m_out_rgb_green,  // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "红色设置", // 中文标题
            .str_en_US = "Red",     // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.红色(0-255)", // 中文描述
            .str_en_US = "1.Red",        // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                              // 整数最小值
            .max = 255,                            // 整数最大值
            .pvalue = &g_app_out_rgb_r,            // 当前值
            .Change_Value_func = &app_out_set_rgb,  // 值被修改 执行一次
            .End_tip_func = &app_out_apply_rgb,     // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "红色", // 中文描述
                    .str_en_US = "Red",  // 英文描述
                },
        },
};

// 绿色
menu_t m_out_rgb_green = {
    .fatherMenu = &m_out_rgb,     // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_out_rgb_blue,  // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "绿色设置", // 中文标题
            .str_en_US = "Green",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.绿色(0-255)", // 中文描述
            .str_en_US = "2.Green",       // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                              // 整数最小值
            .max = 255,                            // 整数最大值
            .pvalue = &g_app_out_rgb_g,            // 当前值
            .Change_Value_func = &app_out_set_rgb,  // 值被修改 执行一次
            .End_tip_func = &app_out_apply_rgb,     // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "绿色",  // 中文描述
                    .str_en_US = "Green", // 英文描述
                },
        },
};

// 蓝色
menu_t m_out_rgb_blue = {
    .fatherMenu = &m_out_rgb, // 父菜单
    .subMenu = 0x00,          //(首个)子菜单
    .nextMenu = &m_out_rgb_bright, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "蓝色设置", // 中文标题
            .str_en_US = "Blue",    // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.蓝色(0-255)", // 中文描述
            .str_en_US = "3.Blue",        // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                              // 整数最小值
            .max = 255,                            // 整数最大值
            .pvalue = &g_app_out_rgb_b,            // 当前值
            .Change_Value_func = &app_out_set_rgb,  // 值被修改 执行一次
            .End_tip_func = &app_out_apply_rgb,     // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "蓝色", // 中文描述
                    .str_en_US = "Blue", // 英文描述
                },
        },
};

// 亮度
menu_t m_out_rgb_bright = {
    .fatherMenu = &m_out_rgb, // 父菜单
    .subMenu = 0x00,          //(首个)子菜单
    .nextMenu = 0x00,         // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "亮度设置",       // 中文标题
            .str_en_US = "RGB Brightness", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.亮度(%)",      // 中文描述
            .str_en_US = "4.Brightness",   // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 0,                               // 整数最小值
            .max = 100,                             // 整数最大值
            .pvalue = &g_app_out_rgb_bright,        // 当前值
            .Change_Value_func = &app_out_set_rgb,  // 值被修改 执行一次
            .End_tip_func = &app_out_apply_rgb,     // 控件退出 执行一次
            .tip_string =
                {
                    .str_zh_CN = "亮度",       // 中文描述
                    .str_en_US = "Brightness", // 英文描述
                },
        },
};

/* ================================================================
 *  传感器菜单
 * ================================================================ */

menu_t m_sensor = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_sensor_env, //(首个)子菜单
    .nextMenu = &m_net,       // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "传感器",   // 中文标题
            .str_en_US = "Sensors", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.传感器",   // 中文描述
            .str_en_US = "3.Sensors", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,           // 菜单进入 执行一次
            .loop_fun = app_sensor_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,            // 菜单退出 执行一次
        },
};

// 温湿度
menu_t m_sensor_env = {
    .fatherMenu = &m_sensor,            // 父菜单
    .subMenu = &m_sensor_env_temp,      //(首个)子菜单
    .nextMenu = &m_sensor_light,        // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "温湿度",          // 中文标题
            .str_en_US = "Temperature & Humidity", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.温湿度",        // 中文描述
            .str_en_US = "1.Temp & Humi",  // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,           // 菜单进入 执行一次
            .loop_fun = app_sensor_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,            // 菜单退出 执行一次
        },
};

// 温度
menu_t m_sensor_env_temp = {
    .fatherMenu = &m_sensor_env,       // 父菜单
    .subMenu = 0x00,                   //(首个)子菜单
    .nextMenu = &m_sensor_env_humi,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "温度",           // 中文标题
            .str_en_US = "Temperature",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.温度",         // 中文描述
            .str_en_US = "1.Temperature", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                    // 按下执行一次
            .Value_string = g_app_sensor_env_temp, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_env_temp, // 中文描述
                    .str_en_US = g_app_sensor_env_temp, // 英文描述
                },
        },
};

// 湿度
menu_t m_sensor_env_humi = {
    .fatherMenu = &m_sensor_env,    // 父菜单
    .subMenu = 0x00,                //(首个)子菜单
    .nextMenu = &m_sensor_env_stat, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "湿度",          // 中文标题
            .str_en_US = "Humidity",     // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.湿度",        // 中文描述
            .str_en_US = "2.Humidity",   // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                    // 按下执行一次
            .Value_string = g_app_sensor_env_humi, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_env_humi, // 中文描述
                    .str_en_US = g_app_sensor_env_humi, // 英文描述
                },
        },
};

// 温湿度状态
menu_t m_sensor_env_stat = {
    .fatherMenu = &m_sensor_env, // 父菜单
    .subMenu = 0x00,             //(首个)子菜单
    .nextMenu = 0x00,            // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "状态",     // 中文标题
            .str_en_US = "Status",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.状态",    // 中文描述
            .str_en_US = "3.Status", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                    // 按下执行一次
            .Value_string = g_app_sensor_env_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_env_stat, // 中文描述
                    .str_en_US = g_app_sensor_env_stat, // 英文描述
                },
        },
};

// 光照
menu_t m_sensor_light = {
    .fatherMenu = &m_sensor,             // 父菜单
    .subMenu = &m_sensor_light_volt,     //(首个)子菜单
    .nextMenu = &m_sensor_wind,          // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "光照",        // 中文标题
            .str_en_US = "Light",      // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.光照",       // 中文描述
            .str_en_US = "2.Light",     // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,           // 菜单进入 执行一次
            .loop_fun = app_sensor_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,            // 菜单退出 执行一次
        },
};

// 电压
menu_t m_sensor_light_volt = {
    .fatherMenu = &m_sensor_light,     // 父菜单
    .subMenu = 0x00,                   //(首个)子菜单
    .nextMenu = &m_sensor_light_stat,  // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "电压",       // 中文标题
            .str_en_US = "Voltage",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.电压(V)",   // 中文描述
            .str_en_US = "1.Voltage",  // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                      // 按下执行一次
            .Value_string = g_app_sensor_light_volt, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_light_volt, // 中文描述
                    .str_en_US = g_app_sensor_light_volt, // 英文描述
                },
        },
};

// 光照状态
menu_t m_sensor_light_stat = {
    .fatherMenu = &m_sensor_light, // 父菜单
    .subMenu = 0x00,               //(首个)子菜单
    .nextMenu = 0x00,              // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "状态",      // 中文标题
            .str_en_US = "Status",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.状态",     // 中文描述
            .str_en_US = "2.Status",  // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                      // 按下执行一次
            .Value_string = g_app_sensor_light_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_light_stat, // 中文描述
                    .str_en_US = g_app_sensor_light_stat, // 英文描述
                },
        },
};

// 风速
menu_t m_sensor_wind = {
    .fatherMenu = &m_sensor,            // 父菜单
    .subMenu = &m_sensor_wind_speed,    //(首个)子菜单
    .nextMenu = 0x00,                   // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "风速",        // 中文标题
            .str_en_US = "Wind Speed", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.风速",        // 中文描述
            .str_en_US = "3.Wind Speed", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,           // 菜单进入 执行一次
            .loop_fun = app_sensor_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,            // 菜单退出 执行一次
        },
};

// 风速值
menu_t m_sensor_wind_speed = {
    .fatherMenu = &m_sensor_wind,      // 父菜单
    .subMenu = 0x00,                   //(首个)子菜单
    .nextMenu = &m_sensor_wind_force,  // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "风速",        // 中文标题
            .str_en_US = "Wind Speed", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.风速(m/s)",  // 中文描述
            .str_en_US = "1.Wind Speed", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                      // 按下执行一次
            .Value_string = g_app_sensor_wind_speed, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_wind_speed, // 中文描述
                    .str_en_US = g_app_sensor_wind_speed, // 英文描述
                },
        },
};

// 风力等级
menu_t m_sensor_wind_force = {
    .fatherMenu = &m_sensor_wind,    // 父菜单
    .subMenu = 0x00,                 //(首个)子菜单
    .nextMenu = &m_sensor_wind_stat, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "风力",          // 中文标题
            .str_en_US = "Wind Force",   // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.风力(级)",     // 中文描述
            .str_en_US = "2.Wind Force",  // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                       // 按下执行一次
            .Value_string = g_app_sensor_wind_force,  // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_wind_force, // 中文描述
                    .str_en_US = g_app_sensor_wind_force, // 英文描述
                },
        },
};

// 风速状态
menu_t m_sensor_wind_stat = {
    .fatherMenu = &m_sensor_wind, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = 0x00,             // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "状态",     // 中文标题
            .str_en_US = "Status",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.状态",    // 中文描述
            .str_en_US = "3.Status", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                     // 按下执行一次
            .Value_string = g_app_sensor_wind_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sensor_wind_stat, // 中文描述
                    .str_en_US = g_app_sensor_wind_stat, // 英文描述
                },
        },
};

/* ================================================================
 *  网络菜单
 * ================================================================ */

menu_t m_net = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_net_status, //(首个)子菜单
    .nextMenu = &m_storage,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "网络",     // 中文标题
            .str_en_US = "Network", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.网络",     // 中文描述
            .str_en_US = "4.Network", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 连接状态
menu_t m_net_status = {
    .fatherMenu = &m_net,       // 父菜单
    .subMenu = &m_net_mod_stat, //(首个)子菜单
    .nextMenu = &m_net_account, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "连接状态",     // 中文标题
            .str_en_US = "Connection", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.连接状态",     // 中文描述
            .str_en_US = "1.Connection", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,        // 菜单进入 执行一次
            .loop_fun = app_net_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,         // 菜单退出 执行一次
        },
};

// 模组状态
menu_t m_net_mod_stat = {
    .fatherMenu = &m_net_status,  // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_net_wifi_stat, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "模组状态",       // 中文标题
            .str_en_US = "Module Status", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.模组状态", // 中文描述
            .str_en_US = "1.Module",  // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                 // 按下执行一次
            .Value_string = g_app_net_mod_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_net_mod_stat, // 中文描述
                    .str_en_US = g_app_net_mod_stat, // 英文描述
                },
        },
};

// WiFi 状态
menu_t m_net_wifi_stat = {
    .fatherMenu = &m_net_status, // 父菜单
    .subMenu = 0x00,             //(首个)子菜单
    .nextMenu = &m_net_ip,       // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "WiFi状态", // 中文标题
            .str_en_US = "WiFi",    // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.WiFi状态", // 中文描述
            .str_en_US = "2.WiFi",    // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                  // 按下执行一次
            .Value_string = g_app_net_wifi_stat, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_net_wifi_stat, // 中文描述
                    .str_en_US = g_app_net_wifi_stat, // 英文描述
                },
        },
};

// 本机 IP
menu_t m_net_ip = {
    .fatherMenu = &m_net_status, // 父菜单
    .subMenu = 0x00,             //(首个)子菜单
    .nextMenu = 0x00,            // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "本机IP",    // 中文标题
            .str_en_US = "Local IP", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.IP", // 中文描述
            .str_en_US = "3.IP", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,           // 按下执行一次
            .Value_string = g_app_net_ip, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_net_ip, // 中文描述
                    .str_en_US = g_app_net_ip, // 英文描述
                },
        },
};

// 账号信息
menu_t m_net_account = {
    .fatherMenu = &m_net,    // 父菜单
    .subMenu = &m_net_ssid,  //(首个)子菜单
    .nextMenu = 0x00,        // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "账号信息",  // 中文标题
            .str_en_US = "Account", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.账号信息", // 中文描述
            .str_en_US = "2.Account", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,        // 菜单进入 执行一次
            .loop_fun = app_net_loop, // 菜单功能 持续执行
            .quit_fun = 0x00,         // 菜单退出 执行一次
        },
};

// SSID
menu_t m_net_ssid = {
    .fatherMenu = &m_net_account, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_net_pwd,       // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "SSID", // 中文标题
            .str_en_US = "SSID", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.SSID", // 中文描述
            .str_en_US = "1.SSID", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,             // 按下执行一次
            .Value_string = g_app_net_ssid, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_net_ssid, // 中文描述
                    .str_en_US = g_app_net_ssid, // 英文描述
                },
        },
};

// 密码
menu_t m_net_pwd = {
    .fatherMenu = &m_net_account, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = 0x00,             // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "密码",      // 中文标题
            .str_en_US = "Password", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.密码",      // 中文描述
            .str_en_US = "2.Password", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,            // 按下执行一次
            .Value_string = g_app_net_pwd, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_net_pwd, // 中文描述
                    .str_en_US = g_app_net_pwd, // 英文描述
                },
        },
};


/* ================================================================
 *  存储菜单
 * ================================================================ */

menu_t m_storage = {
    .fatherMenu = &m_main,    // 父菜单
    .subMenu = &m_storage_sd, //(首个)子菜单
    .nextMenu = &m_system,     // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "存储",     // 中文标题
            .str_en_US = "Storage", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "5.存储",     // 中文描述
            .str_en_US = "5.Storage", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,                // 菜单进入 执行一次
            .loop_fun = app_storage_usb_sync, // 菜单功能 持续执行：同步 U 盘模式状态
            .quit_fun = 0x00,                 // 菜单退出 执行一次
        },
};

// SD卡
menu_t m_storage_sd = {
    .fatherMenu = &m_storage,      // 父菜单
    .subMenu = &m_storage_sd_stat, //(首个)子菜单
    .nextMenu = &m_storage_browse, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "SD卡",     // 中文标题
            .str_en_US = "SD Card", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.SD卡",     // 中文描述
            .str_en_US = "1.SD Card", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,            // 菜单进入 执行一次
            .loop_fun = app_storage_loop, // 菜单功能 持续执行：刷新状态/容量
            .quit_fun = 0x00,             // 菜单退出 执行一次
        },
};

// 状态
menu_t m_storage_sd_stat = {
    .fatherMenu = &m_storage_sd,     // 父菜单
    .subMenu = 0x00,                 //(首个)子菜单
    .nextMenu = &m_storage_sd_total, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "状态",    // 中文标题
            .str_en_US = "Status", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.状态",    // 中文描述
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
    .subMenu = 0x00,                //(首个)子菜单
    .nextMenu = &m_storage_sd_free, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "总容量",  // 中文标题
            .str_en_US = "Total", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.总容量",  // 中文描述
            .str_en_US = "2.Total", // 英文描述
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
    .subMenu = 0x00,             //(首个)子菜单
    .nextMenu = 0x00,            // 同级下一个菜单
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

// 文件浏览
menu_t m_storage_browse = {
    .fatherMenu = &m_storage,       // 父菜单
    .subMenu = APP_STORAGE_FB_ROOT, //(首个)子菜单：文件浏览器动态槽位
    .nextMenu = &m_storage_flash,   // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "文件浏览", // 中文标题
            .str_en_US = "Browse", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.文件浏览", // 中文描述
            .str_en_US = "2.Browse", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = app_storage_browse_begin, // 菜单进入 执行一次：进入浏览器
            .loop_fun = 0x00,                      // 菜单功能 持续执行
            .quit_fun = app_storage_browse_quit,   // 菜单退出 执行一次：清理浏览状态
        },
};

// 闪存
menu_t m_storage_flash = {
    .fatherMenu = &m_storage,         // 父菜单
    .subMenu = &m_storage_flash_size, //(首个)子菜单
    .nextMenu = &m_storage_usb,       // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "闪存",    // 中文标题
            .str_en_US = "Flash", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.闪存",    // 中文描述
            .str_en_US = "3.Flash", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00,            // 菜单进入 执行一次
            .loop_fun = app_storage_loop, // 菜单功能 持续执行：填充容量
            .quit_fun = 0x00,             // 菜单退出 执行一次
        },
};

// 容量
menu_t m_storage_flash_size = {
    .fatherMenu = &m_storage_flash, // 父菜单
    .subMenu = 0x00,                //(首个)子菜单
    .nextMenu = 0x00,               // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "容量",  // 中文标题
            .str_en_US = "Size", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.容量",  // 中文描述
            .str_en_US = "1.Size", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = 0x00,                       // 按下执行一次
            .Value_string = g_app_storage_flash_size, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_storage_flash_size, // 中文描述
                    .str_en_US = g_app_storage_flash_size, // 英文描述
                },
        },
};

// U盘模式
menu_t m_storage_usb = {
    .fatherMenu = &m_storage, // 父菜单
    .subMenu = 0x00,          //(首个)子菜单
    .nextMenu = 0x00,         // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "U盘模式",    // 中文标题
            .str_en_US = "USB Disk", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.U盘模式",    // 中文描述
            .str_en_US = "4.USB Disk", // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_storage_usb_on,             // 复选框控制的数据指针
            .Change_Value = &app_storage_set_usb_mode, // 值被修改 执行一次
        },
};


/* ================================================================
 *  系统菜单
 * ================================================================ */

menu_t m_system = {
    .fatherMenu = &m_main,     // 父菜单
    .subMenu = &m_sys_display, //(首个)子菜单
    .nextMenu = 0x00,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "系统",    // 中文标题
            .str_en_US = "System", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "6.系统",    // 中文描述
            .str_en_US = "6.System", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 显示
menu_t m_sys_display = {
    .fatherMenu = &m_system,      // 父菜单
    .subMenu = &m_sys_brightness, //(首个)子菜单
    .nextMenu = &m_sys_language,  // 同级下一个菜单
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
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 屏幕亮度
menu_t m_sys_brightness = {
    .fatherMenu = &m_sys_display,  // 父菜单
    .subMenu = 0x00,               //(首个)子菜单
    .nextMenu = &m_sys_screen_fps, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "屏幕亮度",      // 中文标题
            .str_en_US = "Brightness", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.屏幕亮度",      // 中文描述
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
                    .str_zh_CN = "屏幕亮度",      // 中文描述
                    .str_en_US = "Brightness", // 英文描述
                },
        },
};

// 屏幕帧率
menu_t m_sys_screen_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = &m_sys_ui_fps,    // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "屏幕帧率",        // 中文标题
            .str_en_US = "Screen FPS",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.屏幕帧率",        // 中文描述
            .str_en_US = "2.Screen FPS",  // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 30,                              // 整数最小值
            .max = 120,                             // 整数最大值
            .pvalue = &wegui.setting.screen_fps,    // 当前值
            .End_tip_func = &app_sys_save_screen_fps, // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "屏幕帧率",       // 中文描述
                    .str_en_US = "Screen FPS", // 英文描述
                },
        },
};

// UI帧率
menu_t m_sys_ui_fps = {
    .fatherMenu = &m_sys_display, // 父菜单
    .subMenu = 0x00,              //(首个)子菜单
    .nextMenu = 0x00,             // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "UI帧率",    // 中文标题
            .str_en_US = "UI FPS",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.UI帧率",   // 中文描述
            .str_en_US = "3.UI FPS", // 英文描述
        },
    .menuType = wSlider, // 菜单类型
    .menuPar.wSliderTip_Par =
        {
            .min = 30,                           // 整数最小值
            .max = 120,                          // 整数最大值
            .pvalue = &wegui.setting.ui_fps,     // 当前值
            .End_tip_func = &app_sys_save_ui_fps, // 确认退出 执行一次（保存）
            .tip_string =
                {
                    .str_zh_CN = "UI帧率",    // 中文描述
                    .str_en_US = "UI FPS", // 英文描述
                },
        },
};

// 语言
menu_t m_sys_language = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_language_zh, //(首个)子菜单
    .nextMenu = &m_sys_about,      // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "语言",       // 中文标题
            .str_en_US = "Language", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "2.语言",      // 中文描述
            .str_en_US = "2.Language", // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 中文（勾选=中文，取消=English）
menu_t m_sys_language_zh = {
    .fatherMenu = &m_sys_language, // 父菜单
    .subMenu = 0x00,               //(首个)子菜单
    .nextMenu = 0x00,              // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "中文",      // 中文标题
            .str_en_US = "Chinese", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "1.中文",      // 中文描述
            .str_en_US = "1.Chinese", // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &g_app_sys_lang,           // 复选框控制的数据指针
            .Change_Value = &app_sys_set_lang, // 值被修改 执行一次
        },
};

// 关于设备
menu_t m_sys_about = {
    .fatherMenu = &m_system,       // 父菜单
    .subMenu = &m_sys_about_model, //(首个)子菜单
    .nextMenu = &m_sys_reboot,     // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "关于设备",  // 中文标题
            .str_en_US = "About",  // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.关于设备",  // 中文描述
            .str_en_US = "3.About",   // 英文描述
        },
    .menuType = mList, // 菜单类型
    .menuPar.mList_Par =
        {
            .begin_fun = 0x00, // 菜单进入 执行一次
            .loop_fun = 0x00,  // 菜单功能 持续执行
            .quit_fun = 0x00,  // 菜单退出 执行一次
        },
};

// 型号
menu_t m_sys_about_model = {
    .fatherMenu = &m_sys_about,       // 父菜单
    .subMenu = 0x00,                  //(首个)子菜单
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
            .Press_func = 0x00,            // 按下执行一次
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
    .fatherMenu = &m_sys_about,    // 父菜单
    .subMenu = 0x00,               //(首个)子菜单
    .nextMenu = &m_sys_debug_win,  // 同级下一个菜单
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
            .Press_func = 0x00,              // 按下执行一次
            .Value_string = g_app_sys_version, // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = g_app_sys_version, // 中文描述
                    .str_en_US = g_app_sys_version, // 英文描述
                },
        },
};

// 调试窗口
menu_t m_sys_debug_win = {
    .fatherMenu = &m_sys_about, // 父菜单
    .subMenu = 0x00,            //(首个)子菜单
    .nextMenu = &m_sys_factory, // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "调试窗口", // 中文标题
            .str_en_US = "Debug",    // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "3.调试窗口", // 中文描述
            .str_en_US = "3.Debug",    // 英文描述
        },
    .menuType = wCheckBox, // 菜单类型
    .menuPar.wCheckBox_Par =
        {
            .pstr = &wegui.setting.debug_windows_en, // 复选框控制的数据指针
            .Change_Value = 0x00,                    // 值被修改 执行一次
        },
};

// 恢复出厂（关于设备子项）
menu_t m_sys_factory = {
    .fatherMenu = &m_sys_about, // 父菜单
    .subMenu = 0x00,            //(首个)子菜单
    .nextMenu = 0x00,           // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "恢复出厂",       // 中文标题
            .str_en_US = "Factory Reset", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.恢复出厂",       // 中文描述
            .str_en_US = "4.Factory Reset", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = &app_sys_factory_reset, // 按下执行一次：清除参数记录并回默认值
            .Value_string = 0x00,                 // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = "已恢复出厂",           // 中文描述
                    .str_en_US = "Factory Reset Done", // 英文描述
                },
        },
};

// 重启
menu_t m_sys_reboot = {
    .fatherMenu = &m_system, // 父菜单
    .subMenu = 0x00,         //(首个)子菜单
    .nextMenu = 0x00,        // 同级下一个菜单
    .titel =
        {
            .str_zh_CN = "重启",     // 中文标题
            .str_en_US = "Reboot", // 英文标题
        },
    .discribe =
        {
            .str_zh_CN = "4.重启",    // 中文描述
            .str_en_US = "4.Reboot", // 英文描述
        },
    .menuType = wMessage, // 菜单类型
    .menuPar.wMessage_Par =
        {
            .Press_func = &app_sys_reboot, // 按下执行一次：软件复位
            .Value_string = 0x00,          // 末尾显示的值
            .Tip_string =
                {
                    .str_zh_CN = "重启中...",     // 中文描述
                    .str_en_US = "Rebooting...", // 英文描述
                },
        },
};
