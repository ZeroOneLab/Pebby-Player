#ifndef APP_USB_H
#define APP_USB_H

#include <stdint.h>
#include "app_config.h"

#if APP_USB_AUDIO_EN
#include "audio_dev.h"
#endif
#if APP_USB_MSC_EN
#include "sd_dev.h"
#endif

#if APP_USB_EN
#if APP_USB_MSC_EN || APP_USB_AUDIO_EN
typedef enum { APP_USB_READER, APP_USB_SOUND } app_usb_target_t;

/** 只读检查，不启动 USB、不接管介质、不停止播放。ERR_NO_DEVICE 表示缺少外供，
 *  ERR_NODEV 表示无 SD 卡，ERR_AGAIN 表示电源或主机状态待确认。 */
int app_usb_check_enable(app_usb_target_t target);
#endif

/** @brief 加载 USB 设置、创建生命周期锁并处理冷启动请求。 */
void app_usb_init(void);

/** @brief 在主任务中周期推进 USB 启停与模式切换。 */
void app_usb_update(void);

#if APP_USB_AUDIO_EN
/** @brief 在创建 UI 任务前绑定已初始化的音频输出。 */
void app_usb_set_audio_device(audio_dev_base_t *dev);
#endif

#if APP_USB_MSC_EN
/** @brief 在卷服务就绪后绑定读卡器使用的 SD 设备。 */
int app_usb_set_sd_device(sd_dev_t *dev);
#endif

#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
/** @brief USB 空闲时持锁返回 ERR_OK，调用方在 Stop 结束后释放。 */
int app_usb_idle_acquire(void);

/** @brief 释放 app_usb_idle_acquire 成功取得的锁。 */
void app_usb_idle_release(void);
#endif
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
/** @brief 启停声卡播放，开启前必须释放本地播放与读卡器，关闭等待 DMA 收尾。 */
int app_usb_audio_set(uint8_t enabled);

/** @brief 读取声卡开关请求，含等待 USB 枚举的阶段。 */
int app_usb_audio_get(uint8_t *enabled);

/** @brief 声卡模式已启用且主机已完成配置时返回非零。 */
uint8_t app_usb_audio_is_ready(void);
#endif

#if APP_USB_EN
/** @brief USB 控制器仍在运行时返回非零，用于 Stop 门禁。 */
uint8_t app_usb_is_active(void);
#endif

/**
 * @brief   UI 任务周期处理读卡器枚举和主机弹出；无 UI 构建由主任务处理
 * @param   无
 * @retval  1 主机已弹出并交还本地卷；0 未弹出；负值表示已弹出但本地卷恢复失败
 * @note    无请求或未枚举时立即返回；交接时沿用卷卸载的清理等待。
 *          不在 ISR 中执行；未编译 USB/MSC 时不做操作。
 */
int app_usb_reader_poll(void);

#endif
