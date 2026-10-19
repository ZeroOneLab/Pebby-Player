#include "app_main.h"

/* 公共层 */
#include "common.h"
#include "error_code.h"

/* 应用层 */
#include "app_config.h"

#if APP_PLAYER_EN
#include "app_player.h"
#endif

#if APP_UI_EN
#include "app_ui.h"
#endif
#if APP_POWER_EN
#include "app_power.h"
#endif
#if APP_STORAGE_PARAM_EN
#include "app_settings_player.h"
#endif


/* 服务层 */
#if APP_PLAYER_EN
#include "audio_svc.h"
#endif
#if APP_EVENT_EN
#include "event_svc.h"
#endif
#include "os_svc.h"                
#define LOG_TAG "app_main"

#include "log_svc.h"               

#if APP_SD0_DEV_EN
#include "fs_svc.h"
#include "fs_vol_svc.h"
#endif

#if APP_USB_EN
#include "usb_svc.h"
#endif

#if APP_USB_MSC_EN
#include "usb_msc_svc.h"
#endif

#if APP_USB_VCP_EN
#include "usb_cdc_if.h"
#endif


#if APP_SENSOR_SERVICE_EN
#include "sensor_svc.h"
#endif

#if APP_SHELL_EN
#include "shell_svc.h"
#endif

#if APP_TIME_EN
#include "time_svc.h"
#endif

#if APP_WDT_EN
#include "wdt_svc.h"
#endif

/* 驱动层 */
#include "board_config.h"               
#include "bsp_delay.h"           
#include "bsp_system.h"   
#include "bsp_clock.h"   

/* 中间件 */
#if APP_I2C_EN
#include "swi2c.h"
#endif


/* C 标准库*/
#include <stdio.h>
#include <string.h>

/* ================================================================
 *  外设实例
 * ================================================================ */

/* ── 按键设备 ── */
#if APP_KEY_EN
#include "key_dev.h"
#if BOARD_KEY_GPIO_EN
static key_gpio_t       s_key0, s_key1, s_key2, s_key3, s_key4;
#define APP_KEY_CREATE()  do { \
    key_gpio_create(&s_key0, APP_KEY0_DEV_NAME, BOARD_KEY_0_GPIO_IDX); \
    key_gpio_create(&s_key1, APP_KEY1_DEV_NAME, BOARD_KEY_1_GPIO_IDX); \
    key_gpio_create(&s_key2, APP_KEY2_DEV_NAME, BOARD_KEY_2_GPIO_IDX); \
    key_gpio_create(&s_key3, APP_KEY3_DEV_NAME, BOARD_KEY_3_GPIO_IDX); \
    key_gpio_create(&s_key4, APP_KEY4_DEV_NAME, BOARD_KEY_4_GPIO_IDX); \
} while(0)
#endif
#endif


/* ── 传感器设备 ── */
#if APP_SENSOR_EN
#include "sensor_dev.h"
#if BOARD_VOLTAGE_0_ADC_EN
#include "adc_voltage.h"
static adc_voltage_t    s_vbat;
#define APP_VBAT_CREATE()  adc_voltage_create(&s_vbat, APP_SENSOR_VBAT_DEV_NAME, \
                                              BOARD_VOLTAGE_0_ADC_IDX,          \
                                              BOARD_VOLTAGE_0_ADC_R1_KOHM,      \
                                              BOARD_VOLTAGE_0_ADC_R2_KOHM)
#endif
#endif

/* ── 音频设备 ── */
#if APP_AUDIO0_DEV_EN
#include "audio_dev.h"
#if BOARD_AUDIO_CODEC_0_I2C_EN
#include "es8388.h"
static es8388_t         s_codec;
#define APP_CODEC_CREATE()  do { \
    es8388_create(&s_codec, APP_AUDIO0_DEV_NAME, BOARD_AUDIO_CODEC_0_I2C_CHANNEL, \
                  BOARD_AUDIO_CODEC_0_I2S_CHANNEL, BOARD_AUDIO_CODEC_0_I2C_ADDR); \
    audio_dev_init(&s_codec.base); \
} while (0)
#endif
#endif

/* ── 存储设备 ── */
#if APP_FLASH0_DEV_EN
#if BOARD_FLASH_INTERNAL_EN
#include "flash_internal.h"
static flash_internal_t s_flash0;
#define APP_FLASH0_CREATE()  flash_internal_create_region(&s_flash0, APP_FLASH0_DEV_NAME, \
                                                          APP_FLASH0_KV_BASE, APP_FLASH0_KV_SIZE)
#endif
#endif

#if APP_SD0_DEV_EN
#include "sd_sdio.h"
static sd_sdio_t        s_sd0;

/* SD 卡文件系统卷描述符（注册给 fs_vol_svc，由其管理生命周期与热插拔） */
static int  sd_vol_init(void)      { return sd_dev_init(&s_sd0.base); }
static void sd_vol_deinit(void)    { sd_dev_deinit(&s_sd0.base); }
static int  sd_vol_available(void) { return sd_dev_is_available(&s_sd0.base); }

static const fs_vol_dev_t s_sd0_vol = {
    .drive        = APP_SD0_DRIVE,
    .init         = sd_vol_init,
    .deinit       = sd_vol_deinit,
    .is_available = sd_vol_available,
    .hotplug      = APP_SD0_HOTPLUG_EN,  
};
#endif

/* ================================================================
 *  按键事件名映射（日志打印用）
 * ================================================================ */

#if APP_KEY_EN
static const char *key_event_str(key_event_t ev)
{
    switch (ev) {
    case KEY_EVENT_PRESS:        return "PRESS";
    case KEY_EVENT_RELEASE:      return "RELEASE";
    case KEY_EVENT_CLICK:        return "CLICK";
    case KEY_EVENT_LONG_PRESS:   return "LONG_PRESS";
    case KEY_EVENT_DOUBLE_CLICK: return "DOUBLE_CLICK";
    case KEY_EVENT_REPEAT:       return "REPEAT";
    default:                     return "NONE";
    }
}
#endif

/* ================================================================
 *  主任务
 * ================================================================ */
static void app_main_task(void *arg)
{
    UNUSED(arg);

    /* ── USB 服务 ── */
#if APP_USB_EN
    LOG_I("[BOOT] USB svc init...");
    if (usb_svc_init() != ERR_OK) {
        LOG_E("[BOOT] USB svc init FAILED");
    }
#if APP_USB_MSC_EN
    else if (usb_msc_svc_init() != ERR_OK) {
        LOG_E("[BOOT] USB msc svc init FAILED");
    }
#endif
#if APP_USB_VCP_EN
    else if (usb_cdc_if_init() != ERR_OK) {
        LOG_E("[BOOT] USB cdc init FAILED");
    } else {
        (void)usb_svc_wait_ready(1000u);   /* 上限 1s；未插线时等满后继续 */
    }
#endif
#endif

    os_svc_task_delay(500); /* 等待 USB 设备枚举完成，避免开机 LOG 丢失 */
		
#if APP_LOG_EN
    log_svc_init();
#endif

#if APP_SHELL_EN
    shell_svc_init();
#endif

    LOG_RAW("\r\n");
    LOG_RAW("============================================================\r\n");
    LOG_RAW("                                                            \r\n");
    LOG_RAW("       ########  ######## ########  ########  ##    ##      \r\n");
    LOG_RAW("       ##     ## ##       ##     ## ##     ##  ##  ##       \r\n");
    LOG_RAW("       ##     ## ##       ##     ## ##     ##   ####        \r\n");
    LOG_RAW("       ########  ######   ########  ########     ##         \r\n");
    LOG_RAW("       ##        ##       ##     ## ##     ##    ##         \r\n");
    LOG_RAW("       ##        ##       ##     ## ##     ##    ##         \r\n");
    LOG_RAW("       ##        ######## ########  ########     ##         \r\n");
    LOG_RAW("                                                            \r\n");
    LOG_RAW("============================================================\r\n");
    LOG_RAW("  # 程序名称: ZO-IOT       \r\n");
    LOG_RAW("  # 固件版本: Ver %-8s     \r\n", APP_FIRMWARE_VERSION);
    LOG_RAW("  # 编译时间: %s %s        \r\n", __DATE__, __TIME__);
    LOG_RAW("  # 设备编号: %-24s        \r\n", bsp_system_get_chip_id());
    LOG_RAW("===============================================================\r\n");
    LOG_RAW("\r\n");
    reset_reason_t reason = bsp_system_get_reset_reason();
    LOG_I("[BOOT] Reset Reason: %s ", bsp_system_get_reset_reason_str(reason));

    /* ── 时钟树自证：实际频率 vs 产品期望值 ── */
    {
        bsp_clock_freq_t clk = bsp_clock_get_freq();
        LOG_I("[BOOT] SYSCLK %lu Hz / HCLK %lu Hz / PCLK1 %lu Hz / PCLK2 %lu Hz",
              (unsigned long)clk.sysclk, (unsigned long)clk.hclk,
              (unsigned long)clk.pclk1, (unsigned long)clk.pclk2);
    }

#if APP_EVENT_EN
    event_svc_init();
#endif

#if APP_WDT_EN
    wdt_svc_init();
#endif

#if APP_TIME_EN
    time_svc_init();
#endif

    /* ================================================================
     *  2. 硬件层初始化（总线 → 设备驱动）
     * ================================================================ */
    /* ── 总线 ── */
#if APP_I2C_EN
    swi2c_init();
#endif

    /* ── 按键设备 ── */
#if APP_KEY_EN
    APP_KEY_CREATE();
#endif

    /* ── 传感器设备 ── */
#if BOARD_VOLTAGE_0_ADC_EN
    APP_VBAT_CREATE();
#endif

    /* ── 音频设备 ── */
#if APP_AUDIO0_DEV_EN
    APP_CODEC_CREATE();
#endif


    /* ── 存储设备 ── */
#if APP_FLASH0_DEV_EN
    APP_FLASH0_CREATE();
#endif

#if APP_SD0_DEV_EN
    sd_sdio_create(&s_sd0, APP_SD0_DEV_NAME,
                   BOARD_SD_0_SDIO_CH, BOARD_SD_0_GPIO_CD_IDX);
    fs_vol_svc_register(&s_sd0_vol);
#endif

    /* ================================================================
     *  3. 服务层初始化
     * ================================================================ */

    /* ── 音乐播放业务装配 ── */
#if APP_PLAYER_EN
    {
        int rc = audio_svc_init();
        if (rc == ERR_OK) rc = app_player_init(&s_codec.base, APP_SD0_DRIVE);
        if (rc != ERR_OK) LOG_E("[BOOT] player init failed: %d", rc);
#if APP_STORAGE_PARAM_EN
        else app_settings_player_init();
#endif
    }
#endif

    /* ── 文件系统卷服务（SD 卡热插拔 + 挂载管理） ── */
#if APP_SD0_DEV_EN
    LOG_I("[BOOT] FS volume svc init...");
    if (fs_vol_svc_init() != ERR_OK) {
        LOG_E("[BOOT] FS volume svc init FAILED");
    }
#endif

    /* ── 传感器统一服务 ── */
#if APP_SENSOR_SERVICE_EN
    if (sensor_svc_init() == ERR_OK) {
#if APP_SENSOR_EN
        if (sensor_svc_register(&s_vbat.base, APP_SENSOR_VBAT_PERIOD_MS, 3) != ERR_OK)
            LOG_E("[BOOT] '%s' register FAILED", APP_SENSOR_VBAT_DEV_NAME);
#endif
    } else {
        LOG_E("sensor_service init failed");
    }
#endif

#if APP_POWER_EN
    app_power_init(&s_vbat.base);
#endif

    LOG_I("[BOOT] all services started");

    /* ── UI 初始化 ── */
#if APP_UI_EN
    app_ui_init();
#endif

#if APP_SENSOR_SERVICE_EN && APP_SENSOR_EN
    LOG_I("[POST] sensor selftest ...");
    float volt;
    if (sensor_svc_read_now(&s_vbat.base) == ERR_OK &&
        sensor_svc_get_channel(&s_vbat.base, SENSOR_DEV_CHAN_VOLTAGE, &volt) == ERR_OK)
        LOG_I("[POST] SYS sample OK: %.2f V", volt);
    else
        LOG_E("[POST] SYS sample FAILED");
#endif

#if APP_TIME_EN
    uint16_t year;
    uint8_t month, day, weekday, h, m, s;
    if ((time_svc_get_date(&year, &month, &day, &weekday) == ERR_OK) &&
        (time_svc_get_time(&h, &m, &s) == ERR_OK)) {
        LOG_I("[TIME] %04u-%02u-%02u %02u:%02u:%02u",
                year, month, day, h, m, s);
    }
#endif

    static uint32_t s_tick = 0;
    static uint32_t s_prev = 0;
    s_prev = os_svc_get_tick_ms();

    while (1) {

        /* ── 10ms 周期：按键扫描（tick 传真实 ms） ── */
#if APP_KEY_EN
        if ((s_tick % 10) == 0) {
            key_scan(&s_key0.base, s_tick);
            key_scan(&s_key1.base, s_tick);
            key_scan(&s_key2.base, s_tick);
            key_scan(&s_key3.base, s_tick);
            key_scan(&s_key4.base, s_tick);
        }
#endif

        /* ── 100ms 周期：按键状态获取 + 有事件才打印 ── */
#if APP_KEY_EN
        if ((s_tick % 100) == 0) {
            key_event_t ev;

            ev = key_get_event(&s_key0.base);
            if (ev != KEY_EVENT_NONE)
                LOG_I("[KEY] %s event=%s", APP_KEY0_DEV_NAME, key_event_str(ev));

            ev = key_get_event(&s_key1.base);
            if (ev != KEY_EVENT_NONE)
                LOG_I("[KEY] %s event=%s", APP_KEY1_DEV_NAME, key_event_str(ev));

            ev = key_get_event(&s_key2.base);
            if (ev != KEY_EVENT_NONE)
                LOG_I("[KEY] %s event=%s", APP_KEY2_DEV_NAME, key_event_str(ev));

            ev = key_get_event(&s_key3.base);
            if (ev != KEY_EVENT_NONE)
                LOG_I("[KEY] %s event=%s", APP_KEY3_DEV_NAME, key_event_str(ev));

            ev = key_get_event(&s_key4.base);
            if (ev != KEY_EVENT_NONE)
                LOG_I("[KEY] %s event=%s", APP_KEY4_DEV_NAME, key_event_str(ev));
        }
#endif

#if APP_POWER_EN
        if ((s_tick % APP_SENSOR_VBAT_PERIOD_MS) == 0u) app_power_update();
        if ((s_tick % 10000u) == 0u) {
            uint8_t percent = app_power_get_percent();
            if (percent == APP_POWER_PERCENT_EXTERNAL) LOG_I("[POWER] external");
            else if (percent) LOG_I("[POWER] battery=%u%%", (unsigned)percent);
            else LOG_W("[POWER] voltage unavailable or below discharge limit");
        }
#endif

        s_tick += 10;
        os_svc_task_delay_until(&s_prev, 10);
    }
}

/* ================================================================
 *  应用入口 —— 创建主任务并启动调度器
 * ================================================================ */

void app_main(void)
{
    os_task_handle_t task;

    bsp_system_init();
    bsp_clock_init();

    task = os_svc_task_create("app_main",
                          app_main_task,
                          NULL,
                          512,
                          OS_PRIO_NORMAL);
    if (!task) {
        LOG_E("app_main task create failed");
				while(1);
    }

    os_svc_start_scheduler();
}
