/**
 * @file    app_settings_usb.h
 * @brief   USB 虚拟串口与声卡音量设置
 */
#ifndef APP_SETTINGS_USB_H
#define APP_SETTINGS_USB_H

#include <stdint.h>
#include "app_config.h"

/**
 * @brief   USB 启动前加载开关；缺失或非法记录默认开启，不写默认记录
 * @param   无
 * @retval  ERR_OK         已加载；禁用持久化时使用 RAM 默认值
 * @retval  ERR_NOT_READY  存储不可用，已应用默认值
 * @retval  ERR_NOT_SUPPORT  未编译 CDC 或声卡设置
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @retval  其他错误码 参数组加载或通信开关设置失败
 * @note    初始化后由 UI 任务串行调用 set/reset，重复初始化不重新加载。
 */
int app_settings_usb_init(void);

/**
 * @brief   查询实际通信开关；可在未插 USB 时查询
 * @param   无
 * @retval  1 开启（默认）
 * @retval  0 关闭或未编译 CDC
 */
uint8_t app_settings_usb_get_enabled(void);

/**
 * @brief   保存并应用通信开关；保存失败时保留原状态，不要求 USB 已连接
 * @param   [in] enabled: 0 关闭，1 开启
 * @retval  ERR_OK         成功；禁用持久化时仅 RAM 生效
 * @retval  ERR_PARAM      超出 0/1
 * @retval  ERR_NOT_READY  尚未初始化或存储不可用
 * @retval  ERR_NOT_SUPPORT  未编译 CDC
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @retval  其他错误码 保存失败
 */
int app_settings_usb_set_enabled(uint8_t enabled);

/**
 * @brief   恢复虚拟串口开关和声卡音量的默认值
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  尚未初始化或存储不可用
 * @retval  ERR_NOT_SUPPORT  未编译 CDC
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @retval  其他错误码 删除记录失败
 */
int app_settings_usb_reset(void);

#if APP_USB_AUDIO_EN
/* UI 滑条实时预览，结束编辑时保存；设置可在 USB 离线时调整。 */
uint8_t app_settings_usb_get_audio_volume(void);
void app_settings_usb_set_audio_volume(uint8_t volume);
int app_settings_usb_save_audio_volume(void);
#endif

#endif /* APP_SETTINGS_USB_H */
