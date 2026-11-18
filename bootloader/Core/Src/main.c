/**
 * @file    main.c
 * @brief   Pebby Bootloader：校验 App、SD 自动升级、中键强制升级、跳转
 *
 * 正常启动不初始化 OLED；只有升级 / 强制 / App 无效时才亮屏。
 */

#include "bootloader.h"

#include "boot_board.h"
#include "boot_clock.h"
#include "boot_fw.h"
#include "boot_key.h"
#include "boot_oled.h"
#include "boot_sdio.h"
#include "boot_uart.h"
#include "stm32f4xx_hal.h"

#define BOOT_STATUS_INVALID  0x7FFFFFFFu

/* HAL 1ms 时基（HAL_Init 会配置 SysTick） */
void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* 跳转到 App：清中断/停 SysTick/设 VTOR 和 MSP */
void boot_jump_to_app(void)
{
    uint32_t sp = *(volatile uint32_t *)BOOT_APP_START;
    uint32_t pc = *(volatile uint32_t *)(BOOT_APP_START + 4u);

    if (sp < BOOT_SRAM_START || sp > BOOT_SRAM_END) {
        for (;;) { __NOP(); }
    }
    if (pc < BOOT_APP_START || pc >= BOOT_APP_START + BOOT_APP_IROM_SIZE ||
        (pc & 1u) == 0u) {
        for (;;) { __NOP(); }
    }

    HAL_DeInit();
    __disable_irq();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    for (uint8_t i = 0; i < 8u; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    SCB->VTOR = BOOT_APP_START;
    __set_MSP(sp);
    __DSB();
    __ISB();
    __enable_irq();

    ((void (*)(void))pc)();
    for (;;) { __NOP(); }
}

/* 更新状态显示：只在状态变化时调用，避免每秒清屏/刷串口 */
static void boot_update_show(int status, int force)
{
    const char *line1;
    const char *line2;

    switch (status) {
    case BOOT_UPDATE_NO_CARD:
        line1 = force ? "FORCE UPDATE" : "APP LOST";
        line2 = "INSERT SD";
        boot_puts("[BOOT] no SD card\r\n");
        break;
    case BOOT_UPDATE_MOUNT_FAIL:
        line1 = force ? "FORCE UPDATE" : "APP LOST";
        line2 = "SD CARD ERROR";
        boot_puts("[BOOT] SD check failed\r\n");
        break;
    case BOOT_UPDATE_NO_FILE:
        line1 = force ? "FORCE UPDATE" : "APP LOST";
        line2 = "NO UPDATE.BIN";
        boot_puts("[BOOT] UPDATE.BIN not found in root\r\n");
        break;
    case BOOT_UPDATE_BAD_FILE:
        line1 = "BAD UPDATE.BIN";
        line2 = "CHECK FILE";
        boot_puts("[BOOT] UPDATE.BIN header invalid\r\n");
        break;
    default:
        line1 = force ? "FORCE UPDATE" : "APP LOST";
        line2 = "CHECK SD";
        boot_puts("[BOOT] no valid update\r\n");
        break;
    }

    boot_oled_msg(line1, line2);

    boot_puts("[BOOT] CD=");
    boot_put_u32((uint32_t)boot_sd_card_present());
    boot_puts(" mount=");
    boot_put_u32((uint32_t)boot_fw_get_mount_result());
    boot_puts(" sd_ready=");
    boot_put_u32((uint32_t)boot_sdio_is_ready());
    boot_puts(" blocks=");
    boot_put_u32(boot_sdio_get_block_count());
    boot_puts("\r\n");
}

static void boot_log_update_found(const fw_meta_t *meta)
{
    boot_puts("[BOOT] UPDATE.BIN found size=");
    boot_put_u32(meta->size);
    boot_puts(" new=");
    boot_put_version(meta->version);
    boot_puts("\r\n");
}

/* App 无效：等待 SD 插入并循环重试；不返回 */
static void boot_wait_for_update(void)
{
    int last_status = BOOT_STATUS_INVALID;

    boot_oled_init();
    boot_puts("[BOOT] app invalid; waiting for UPDATE.BIN\r\n");

    for (;;) {
        fw_meta_t meta;
        int r = boot_fw_check_update(NULL, 1, &meta);

        if (r == BOOT_UPDATE_READY) {
            boot_log_update_found(&meta);
            if (boot_fw_perform_update(NULL, &meta) == 1) {
                boot_jump_to_app();
            }
            boot_puts("[BOOT] update failed; retry\r\n");
            last_status = BOOT_STATUS_INVALID;
            HAL_Delay(BOOT_FAIL_HOLD_MS);
        } else if (r != last_status) {
            boot_update_show(r, 0);
            last_status = r;
        }

        HAL_Delay(BOOT_RETRY_PERIOD_MS);
    }
}

/* 中键强制升级：忽略版本；App 有效时 30s 没文件则回 App */
static void boot_force_update(const boot_app_info_t *app)
{
    uint32_t start = HAL_GetTick();
    int last_status = BOOT_STATUS_INVALID;

    boot_oled_init();
    boot_puts("[BOOT] force update requested\r\n");

    for (;;) {
        fw_meta_t meta;
        int r = boot_fw_check_update(app, 1, &meta);

        if (r == BOOT_UPDATE_READY) {
            boot_log_update_found(&meta);
            if (boot_fw_perform_update(app, &meta) == 1) {
                boot_jump_to_app();
            }
            /* 写入阶段失败会擦掉 App；重新探测决定回旧 App 还是等待重试 */
            {
                boot_app_info_t now;
                (void)boot_fw_probe_app(&now);
                if (!now.valid) boot_wait_for_update();
            }
            boot_puts("[BOOT] update failed; retry\r\n");
            last_status = BOOT_STATUS_INVALID;
            HAL_Delay(BOOT_FAIL_HOLD_MS);
        } else if (r != last_status) {
            boot_update_show(r, 1);
            last_status = r;
        }

        if (app->valid &&
            (uint32_t)(HAL_GetTick() - start) >= BOOT_UPGRADE_WAIT_MS) {
            break;
        }

        HAL_Delay(BOOT_RETRY_PERIOD_MS);
    }

    boot_jump_to_app();
}

int main(void)
{
    boot_app_info_t app;
    fw_meta_t meta;
    int force;

    /* Boot 自己的向量表在 0x08000000；复位后 VTOR=0 也能跑，这里显式对齐 */
    SCB->VTOR = BOOT_FLASH_START;
    __DSB();
    __ISB();

    HAL_Init();

    if (boot_clock_init() != 0) {
        /* 时钟失败也尽量跳 App；先尝试用 HSI 打印一行 */
        (void)boot_uart_init();
        boot_puts("[BOOT] clock init failed\r\n");
        boot_jump_to_app();
    }

    (void)boot_uart_init();

    force = boot_key_force_requested();

    (void)boot_fw_probe_app(&app);

    if (!app.valid) {
        boot_wait_for_update();
    }

    if (force) {
        boot_force_update(&app);
    }

    /* 普通启动只在发现可升级文件时亮屏。 */
    if (boot_sd_card_present()) {
        if (boot_fw_check_update(&app, 0, &meta) == BOOT_UPDATE_READY) {
            boot_oled_init();
            if (boot_fw_perform_update(&app, &meta) == 1) {
                boot_jump_to_app();
            }

            /* 失败可能发生在擦除前（旧 App 仍有效）或擦除后（App 已坏） */
            {
                boot_app_info_t now;
                (void)boot_fw_probe_app(&now);
                if (now.valid) {
                    boot_jump_to_app();
                }
            }
            boot_wait_for_update();
        } else {
            boot_sdio_deinit();
        }
    }

    boot_jump_to_app();
    return 0;
}
