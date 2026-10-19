/**
 * @file    app_config.h
 * @brief   产品功能宏开关 —— 按产品型号裁剪固件功能
 *
 * 命名规则：APP_<功能>_<属性>
 *  - 功能宏（无 _DEV）：声明功能是否启用，framework/服务/命令只引用此层；
 *    多实例功能自动聚合（禁止手动修改），无实例功能为手动开关
 *  - 设备实例宏：_DEV_EN 实例使能（显式 0/1） + _DEV_NAME 注册名，仅产品创建实例时使用
 *  - 实例序号从 0 开始、统一编号（led0 / net0 / sd0 ...），新增实例只增不改
 *  - 周期宏以 _PERIOD_MS 结尾
 *
 * 结构约定：
 *  - 大类以「功能」命名（如：人机交互功能 / 网络功能）
 *  - 大类内部以「── 聚合 ──」（自动派生）开头，随后为各实例小节
 *  - 多实例类别：功能宏 = 自动聚合（只读）；实例宏 = 手动开关 + 参数
 *  - 设备注册名（_DEV_NAME）归应用层定义：随产品语义走，与硬件选型解耦
 *  - 顺序：通用基础在最前，基础设施与预留区在最后
 *
 * 判断开关一律使用 #if（派生宏恒定有定义），禁止使用 #ifdef。
 * 换硬件只需改宏的值，宏名不变，所有引用处自动跟随。
 * 禁止在其他位置（Keil Preprocessor Definitions / 代码中）重复定义这些宏。
 */

#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "partition_map.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================================================================
 *  固件标识
 * ================================================================ */

#define APP_FIRMWARE_VERSION            "0.0.6"     	/**< @brief 当前固件版本号 */
#define APP_PRODUCT_MODEL               "Pebby-Player" 	/**< @brief 产品型号 */

/* ================================================================
 *  通用基础功能
 * ================================================================ */
#define APP_LOG_EN                      1               /**< @brief 日志服务使能 */
#define APP_EVENT_EN                    1               /**< @brief 事件服务使能 */
#define APP_SHELL_EN                    1               /**< @brief 调试终端使能 */
#define APP_WDT_EN                      0               /**< @brief 看门狗服务使能 */
#define APP_IDLE_LOW_POWER_EN           0               /**< @brief 空闲低功耗使能 */


/* ================================================================
 *  时间服务
 * ================================================================ */
#define APP_TIME_EN                     1               /**< @brief 时间服务使能 */
#define APP_TIME_DEFAULT_EPOCH          1767225600ul    /**< @brief 首次上电默认时间戳（2026-01-01 00:00:00） */


/* ================================================================
 *  屏幕 UI
 * ================================================================ */
#define APP_UI_EN                       1               /**< @brief 屏幕 UI 使能 */


/* ================================================================
 *  人机交互功能
 * ================================================================ */
/* ── 按键 ── */
#define APP_KEY_EN                      1               /**< @brief 按键功能使能 */
#define APP_KEY0_DEV_NAME               "key0"          /**< @brief 按键0 设备注册名称 */
#define APP_KEY1_DEV_NAME               "key1"          /**< @brief 按键1 设备注册名称 */
#define APP_KEY2_DEV_NAME               "key2"          /**< @brief 按键2 设备注册名称 */
#define APP_KEY3_DEV_NAME               "key3"          /**< @brief 按键3 设备注册名称 */
#define APP_KEY4_DEV_NAME               "key4"          /**< @brief 按键4 设备注册名称 */


/* ================================================================
 *  传感器功能
 * ================================================================ */
/* ── 聚合 ── */
#define APP_SENSOR_EN                   (APP_SENSOR_VBAT_EN)   /**< @brief 传感器使能（自动聚合） */
#define APP_SENSOR_SERVICE_EN           (APP_SENSOR_EN)        /**< @brief 传感器统一服务使能（随设备自动使能） */

/* ── SYS 电压采集（PA6 分压，沿用 vbat 设备注册名） ── */
#define APP_SENSOR_VBAT_EN              1               /**< @brief 电压采集使能 */
#define APP_SENSOR_VBAT_DEV_NAME        "vbat"          /**< @brief 电压采集设备注册名称 */
#define APP_SENSOR_VBAT_PERIOD_MS       1000u           /**< @brief 电压采集周期（ms） */


/* ── 电源显示：SYS 只能推断供电来源，不能报告充电/充满 ── */
#define APP_POWER_EN                    (APP_SENSOR_SERVICE_EN && APP_SENSOR_VBAT_EN) /**< @brief 电源状态使能 */
#define APP_POWER_EXTERNAL_MV           4300u           /**< @brief SYS 外部供电判定电压，需实测校准 */


/* ================================================================
 *  音频功能
 * ================================================================ */
/* ── 聚合 ── */
#define APP_AUDIO_EN                    1               /**< @brief 音频功能使能（编解码器控制通路） */

/* ── 音频编解码器 ── */
#define APP_AUDIO0_DEV_EN               1               /**< @brief 音频编解码器使能 */
#define APP_AUDIO0_DEV_NAME             "es8388"        /**< @brief 音频编解码器注册名称 */

#define APP_PLAYER_EN                   1               /**< @brief SD 卡音乐播放器使能 */
#define APP_PLAYER_VOLUME_DEFAULT       16u             /**< @brief 播放器默认音量（0~33） */



/* ================================================================
 *  存储功能
 * ================================================================ */
/* ── 聚合 ── */
#define APP_STORAGE_EN                  (APP_FLASH0_DEV_EN || APP_SD0_DEV_EN || APP_USB_EN || APP_STORAGE_PARAM_EN)  /**< @brief 存储使能（自动聚合） */
#define APP_FS_EN                       (APP_SD0_DEV_EN)   /**< @brief 文件系统服务使能（随承载介质自动派生） */

/* ── Flash 存储 ── */
#define APP_FLASH0_DEV_EN               1               /**< @brief Flash 存储使能 */
#define APP_FLASH0_DEV_NAME             "flash0"        /**< @brief Flash 设备注册名 */
#define APP_FLASH0_KV_OFFSET            FLASH_KV_OFFSET /**< @brief KV 分区偏移（字节） */
#define APP_FLASH0_KV_BASE              (FLASH_BASE_ADDR + APP_FLASH0_KV_OFFSET) /**< @brief KV 分区绝对地址 */
#define APP_FLASH0_KV_SIZE              FLASH_KV_SIZE   /**< @brief KV 分区大小（字节） */

/* ── SD 卡 ── */
#define APP_SD0_DEV_EN                  1               /**< @brief SD 卡 + FATFS 文件系统使能 */
#define APP_SD0_DEV_NAME                "sd0"           /**< @brief SD 卡设备注册名称 */
#define APP_SD0_DRIVE                   "0:"            /**< @brief SD 卡文件系统盘符（FatFs 卷号，与实例序号无关） */
#define APP_SD0_HOTPLUG_EN              1               /**< @brief SD 卡热插拔检测使能 */

/* ── KV 参数库服务 ── */
#define APP_STORAGE_PARAM_EN            1               /**< @brief 参数持久化使能 */
#define APP_STORAGE_PARAM_STORE_NAME    "param"         /**< @brief 参数库逻辑名 */
#define APP_STORAGE_PARAM_PARTITION     "kv"            /**< @brief 参数库存储分区名 */

/* 依赖校验：KV 参数库建在 flash0 的 kv 分区上 */
#if APP_STORAGE_PARAM_EN && !APP_FLASH0_DEV_EN
#error "APP_STORAGE_PARAM_EN 依赖 APP_FLASH0_DEV_EN"
#endif


/* ================================================================
 *  USB 功能
 * ================================================================ */
/* ── 聚合 ── */
#define APP_USB_EN                      (APP_USB_MSC_EN || APP_USB_VCP_EN)               /**< @brief USB 功能使能（自动聚合） */

/* ── U 盘（MSC 大容量存储） ── */
#define APP_USB_MSC_EN                  (APP_USB_MSC_SD_EN)     /**< @brief U 盘（MSC）功能使能（自动聚合） */
#define APP_USB_MSC_SD_EN               0               /**< @brief SD 卡 U 盘使能 */

/* ── 虚拟串口（CDC） ── */
#define APP_USB_VCP_EN                  0               /**< @brief USB 虚拟串口使能 */

/* 依赖校验：U 盘介质须存在 */
#if APP_PLAYER_EN && (!APP_AUDIO_EN || !APP_AUDIO0_DEV_EN || !APP_SD0_DEV_EN || !APP_EVENT_EN)
#error "APP_PLAYER_EN requires audio, SD and event services"
#endif

#if APP_USB_MSC_SD_EN && !APP_SD0_DEV_EN
#error "APP_USB_MSC_SD_EN 依赖 APP_SD0_DEV_EN"
#endif

/* ================================================================
 *  基础设施
 * ================================================================ */
/* ── I2C 总线 ── */
#define APP_I2C_EN                      (1)   /**< @brief I2C 总线使能 */


/* ================================================================
 *  应用层功能
 * ================================================================ */


#ifdef __cplusplus
}
#endif

#endif /* APP_CONFIG_H */

