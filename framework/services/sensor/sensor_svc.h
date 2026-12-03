/**
 * @file    sensor_svc.h
 * @brief   传感器统一服务 —— 生命周期管理（自动 init / 周期读取 / 失败退避恢复）
 *
 * 设计要点：
 *  - 服务任务全程持内部互斥锁、直接操作注册表跑状态机（快照/回写已废弃）；
 *  - 慢速/高频传感器（GNSS、风速、独占采样的 IMU 等）应走 register_external 或独立任务，
 *    避免长时间持锁阻塞 get_channel / register / unregister 等调用。
 *
 * 使用约束（契约）：
 *  - 驱动层（sensor_dev_ops 的 init/read/deinit/channel_get）禁止回调本服务的任何 API：
 *    互斥锁非递归，同任务重入会永久阻塞；驱动与服务是单向调用关系；
 *  - channel_get 必须只读驱动内部缓存、不得访问总线：get_channel 在锁外调用它，
 *    若其访问总线会与服务任务的 read 并发冲突。
 */

#ifndef SENSOR_SVC_H
#define SENSOR_SVC_H

#include <stdint.h>
#include "sensor_dev.h"
#include "error_code.h"

/* ================================================================
 *  枚举
 * ================================================================ */

/** @brief 传感器设备状态（由 sensor_svc 服务层管理） */
typedef enum {
    SENSOR_DEV_STAT_UNINITED = 0, /**< 未初始化               */
    SENSOR_DEV_STAT_READY    = 1, /**< 就绪，可正常读取        */
    SENSOR_DEV_STAT_ERROR    = 2, /**< 异常，已 deinit，等待恢复 */
} sensor_dev_status_t;

/* ================================================================
 *  公开 API
 * ================================================================ */

/**
 * @brief   初始化传感器服务（创建任务 + 互斥锁，幂等）
 * @param   无
 * @retval  ERR_OK:      成功
 * @retval  ERR_NO_MEM:  任务或互斥锁创建失败
 */
int sensor_svc_init(void);

/**
 * @brief   注册传感器，由服务接管其生命周期和定时读取
 * @param   [in] sensor:         传感器设备指针
 * @param   [in] period_ms:      读取周期（毫秒），读取成功后的正常节奏
 * @param   [in] max_fail_count: 连续读取失败阈值。未达阈值前保持正常周期重试；
 *                               达到后进入 ERROR 状态（停止读取，按退避间隔自动 reinit 恢复）
 * @retval  ERR_OK:         成功
 * @retval  ERR_NOT_READY:  服务未初始化
 * @retval  ERR_EXIST:      传感器已注册
 * @retval  ERR_FULL:       注册表已满
 * @note    注册时传感器处于 UNINITED 状态，服务会在首次 tick 自动执行 init。
 *          两阶段失败语义：连续失败 < max_fail 时按正常周期重试（不拉长间隔）；
 *          连续失败达 max_fail 进 ERROR 并 deinit，ERROR 后按退避间隔 reinit 恢复，
 *          reinit 成功即还原为正常周期，成功读取即清零连续失败计数。
 */
int sensor_svc_register(sensor_dev_base_t *sensor, uint32_t period_ms,
                            uint8_t max_fail_count);

/**
 * @brief   注册「外部驱动采样」传感器：由服务统一管理生命周期，但不调度采样
 *
 * 适用场景：独占采样/高频采样的设备（如 app_swing 独占的 MPU6500），
 * 需要 sensor_svc 统一管理生命周期（自动 init / 失败重试 / 状态上报），
 * 但采样由外部任务负责（避免双读）。
 *
 * 服务行为（与普通注册一致的生命周期管理）：
 *   - 首次 tick 自动 init（UNINITED → READY/ERROR）；
 *   - READY 后不自行 read，等待外部驱动上报 sensor_svc_external_read_report；
 *   - 连续失败达 max_fail_count → 自动 deinit 并进入 ERROR；
 *   - ERROR 按退避间隔自动重新 init（retry_period_ms 为退避基准，成功即还原）。
 *
 * @param [in] sensor:          传感器设备指针
 * @param [in] retry_period_ms: 退避基准周期（ms）：仅用于 ERROR 恢复退避计算
 *                              （第 1 次失败按本值，之后每次 +本值，封顶 ×12），
 *                              与外部采样节奏无关
 * @param [in] max_fail_count:  连续读取失败阈值，达到后进入 ERROR 状态
 * @retval ERR_OK / ERR_NOT_READY / ERR_EXIST / ERR_FULL
 */
int sensor_svc_register_external(sensor_dev_base_t *sensor, uint32_t retry_period_ms,
                                 uint8_t max_fail_count);

/**
 * @brief   外部驱动上报一次读取结果（external 模式的成败通知）
 * @param   [in] sensor:  已以 external 模式注册的传感器
 * @param   [in] fails:   0 = 本次读取成功（清零连续失败计数）；
 *                        >0 = 本次读取失败，连续失败计数 +fails
 *                        （达到 max_fail_count 自动进入 ERROR 并 deinit，由服务退避重试）
 * @retval  ERR_OK:        成功
 * @retval  ERR_NOT_FOUND: 未注册 / 非 external 模式
 */
int sensor_svc_external_read_report(sensor_dev_base_t *sensor, uint8_t fails);

/**
 * @brief   立即采样一次（不等周期，供开机自检 / 按需读取使用）
 * @param   [in] sensor: 已注册的传感器
 * @retval  ERR_OK:         采样成功，驱动缓存已更新
 * @retval  ERR_PARAM:      参数无效
 * @retval  ERR_NOT_READY:  服务未初始化 / 传感器处于 ERROR（等待服务退避恢复）
 * @retval  ERR_NOT_FOUND:  传感器未注册
 * @retval  ERR_BUSY:       服务忙：等待服务锁超时（服务任务正占用总线）
 * @retval  其他负值:       驱动 init / read 返回的错误
 * @note    未初始化的传感器会先补一次 init 再采样，因此调用方无需等待服务任务首次 tick；
 *          ERROR 状态不在本函数内重试，启动时序与失败恢复仍由服务任务负责。
 *          与周期采样共用同一把锁，因此"慢速阻塞型"传感器（如 RS-485 风速）
 *          调用本函数会占用调用者（含 UI 任务）一个读周期；等待服务锁有上限，
 *          超时返回 ERR_BUSY，不会无限阻塞，应仅在自检、进入相关页面等
 *          "用户预期等待"的场景调用；周期数据请走 sensor_svc_get_channel。
 *          采样成败会同步更新服务的连续失败计数与状态机（达阈值同样进入 ERROR）。
 */
int sensor_svc_read_now(sensor_dev_base_t *sensor);

/** @brief 尝试立即采样，服务锁忙时直接返回 ERR_BUSY。 */
int sensor_svc_try_read_now(sensor_dev_base_t *sensor);

/**
 * @brief   注销传感器
 * @param   [in] sensor: 传感器设备指针
 * @retval  ERR_OK:         成功
 * @retval  ERR_NOT_READY:  服务未初始化
 * @retval  ERR_NOT_FOUND:  传感器未注册
 */
int sensor_svc_unregister(sensor_dev_base_t *sensor);

/**
 * @brief   按通道获取传感器最新值（不触发采样，从驱动缓存读取）
 * @param   [in]  sensor: 传感器设备指针（必须已注册）
 * @param   [in]  ch:     测量通道
 * @param   [out] val:    传感器数值（数据类型由通道约定：数值通道 float*，字符串通道 const char**）
 * @retval  ERR_OK:         成功
 * @retval  ERR_NOT_FOUND:  传感器未注册
 * @retval  ERR_NOT_READY:  传感器未就绪（仍在 ERROR 状态）
 * @retval  其他负值:        sensor_dev_channel_get 返回的错误
 * @note    本函数线程安全，可在任何任务中调用。
 *          数据来自驱动内部缓存（sensor_dev_read 后更新）。
 */
int sensor_svc_get_channel(sensor_dev_base_t *sensor, sensor_dev_channel_t ch, void *val);

/**
 * @brief   非阻塞读取最近一次成功采样的缓存值与序号
 * @param   [in] sensor: 已注册的传感器
 * @param   [in] ch: 测量通道
 * @param   [out] val: 通道输出，类型同 get_channel
 * @param   [out] sequence: 非零成功采样序号；相同序号表示同一份缓存
 * @retval  ERR_OK 成功
 * @retval  ERR_NOT_READY 尚无成功采样、最近采样失败或设备未就绪
 * @retval  ERR_BUSY 服务锁忙，稍后重试
 * @retval  ERR_PARAM 参数为空
 * @retval  ERR_NOT_FOUND 传感器未注册
 * @note    通道读取错误原样返回；持服务锁读取缓存，驱动 channel_get 不得访问总线或回调本服务。
 */
int sensor_svc_get_sample(sensor_dev_base_t *sensor, sensor_dev_channel_t ch,
                          void *val, uint32_t *sequence);

/**
 * @brief   获取传感器当前状态
 * @param   [in] sensor: 传感器设备指针（必须已注册）
 * @param   [out] status: 状态枚举值
 * @retval  ERR_OK:         成功
 * @retval  ERR_PARAM:      参数无效
 * @retval  ERR_NOT_FOUND:  传感器未注册
 */
int sensor_svc_get_status(sensor_dev_base_t *sensor, sensor_dev_status_t *status);

#endif /* SENSOR_SVC_H */
