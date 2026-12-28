/**
 * @file    app_config.h
 * @brief   F401 播放器功能选择、资源预算与产品默认值
 *
 * APP_*_EN 使用 0/1，派生开关由设备或功能选择聚合，判断使用 #if。
 * 实例注册名用 *_DEV_NAME，周期用 *_PERIOD_MS；设备/功能开关与实例配置分块。
 * 预留功能保留入口；当前目标尚未接入的组合在配置检查区明确拒绝启用。
 * 板级接线与芯片容量见 board_config.h，硬件移植还需核对 BSP 和工程项。
 */

#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "board_config.h"

/* 固件标识 */
#define APP_FIRMWARE_VERSION            "2.0.0"
#define APP_PRODUCT_MODEL               "Pebby-Player"

/* 通用基础功能 */
#define APP_LOG_EN                      1               /**< 日志运行开关，不等同于编译移除日志调用 */
#define APP_EVENT_EN                    1
#define APP_SHELL_EN                    1
#define APP_WDT_EN                      1               /**< 独立喂狗任务；业务监督通过注册显式接入 */
#define APP_IDLE_LOW_POWER_EN           1               /**< FreeRTOS tickless；调度器启动后 HAL 时基切到 OS tick */

/* 时间服务 */
#define APP_TIME_EN                     1
#define APP_TIME_DEFAULT_EPOCH          946684800ul     /**< 2000-01-01 00:00:00 */

/* OS 资源与总线 */
#define APP_OS_TICK_HZ                  1000u
#define APP_OS_HEAP_BYTES               (68u * 1024u)   /**< RTOS 堆 */
#define APP_I2C_EN                      (APP_AUDIO0_DEV_EN)

/* 屏幕 UI */
#define APP_UI_EN                       1
#define APP_UI_LANGUAGE_EN_US           0u
#define APP_UI_LANGUAGE_ZH_CN           1u
#define APP_UI_LANGUAGE_DEFAULT         APP_UI_LANGUAGE_ZH_CN
#define APP_UI_FONT_MODE                2               /**< 0=片内基础菜单，1=片内常用，2=基础菜单+浏览器外置字库 */
#define APP_UI_FONT_FILE_PATH           APP_SD_SYSTEM_DIR "/FONT/FONT12.BIN"
#define APP_UI_BRIGHTNESS_DEFAULT       127u            /**< 50%（1~255） */
#define APP_UI_SCREEN_FPS_DEFAULT       60u
#define APP_UI_FPS_DEFAULT              60u
#define APP_UI_MENU_LOOP_DEFAULT        1u              /**< 菜单与文件浏览首尾循环 */
#define APP_UI_SMALL_SECONDS_DEFAULT    1u              /**< 时钟主页缩小秒钟 */
#define APP_UI_HOME_KEY_ICONS_DEFAULT   0u              /**< 时钟主页默认显示“调时”和“菜单” */
#define APP_UI_MENU_NUMBERS_DEFAULT     1u              /**< 菜单与文件列表显示序号 */
#define APP_UI_MENU_ICONS_DEFAULT       1u              /**< 主菜单显示图标 */
/* 三个时间均从最后一次操作起算，0 表示关闭对应计时。 */
#define APP_UI_DIM_MINUTES_DEFAULT      2u
#define APP_UI_OFF_MINUTES_DEFAULT      3u
#define APP_UI_SLEEP_MINUTES_DEFAULT    5u
#define APP_UI_SCREEN_DIM_MAX_MINUTES   60u             /**< 暗屏时间上限，分钟 */
#define APP_UI_SCREEN_OFF_MAX_MINUTES   60u             /**< 熄屏时间上限，分钟 */
#define APP_UI_SCREEN_DIM_BRIGHTNESS    1u              /**< 暗屏固定对比度目标 */
#define APP_UI_WAKE_LOW_DEFAULT         1u              /**< 固定 20% 低电提醒，默认开启 */
#define APP_UI_WAKE_EXTERNAL_DEFAULT    1u
#define APP_UI_WAKE_PLAYER_DEFAULT      1u
#define APP_UI_WAKE_SD_DEFAULT          1u

/* 按键设备注册名 */
#define APP_KEY_EN                      1
#define APP_KEY0_DEV_NAME               "key0"
#define APP_KEY1_DEV_NAME               "key1"
#define APP_KEY2_DEV_NAME               "key2"
#define APP_KEY3_DEV_NAME               "key3"
#define APP_KEY4_DEV_NAME               "key4"

/* 电压采集与电源显示 */
#define APP_SENSOR_EN                   (APP_SENSOR_VBAT_EN || APP_SENSOR_TEMP_EN)
#define APP_SENSOR_SERVICE_EN           (APP_SENSOR_EN)
#define APP_SENSOR_VBAT_EN              1
#define APP_SENSOR_VBAT_DEV_NAME        "vbat"          /**< SYS 分压电压设备 */
#define APP_SENSOR_VBAT_PERIOD_MS       3000u
#define APP_SENSOR_TEMP_EN              1
#define APP_SENSOR_TEMP_DEV_NAME        "chip_temp"     /**< MCU 内部温度传感器 */
#define APP_SENSOR_TEMP_PERIOD_MS       10000u          /**< 芯片温度热惯性大，10s 足够 */
#define APP_POWER_EN                    (APP_SENSOR_SERVICE_EN && APP_SENSOR_VBAT_EN)
#define APP_POWER_EXTERNAL_MV           4300u           /**< SYS 外供判定阈值，需结合实物校准 */

/* 音频与播放器 */
#define APP_AUDIO_EN                    (APP_AUDIO0_DEV_EN)
#define APP_AUDIO0_DEV_EN               1
#define APP_AUDIO_VOLUME_DEFAULT        10u             /**< 设备音量 0~30 */
#define APP_AUDIO0_DEV_NAME             "es8388"
#define APP_PLAYER_EN                   1
#define APP_MEDIA_PATH_BYTES            256u            /**< 音乐和书籍的完整 UTF-8 路径，含盘符和结尾 NUL */
#define APP_MUSIC_PATH_BYTES            APP_MEDIA_PATH_BYTES
#define APP_PLAYER_MODE_DEFAULT         0u              /**< 目录循环 */
#define APP_PLAYER_SCOPE_DEFAULT        0u              /**< 0=当前文件夹，1=全部（含子文件夹） */

/* 存储服务聚合入口；仅 MSC 将 USB 作为存储。 */
#define APP_STORAGE_EN                  (APP_FLASH0_DEV_EN || APP_SD0_DEV_EN || APP_USB_MSC_EN || APP_STORAGE_PARAM_EN)
#define APP_FS_EN                       (APP_SD0_DEV_EN)

/* Boot/KV/App 分区；变更后同步 Boot 布局和 Keil 区域，打包上限从 Keil 读取。 */
#define APP_FLASH0_DEV_EN               1
#define APP_FLASH0_DEV_NAME             "flash0"
#define APP_FLASH_BOOT_SIZE             (32u * 1024u)
#define APP_FLASH0_KV_BASE              (BOARD_CHIP_FLASH_BASE_ADDR + APP_FLASH_BOOT_SIZE)
#define APP_FLASH0_KV_SIZE              (32u * 1024u)
#define APP_FLASH_APP_BASE              (APP_FLASH0_KV_BASE + APP_FLASH0_KV_SIZE)
#define APP_FLASH_APP_SIZE              (448u * 1024u)
#define APP_FLASH_APP_TRAILER_SIZE      16u             /**< 升级协议尾部，与 Boot 格式一致 */
#define APP_FLASH_APP_IROM_SIZE         (APP_FLASH_APP_SIZE - APP_FLASH_APP_TRAILER_SIZE)

/* SD 卡与文件系统 */
#define APP_SD0_DEV_EN                  1
#define APP_SD0_DEV_NAME                "sd0"
#define APP_SD0_DRIVE                   "0:"            /**< FatFs 卷号，与设备实例序号无关 */
#define APP_SD0_HOTPLUG_EN              1
#define APP_SD_SYSTEM_NAME              "PEBBY_SYSTEM"
#define APP_SD_SYSTEM_DIR               APP_SD0_DRIVE "/" APP_SD_SYSTEM_NAME
#define APP_SD_MUSIC_DIR                APP_SD_SYSTEM_DIR "/MUSIC"

/* KV 参数持久化 */
#define APP_STORAGE_PARAM_EN            1
#define APP_STORAGE_PARAM_STORE_NAME    "param"
#define APP_STORAGE_PARAM_PARTITION     "kv"

/* USB 功能 */
#define APP_USB_EN                      (APP_USB_MSC_EN || APP_USB_VCP_EN || APP_USB_AUDIO_EN)
#define APP_USB_MSC_EN                  (APP_USB_MSC_SD_EN)
#define APP_USB_VCP_EN                  (APP_LOG_USB_CDC_EN || APP_SHELL_USB_CDC_EN)
#define APP_USB_CDC_DEFAULT             0u              /**< 虚拟串口通信，按需从连接电脑菜单开启 */
#define APP_USB_MSC_SD_EN               1
#define APP_USB_MSC_IO_BYTES            2048u           /**< 每批四个 SD 扇区 */
#define APP_USB_AUDIO_EN                1               /**< 编译 USB 声卡，支持手动或连接时自动开启 */
#define APP_LOG_USB_CDC_EN              (APP_LOG_EN)
#define APP_SHELL_USB_CDC_EN            (APP_SHELL_EN)
#define APP_USB_BOOT_WAIT_MS            1000u           /**< 开机 USB 日志等待预算（ms）；0 不等待 */
#define APP_USB_GATE_BY_POWER           1               /**< 1=USB 需求还须满足外供；0=不限制供电来源 */
#define APP_SHELL_USB_WRITE_TIMEOUT_MS  50u             /**< 单次输出等锁、等队列的总预算 */

/* 当前目标支持边界 */
#if APP_IDLE_LOW_POWER_EN && (APP_OS_TICK_HZ != 1000u)
#error "Tickless requires the current 1000Hz OS tick"
#endif

/* 分区必须符合真实擦除几何；变更时同步核对独立 Boot 布局与 Keil 链接区域。 */
#if APP_FLASH_BOOT_SIZE == 0 || (APP_FLASH_BOOT_SIZE % BOARD_CHIP_FLASH_ERASE_GRAN) != 0
#error "Boot reservation must contain complete flash sectors"
#endif
#if APP_FLASH0_KV_SIZE < (2u * BOARD_FLASH_ERASE_GRAN) || (APP_FLASH0_KV_SIZE % BOARD_FLASH_ERASE_GRAN) != 0
#error "KV storage requires at least two complete erase blocks"
#endif
#if (APP_FLASH_BOOT_SIZE + APP_FLASH0_KV_SIZE) > BOARD_CHIP_FLASH_SMALL_AREA_SIZE
#error "KV must stay within the uniform small-sector area"
#endif
#if APP_FLASH_APP_SIZE <= APP_FLASH_APP_TRAILER_SIZE || \
    (APP_FLASH_APP_BASE + APP_FLASH_APP_SIZE) != (BOARD_CHIP_FLASH_BASE_ADDR + BOARD_CHIP_FLASH_TOTAL_SIZE)
#error "App capacity and physical Flash end must agree, with room for the trailer"
#endif

/* 功能依赖 */
#if APP_STORAGE_PARAM_EN && !APP_FLASH0_DEV_EN
#error "Parameter persistence requires APP_FLASH0_DEV_EN"
#endif
#if APP_PLAYER_EN && (!APP_AUDIO0_DEV_EN || !APP_SD0_DEV_EN || !APP_EVENT_EN)
#error "APP_PLAYER_EN requires audio, SD and event services"
#endif
#if APP_USB_AUDIO_EN && !APP_AUDIO0_DEV_EN
#error "APP_USB_AUDIO_EN requires the audio output device"
#endif
#if APP_USB_MSC_SD_EN && !APP_SD0_DEV_EN
#error "APP_USB_MSC_SD_EN requires APP_SD0_DEV_EN"
#endif
#if APP_UI_EN && (!APP_KEY_EN || !APP_TIME_EN)
#error "UI requires key and time services"
#endif
#if APP_KEY_EN && !BOARD_KEY_GPIO_EN
#error "Keys require the board GPIO key implementation"
#endif
#if APP_SENSOR_VBAT_EN && !BOARD_VOLTAGE_0_ADC_EN
#error "Voltage sensing requires the board ADC device"
#endif
#if APP_SENSOR_TEMP_EN && !BOARD_TEMP_0_ADC_EN
#error "Chip temperature requires the board internal temperature sensor"
#endif
#if APP_AUDIO0_DEV_EN && !BOARD_AUDIO_CODEC_0_I2C_EN
#error "Audio device requires the board codec"
#endif
#if APP_FLASH0_DEV_EN && !BOARD_FLASH_INTERNAL_EN
#error "Flash device requires internal flash support"
#endif

/* 资源预算、周期与默认值 */
/* 当前周期接口保存 32 位毫秒相位，要求与 32 位 OS tick 同步回绕。 */
#if APP_OS_TICK_HZ != 1000u
#error "The current F401 product requires 1000Hz for millisecond-based periodic scheduling"
#endif
#if APP_OS_HEAP_BYTES == 0 || APP_OS_HEAP_BYTES >= BOARD_RAM_SIZE
#error "OS heap budget must leave RAM for static data and the main/interrupt stack"
#endif
#if APP_SENSOR_VBAT_EN && (APP_SENSOR_VBAT_PERIOD_MS == 0 || (APP_SENSOR_VBAT_PERIOD_MS % 10u) != 0)
#error "Voltage sampling period must be a positive multiple of 10ms"
#endif
#if APP_SENSOR_TEMP_EN && (APP_SENSOR_TEMP_PERIOD_MS == 0 || (APP_SENSOR_TEMP_PERIOD_MS % 10u) != 0)
#error "Temperature sampling period must be a positive multiple of 10ms"
#endif
#if APP_UI_EN && APP_UI_LANGUAGE_DEFAULT != APP_UI_LANGUAGE_EN_US && APP_UI_LANGUAGE_DEFAULT != APP_UI_LANGUAGE_ZH_CN
#error "Unsupported default UI language"
#endif
#if APP_UI_EN && (APP_UI_BRIGHTNESS_DEFAULT < 1u || APP_UI_BRIGHTNESS_DEFAULT > 255u || \
    APP_UI_SCREEN_FPS_DEFAULT < 30u || APP_UI_SCREEN_FPS_DEFAULT > 120u || \
    APP_UI_FPS_DEFAULT < 30u || APP_UI_FPS_DEFAULT > 120u)
#error "Default UI settings are outside the supported range"
#endif
#if APP_UI_EN && APP_UI_MENU_LOOP_DEFAULT > 1u
#error "Default menu loop must be 0 or 1"
#endif
#if APP_UI_EN && (APP_UI_DIM_MINUTES_DEFAULT > APP_UI_SCREEN_DIM_MAX_MINUTES || \
    APP_UI_OFF_MINUTES_DEFAULT > APP_UI_SCREEN_OFF_MAX_MINUTES || \
    APP_UI_SLEEP_MINUTES_DEFAULT > APP_UI_SCREEN_OFF_MAX_MINUTES || \
    (APP_UI_OFF_MINUTES_DEFAULT && APP_UI_DIM_MINUTES_DEFAULT >= APP_UI_OFF_MINUTES_DEFAULT))
#error "Invalid default display timeouts"
#endif
#if APP_USB_CDC_DEFAULT > 1u
#error "Default USB CDC setting must be 0 or 1"
#endif
#if APP_UI_EN && (APP_UI_SMALL_SECONDS_DEFAULT > 1u || APP_UI_HOME_KEY_ICONS_DEFAULT > 1u || \
                  APP_UI_MENU_NUMBERS_DEFAULT > 1u || APP_UI_MENU_ICONS_DEFAULT > 1u)
#error "Default UI style switches must be 0 or 1"
#endif
#if APP_UI_SCREEN_DIM_MAX_MINUTES == 0 || APP_UI_SCREEN_DIM_MAX_MINUTES > 60u || \
    APP_UI_SCREEN_OFF_MAX_MINUTES == 0 || APP_UI_SCREEN_OFF_MAX_MINUTES > 60u
#error "Screen-off time limits must be in 1..60 minutes"
#endif
#if APP_UI_SCREEN_DIM_BRIGHTNESS < 1u || APP_UI_SCREEN_DIM_BRIGHTNESS > 255u
#error "Dim brightness must be in 1..255"
#endif
#if APP_PLAYER_EN && APP_PLAYER_MODE_DEFAULT > 3u
#error "Default player mode must be in 0..3"
#endif
#if APP_PLAYER_EN && APP_PLAYER_SCOPE_DEFAULT > 1u
#error "Default player scope must be 0 or 1"
#endif
#if APP_AUDIO_EN && APP_AUDIO_VOLUME_DEFAULT > 30u
#error "Default device volume must be in 0..30"
#endif

#endif /* APP_CONFIG_H */
