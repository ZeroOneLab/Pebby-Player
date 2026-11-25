#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdint.h>
#include "app_config.h"

/**
 * @brief   创建应用主任务并启动 RTOS 调度器（通常不返回）
 * @param   无
 * @retval  无
 */
void app_main(void);

#if APP_UI_EN && APP_PLAYER_EN
typedef enum {
    APP_PLAYER_STARTUP_OK,
    APP_PLAYER_STARTUP_AUDIO_FAILED,
    APP_PLAYER_STARTUP_FAILED,
} app_player_startup_status_t;

/** 启动阶段记录的播放链路初始化结果，在创建 UI 任务前确定。 */
app_player_startup_status_t app_player_startup_status(void);
#endif

#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
/** 在播放器和卷空闲时进入一段 Stop，RTC 分段返回后保持音频待机。 */
int app_system_idle_stop(uint16_t max_ms, uint8_t *key_wake);
/** 退出整机休眠时恢复静音待播，失败可重试。 */
int app_system_idle_resume(void);
#endif

/**
 * @brief   提交读卡器开关请求；开启时后台按需启动 USB 并等待主机枚举
 * @param   [in] enabled: 0=关闭读卡器，非 0=打开
 * @retval  ERR_OK         请求已受理或关闭已完成
 * @retval  ERR_NOT_READY  设备、卷服务或外供未就绪
 * @retval  ERR_BUSY       生命周期锁不可用
 * @retval  ERR_NOT_SUPPORT  未编译读卡器
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @retval  其他错误码     介质服务或 USB 停止失败
 * @note    任务上下文。开启请求在 3 秒内完成枚举后才暂停本地卷，失败自动取消；
 *          未连接电脑不占用本地卷。关闭最后一项功能后停止整个 USB。
 */
int app_usb_reader_set(uint8_t enabled);

/**
 * @brief   查询读卡器请求开关（含等待枚举）；失败、失去外供或主机弹出后清零
 * @param   [out] enabled: 0 关闭，1 请求开启或已开启
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      输出指针为空
 * @retval  ERR_NOT_READY  应用 USB 管理尚未初始化
 * @retval  ERR_BUSY       状态正在切换，输出保持原值
 * @retval  ERR_NOT_SUPPORT  未编译读卡器
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int app_usb_reader_get(uint8_t *enabled);

#if APP_USB_AUDIO_EN
/** @brief 申请或关闭声卡；开启前必须释放本地播放与读卡器。 */
int app_usb_audio_set(uint8_t enabled);

/** @brief 读取声卡开关请求，含等待 USB 枚举的阶段。 */
int app_usb_audio_get(uint8_t *enabled);
#endif

/** @brief USB 控制器仍在运行时返回非零，用于 Stop 门禁。 */
uint8_t app_usb_is_active(void);

/**
 * @brief   UI 任务周期处理读卡器枚举和主机弹出；无 UI 构建由主任务处理
 * @param   无
 * @retval  1 本次轮询因主机弹出而关闭读卡器；0 无弹出处理
 * @note    无请求或未枚举时立即返回；交接时沿用卷卸载的清理等待。
 *          不在 ISR 中执行；未编译 USB/MSC 时不做操作。
 */
uint8_t app_usb_reader_poll(void);

#endif
