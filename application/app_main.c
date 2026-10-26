/**
 * @file    app_main.c
 * @brief   产品设备装配、服务启动与周期任务
 */

#include "app_main.h"

#include <stddef.h>

#include "app_config.h"
#include "common.h"
#include "error_code.h"
#include "os_svc.h"

#define LOG_TAG "app_main"
#include "log_svc.h"

#if APP_PLAYER_EN
#include "app_player.h"
#include "audio_svc.h"
#endif
#if APP_UI_EN
#include "app_ui.h"
#endif
#if APP_POWER_EN
#include "app_power.h"
#endif
#if APP_STORAGE_PARAM_EN && APP_PLAYER_EN
#include "app_settings_player.h"
#endif
#if APP_EVENT_EN
#include "event_svc.h"
#endif
#if APP_SD0_DEV_EN
#include "fs_vol_svc.h"
#endif
#if APP_USB_EN
#include "usb_device.h"
#endif
#if APP_USB_MSC_EN
#include "usb_msc_svc.h"
#endif
#if APP_USB_VCP_EN
#include "usbd_cdc_if.h"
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

#include "board_config.h"
#include "bsp_clock.h"
#include "bsp_system.h"
#include "bsp_uart.h"

#if APP_I2C_EN
#include "swi2c.h"
#endif

/* 设备实例与产品绑定 */
#if APP_KEY_EN
#include "key_dev.h"
typedef struct {
    const char *name;
    uint8_t gpio_index;
} app_key_binding_t;

static const app_key_binding_t s_key_bindings[] = {
    { APP_KEY0_DEV_NAME, BOARD_KEY_0_GPIO_IDX },
    { APP_KEY1_DEV_NAME, BOARD_KEY_1_GPIO_IDX },
    { APP_KEY2_DEV_NAME, BOARD_KEY_2_GPIO_IDX },
    { APP_KEY3_DEV_NAME, BOARD_KEY_3_GPIO_IDX },
    { APP_KEY4_DEV_NAME, BOARD_KEY_4_GPIO_IDX },
};
static key_gpio_t s_keys[ARRAY_SIZE(s_key_bindings)];

static int app_keys_create(void)
{
    for (size_t i = 0u; i < ARRAY_SIZE(s_keys); i++) {
        int ret = key_gpio_create(&s_keys[i], s_key_bindings[i].name,
                                  s_key_bindings[i].gpio_index);
        if (ret != ERR_OK)
            return ret;
    }
    return ERR_OK;
}

static const char *key_event_str(key_event_t ev)
{
    switch (ev) {
    case KEY_EVENT_PRESS:        return "PRESS";
    case KEY_EVENT_RELEASE:      return "RELEASE";
    case KEY_EVENT_CLICK:        return "CLICK";
    case KEY_EVENT_LONG_PRESS:   return "LONG_PRESS";
    case KEY_EVENT_DOUBLE_CLICK: return "DOUBLE_CLICK";
    case KEY_EVENT_REPEAT:       return "REPEAT";
    default:                    return "NONE";
    }
}
#endif

#if APP_SENSOR_VBAT_EN
#include "sensor_dev.h"
#include "adc_voltage.h"
static adc_voltage_t s_vbat;
#endif

#if APP_AUDIO0_DEV_EN
#include "audio_dev.h"
#include "es8388.h"
static es8388_t s_codec;

static int app_audio_init(void)
{
    int ret = es8388_create(&s_codec, APP_AUDIO0_DEV_NAME,
                            BOARD_AUDIO_CODEC_0_I2C_CHANNEL,
                            BOARD_AUDIO_CODEC_0_I2S_CHANNEL,
                            BOARD_AUDIO_CODEC_0_I2C_ADDR);
    if (ret != ERR_OK) return ret;
    return audio_dev_init(&s_codec.base);
}
#endif

#if APP_FLASH0_DEV_EN
#include "flash_internal.h"
static flash_internal_t s_flash0;
#endif

#if APP_SD0_DEV_EN
#include "sd_sdio.h"
#include "bsp_sdio.h"
static sd_sdio_t s_sd0;

static int sd_vol_init(void)       { return sd_dev_init(&s_sd0.base); }
static void sd_vol_deinit(void)    { sd_dev_deinit(&s_sd0.base); }
static int sd_vol_available(void)  { return sd_dev_is_available(&s_sd0.base); }

#if APP_USB_MSC_EN
#define APP_USB_MSC_IO_TIMEOUT_MS  500u

/* USB MSC 介质适配：init/deinit/capacity 在任务上下文，
   read/write 运行在 USB 中断上下文，必须使用独占轮询接口。 */
static int sd_usb_media_init(void) { return sd_dev_init(&s_sd0.base); }
static void sd_usb_media_deinit(void) { sd_dev_deinit(&s_sd0.base); }

static int sd_usb_media_capacity(uint32_t *blocks, uint16_t *block_size)
{
    if (blocks == NULL || block_size == NULL) return ERR_PARAM;
    if (s_sd0.base.info.block_count == 0u || s_sd0.base.info.block_size == 0u)
        return ERR_NOT_READY;

    *blocks = s_sd0.base.info.block_count;
    *block_size = (uint16_t)s_sd0.base.info.block_size;
    return ERR_OK;
}

static int sd_usb_media_read(uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return bsp_sdio_read_blocks_polling(BOARD_SD_0_SDIO_CH, buf, lba, blocks,
                                        APP_USB_MSC_IO_TIMEOUT_MS);
}

static int sd_usb_media_write(const uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return bsp_sdio_write_blocks_polling(BOARD_SD_0_SDIO_CH, buf, lba, blocks,
                                         APP_USB_MSC_IO_TIMEOUT_MS);
}

static const usb_msc_media_t s_sd_usb_media = {
    .fs_drive = APP_SD0_DRIVE,
    .init     = sd_usb_media_init,
    .deinit   = sd_usb_media_deinit,
    .capacity = sd_usb_media_capacity,
    .read     = sd_usb_media_read,
    .write    = sd_usb_media_write,
};
#endif

static const fs_vol_dev_t s_sd0_vol = {
    .drive = APP_SD0_DRIVE,
    .init = sd_vol_init,
    .deinit = sd_vol_deinit,
    .is_available = sd_vol_available,
    .hotplug = APP_SD0_HOTPLUG_EN,
#if APP_USB_MSC_EN
    .media_changed = usb_msc_svc_on_media_changed,
#endif
};
#endif

/* 报告启动结果，调用方继续决定是否启动依赖功能。 */
static int app_boot_result(const char *name, int ret)
{
    if (ret != ERR_OK) LOG_E("[BOOT] %s failed: %d", name, ret);
    return ret;
}

static void app_print_boot_info(void)
{
    bsp_clock_freq_t clk = bsp_clock_get_freq();
    reset_reason_t reason = bsp_system_get_reset_reason();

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
    LOG_RAW("  # 程序名称: %s\r\n", APP_PRODUCT_MODEL);
    LOG_RAW("  # 固件版本: Ver %-8s\r\n", APP_FIRMWARE_VERSION);
    LOG_RAW("  # 编译时间: %s %s\r\n", __DATE__, __TIME__);
    LOG_RAW("  # 设备编号: %-24s\r\n", bsp_system_get_chip_id());
    LOG_RAW("============================================================\r\n\r\n");
    LOG_I("[BOOT] Reset Reason: %s", bsp_system_get_reset_reason_str(reason));
    LOG_I("[BOOT] SYSCLK %lu Hz / HCLK %lu Hz / PCLK1 %lu Hz / PCLK2 %lu Hz",
          (unsigned long)clk.sysclk, (unsigned long)clk.hclk,
          (unsigned long)clk.pclk1, (unsigned long)clk.pclk2);
}

static void app_main_task(void *arg)
{
    UNUSED(arg);

#if APP_USB_EN
    int usb_ret = usb_device_init();
#if APP_LOG_USB_CDC_EN
    int usb_wait_ret = ERR_NOT_READY;
    if (usb_ret == ERR_OK)
        usb_wait_ret = usb_cdc_if_wait_open(APP_USB_BOOT_WAIT_MS);
#endif
#endif

#if APP_LOG_EN
    if (log_svc_init() != ERR_OK) {
        static const char message[] = "\r\n[BOOT] log init failed\r\n";
        (void)bsp_uart_send_raw(BOARD_LOG_0_UART_IDX,
                                (const uint8_t *)message, sizeof(message) - 1u);
        /* 日志不可用不阻塞启动；LOG_* 会因引擎未初始化而 no-op。 */
    }
#endif

#if APP_USB_EN
    /* USB 在日志之前启动；初始化过程不输出普通日志，结果在此统一报告。 */
    app_boot_result("USB init", usb_ret);
#if APP_LOG_USB_CDC_EN
    if (usb_ret == ERR_OK) {
        if (usb_wait_ret == ERR_TIMEOUT)
            LOG_I("[BOOT] USB console wait expired; continue without replay");
        else if (usb_wait_ret != ERR_OK)
            app_boot_result("USB console wait", usb_wait_ret);
    }
#endif
#endif

#if APP_SHELL_EN
    app_boot_result("shell init", shell_svc_init());
#endif
    app_print_boot_info();

#if APP_EVENT_EN
    app_boot_result("event init", event_svc_init());
#endif
#if APP_WDT_EN
    app_boot_result("watchdog init", wdt_svc_init());
#endif
#if APP_TIME_EN
    app_boot_result("time init", time_svc_init());
#endif

#if APP_I2C_EN
    swi2c_status_t i2c_ret = swi2c_init();
    if (i2c_ret != SWI2C_OK) LOG_E("[BOOT] I2C init failed: %d", (int)i2c_ret);
#endif
#if APP_KEY_EN
    int keys_ret = app_keys_create();
    if (keys_ret != ERR_OK)
        LOG_E("[BOOT] keys init failed: %d; all keys disabled", keys_ret);
#endif
#if APP_SENSOR_VBAT_EN
    int vbat_ret = app_boot_result("voltage create",
        adc_voltage_create(&s_vbat, APP_SENSOR_VBAT_DEV_NAME,
                           BOARD_VOLTAGE_0_ADC_IDX, BOARD_VOLTAGE_0_ADC_R1_KOHM,
                           BOARD_VOLTAGE_0_ADC_R2_KOHM));
#endif
#if APP_AUDIO0_DEV_EN
    int codec_ret = i2c_ret == SWI2C_OK ? app_audio_init() : ERR_NOT_READY;
    app_boot_result("audio init", codec_ret);
#endif
#if APP_FLASH0_DEV_EN
    app_boot_result("flash create", flash_internal_create_region(&s_flash0,
                    APP_FLASH0_DEV_NAME, APP_FLASH0_KV_BASE, APP_FLASH0_KV_SIZE));
#endif
#if APP_SD0_DEV_EN
    int sd_ret = app_boot_result("SD create", sd_sdio_create(&s_sd0, APP_SD0_DEV_NAME,
                        BOARD_SD_0_SDIO_CH, BOARD_SD_0_GPIO_CD_IDX));
    if (sd_ret == ERR_OK)
        sd_ret = app_boot_result("SD volume register", fs_vol_svc_register(&s_sd0_vol));
#endif

#if APP_PLAYER_EN
    {
        int ret = codec_ret;
        if (ret == ERR_OK) ret = audio_svc_init();
        if (ret == ERR_OK) ret = app_player_init(&s_codec.base, APP_SD0_DRIVE);
        if (ret != ERR_OK) LOG_E("[BOOT] player init failed: %d", ret);
#if APP_STORAGE_PARAM_EN
        else if (app_settings_player_init() != ERR_OK)
            LOG_W("[BOOT] player settings use defaults; persistence unavailable");
#endif
    }
#endif
#if APP_SD0_DEV_EN
    int fs_ret = app_boot_result("FS volume init", fs_vol_svc_init());
#if APP_USB_MSC_EN
    if (usb_ret == ERR_OK && sd_ret == ERR_OK && fs_ret == ERR_OK)
        app_boot_result("USB MSC service init", usb_msc_svc_init(&s_sd_usb_media));
#else
    (void)fs_ret;
#endif
#endif
#if APP_SENSOR_SERVICE_EN
    int sensor_ret = app_boot_result("sensor service init", sensor_svc_init());
#if APP_SENSOR_VBAT_EN
    if (vbat_ret == ERR_OK) {
        vbat_ret = sensor_ret;
        if (vbat_ret == ERR_OK)
            vbat_ret = app_boot_result("voltage register",
                sensor_svc_register(&s_vbat.base, APP_SENSOR_VBAT_PERIOD_MS, 3u));
    }
#endif
#endif
#if APP_POWER_EN
    if (vbat_ret == ERR_OK)
        app_boot_result("power init", app_power_init(&s_vbat.base));
#endif

#if APP_UI_EN
    if (keys_ret == ERR_OK)
        app_boot_result("UI task create", app_ui_init());
    else
        LOG_E("[BOOT] UI skipped: keys unavailable");
#endif
#if APP_SENSOR_SERVICE_EN && APP_SENSOR_VBAT_EN
    if (vbat_ret == ERR_OK) {
        float volt;
        if (sensor_svc_read_now(&s_vbat.base) == ERR_OK &&
            sensor_svc_get_channel(&s_vbat.base, SENSOR_DEV_CHAN_VOLTAGE, &volt) == ERR_OK)
            LOG_I("[POST] SYS sample OK: %.2f V", volt);
        else
            LOG_E("[POST] SYS sample failed");
    }
#endif
#if APP_TIME_EN
    {
        uint16_t year;
        uint8_t month, day, weekday, h, m, s;
        if (time_svc_get_date(&year, &month, &day, &weekday) == ERR_OK &&
            time_svc_get_time(&h, &m, &s) == ERR_OK)
            LOG_I("[TIME] %04u-%02u-%02u %02u:%02u:%02u", year, month, day, h, m, s);
    }
#endif
    LOG_I("[BOOT] service initialization finished");

    uint32_t tick = 0u;
    uint32_t prev = os_svc_get_tick_ms();
    while (1) {
#if APP_KEY_EN
        if(keys_ret == ERR_OK)
        {
            for (uint8_t i = 0u; i < ARRAY_SIZE(s_keys); i++)
                key_scan(&s_keys[i].base, tick);
            if ((tick % 100u) == 0u) {
                for (uint8_t i = 0u; i < ARRAY_SIZE(s_keys); i++) {
                    key_event_t ev = key_get_event(&s_keys[i].base);
                    if (ev != KEY_EVENT_NONE)
                        LOG_I("[KEY] %s event=%s", s_key_bindings[i].name, key_event_str(ev));
                }
            }
        }
#endif
#if APP_POWER_EN
        if ((tick % APP_SENSOR_VBAT_PERIOD_MS) == 0u) app_power_update();
        if ((tick % 10000u) == 0u) {
            app_power_status_t power;
            int ret = app_power_get_status(&power);
            if (ret != ERR_OK)
                LOG_W("[POWER] voltage unavailable: %d", ret);
            else if (power.supply == APP_POWER_SUPPLY_EXTERNAL)
                LOG_I("[POWER] external");
            else
                LOG_I("[POWER] battery=%u%%%s", (unsigned)power.percent,
                      power.low_voltage ? " (below discharge limit)" : "");
        }
#endif
#if APP_PLAYER_EN
        if ((tick % 100u) == 0u) app_player_update();
#endif
        tick += 10u;
        os_svc_task_delay_until(&prev, 10u);
    }
}

void app_main(void)
{
    os_task_handle_t task;
    int ret;

    bsp_system_init();
    ret = bsp_clock_init();
    if (ret != ERR_OK) bsp_system_boot_fail("clock init failed", ret);
    ret = bsp_system_tick_start();
    if (ret != ERR_OK) bsp_system_boot_fail("system time init failed", ret);

    task = os_svc_task_create("app_main", app_main_task, NULL, 512u, OS_PRIO_NORMAL);
    if (!task) bsp_system_boot_fail("app_main task create failed", ERR_NO_MEM);

    os_svc_start_scheduler();
    bsp_system_boot_fail("scheduler start failed", ERR_FAIL);
}
