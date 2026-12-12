/**
 * @file    boot_fw.c
 * @brief   App 校验、UPDATE.BIN 版本检查与 SD 升级执行
 */

#include "boot_fw.h"

#include <string.h>

#include "app_image.h"
#include "boot_board.h"
#include "boot_flash.h"
#include "boot_oled.h"
#include "boot_sdio.h"
#include "boot_uart.h"
#include "bootloader.h"
#include "ff.h"
#include "stm32f4xx.h"
#include "stm32f4xx_hal.h"

#define FW_READ_CHUNK   1024u
#define FW_PROGRESS_STEP 4096u
#define FW_WRITE_DELAY_MS 5u    /* 每块写入后短暂停留，便于观察进度 */

static FATFS s_fs;
static uint8_t s_mounted;
static uint8_t s_card_was_present;
static int s_mount_result;
static uint8_t s_buf[FW_READ_CHUNK] __attribute__((aligned(4)));

/* ================================================================
 *  CRC32
 * ================================================================ */

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, uint32_t len)
{
    while (len--) {
        crc ^= *data++;
        for (uint8_t i = 0; i < 8u; i++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
        }
    }
    return crc;
}

static uint32_t crc32_flash(uint32_t addr, uint32_t len)
{
    return crc32_update(0xFFFFFFFFu, (const uint8_t *)(uintptr_t)addr, len) ^ 0xFFFFFFFFu;
}

/* ================================================================
 *  App 校验
 * ================================================================ */

int boot_app_vector_valid(void)
{
    uint32_t sp = *(volatile uint32_t *)BOOT_APP_START;
    uint32_t pc = *(volatile uint32_t *)(BOOT_APP_START + 4u);

    if (sp < BOOT_SRAM_START || sp > BOOT_SRAM_END) return 0;
    if (pc < BOOT_APP_START || pc >= BOOT_APP_START + BOOT_APP_IROM_SIZE) return 0;
    if ((pc & 1u) == 0u) return 0;
    return 1;
}

/* 无 trailer 的直烧 App。只解析固定位置的 PBV1 和三个十进制字节。 */
static int boot_read_image_version(uint32_t *version)
{
    const app_image_version_t *tag = (const app_image_version_t *)(uintptr_t)
        (BOOT_APP_START + APP_IMAGE_VERSION_OFFSET);
    const char *p = tag->text;
    uint32_t packed = 0;

    if (tag->magic != APP_IMAGE_VERSION_MAGIC ||
        tag->text[sizeof(tag->text) - 1u] != '\0') return 0;

    for (unsigned i = 0; i < 3u; ++i) {
        const char *start = p;
        uint32_t part = 0;
        while (*p >= '0' && *p <= '9') {
            if (p - start >= 3) return 0;
            part = part * 10u + (uint32_t)(*p++ - '0');
        }
        if (p == start || part > 255u || *p != (i == 2u ? '\0' : '.')) return 0;
        ++p;
        packed = (packed << 8) | part;
    }
    *version = packed;
    return 1;
}

int boot_fw_probe_app(boot_app_info_t *info)
{
    fw_meta_t meta_local;
    const fw_meta_t *meta = &meta_local;
    uint32_t crc;

    if (!info) return -1;
    memset(info, 0, sizeof(*info));
    memcpy(&meta_local, (const void *)(uintptr_t)BOOT_APP_TRAILER_ADDR,
           sizeof(meta_local));

    if (!boot_app_vector_valid()) return 0;

    info->valid = 1u;

    /* 旧直烧镜像没有标记时仍可启动，只允许手动强制升级。 */
    if (meta->magic != FW_MAGIC) {
        info->version_known = (uint8_t)boot_read_image_version(&info->version);
        return 0;
    }

    /* trailer 存在但内容/CRC 不对 = App 已损坏，不能启动 */
    if (meta->size == 0u || meta->size > BOOT_APP_IROM_SIZE) {
        info->valid = 0u;
        return 0;
    }

    crc = crc32_flash(BOOT_APP_START, meta->size);
    if (crc != meta->crc32) {
        info->valid = 0u;
        return 0;
    }

    info->meta_valid    = 1u;
    info->version_known = 1u;
    info->version       = meta->version;
    return 0;
}

/* ================================================================
 *  SD / FatFs
 * ================================================================ */

static void boot_fw_release_sd(void)
{
    if (s_mounted) {
        (void)f_mount(NULL, "0:", 0);
        s_mounted = 0u;
    }
    s_card_was_present = 0u;
    boot_sdio_deinit();
}

static int boot_fw_mount(void)
{
    FRESULT fr;
    int present = boot_sd_card_present();

    if (!present) {
        boot_fw_release_sd();
        s_mount_result = FR_NOT_READY;
        return BOOT_UPDATE_NO_CARD;
    }

    /* 检测到重新插入：先复位 SDIO，再让 FatFs 重新初始化卡 */
    if (!s_card_was_present) {
        boot_sdio_deinit();
        s_card_was_present = 1u;
    }

    if (s_mounted) {
        s_mount_result = FR_OK;
        return BOOT_UPDATE_NONE;
    }

    fr = f_mount(&s_fs, "0:", 1);
    s_mount_result = (int)fr;
    if (fr != FR_OK) {
        (void)f_mount(NULL, "0:", 0);
        return BOOT_UPDATE_MOUNT_FAIL;
    }

    s_mounted = 1u;
    return BOOT_UPDATE_NONE;
}

int boot_fw_get_mount_result(void)
{
    return s_mount_result;
}

/* 打开 UPDATE.BIN 并校验 16B 文件头；0=成功，1=文件不存在，-1=错误 */
static int boot_fw_open_update(FIL *fp, fw_meta_t *meta)
{
    FSIZE_t fsize;
    UINT br;
    FRESULT fr;

    fr = f_open(fp, BOOT_UPDATE_PATH, FA_READ);
    if (fr == FR_NO_FILE || fr == FR_NO_PATH) return 1;
    if (fr != FR_OK) return -1;

    fsize = f_size(fp);
    if (fsize < FW_META_SIZE) {
        (void)f_close(fp);
        return -1;
    }

    fr = f_read(fp, meta, FW_META_SIZE, &br);
    if (fr != FR_OK || br != FW_META_SIZE) {
        (void)f_close(fp);
        return -1;
    }

    if (meta->magic != FW_MAGIC ||
        meta->size == 0u ||
        meta->size > BOOT_APP_IROM_SIZE ||
        fsize != (FSIZE_t)(FW_META_SIZE + meta->size)) {
        (void)f_close(fp);
        return -1;
    }

    return 0;
}

int boot_fw_check_update(const boot_app_info_t *current, int force,
                         fw_meta_t *file_meta)
{
    FIL fp;
    fw_meta_t meta;
    int status;

    if (!file_meta) return BOOT_UPDATE_BAD_FILE;

    boot_sdio_scan_begin();
    status = boot_fw_mount();
    if (status == BOOT_UPDATE_NONE) {
        int open_rc = boot_fw_open_update(&fp, &meta);
        if (open_rc == 0) {
            (void)f_close(&fp);
            if (force || !current || !current->valid ||
                (current->version_known && meta.version > current->version))
                status = BOOT_UPDATE_READY;
        } else if (open_rc == 1) {
            status = BOOT_UPDATE_NO_FILE;
        } else if (force || !current || !current->valid) {
            status = BOOT_UPDATE_BAD_FILE;
        }
    }

    if (boot_sdio_scan_end() && status != BOOT_UPDATE_NO_CARD) {
        int present = boot_sd_card_present();
        boot_fw_release_sd();
        s_mount_result = present ? FR_TIMEOUT : FR_NOT_READY;
        return present ? BOOT_UPDATE_MOUNT_FAIL : BOOT_UPDATE_NO_CARD;
    }

    if (status == BOOT_UPDATE_READY) *file_meta = meta;
    return status;
}

/* ================================================================
 *  文件/Flash CRC 校验
 * ================================================================ */

static int boot_fw_verify_file_crc(FIL *fp, const fw_meta_t *meta)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t remain = meta->size;
    UINT br;

    while (remain) {
        UINT want = (remain > FW_READ_CHUNK) ? FW_READ_CHUNK : (UINT)remain;
        if (f_read(fp, s_buf, want, &br) != FR_OK || br != want) return -1;
        crc = crc32_update(crc, s_buf, br);
        remain -= br;
    }

    return (crc ^ 0xFFFFFFFFu) == meta->crc32 ? 0 : -1;
}

/* ================================================================
 *  升级执行
 * ================================================================ */

int boot_fw_perform_update(const boot_app_info_t *current, const fw_meta_t *file_meta)
{
    FIL fp;
    fw_meta_t meta;
    UINT br;
    uint32_t written = 0;
    uint32_t crc;

    if (!file_meta) return -1;

    if (boot_fw_mount() != BOOT_UPDATE_NONE) return -1;
    if (boot_fw_open_update(&fp, &meta) != 0) return -2;
    /* 扫描完成后介质可能已更换，不能用另一份包绕过版本判断。 */
    if (memcmp(&meta, file_meta, sizeof(meta)) != 0) {
        (void)f_close(&fp);
        return -2;
    }

    boot_oled_versions(current ? current->version : 0u, meta.version);
    boot_oled_stage("CHECKING FILE");
    /* 在擦除前校验整包并回到正文，写入时沿用同一文件句柄。 */
    if (boot_fw_verify_file_crc(&fp, &meta) != 0 ||
        f_lseek(&fp, FW_META_SIZE) != FR_OK || f_tell(&fp) != FW_META_SIZE) {
        (void)f_close(&fp);
        boot_oled_msg("UPDATE FAILED", "BAD FILE");
        return -2;
    }
    boot_oled_stage("ERASING");
    boot_puts("[BOOT] v" BOOT_FIRMWARE_VERSION " erase app...\r\n");
    if (boot_flash_erase_app() != 0) {
        (void)f_close(&fp);
        boot_oled_msg("UPDATE FAILED", "ERASE");
        return -3;
    }

    boot_oled_stage("WRITING");
    boot_oled_progress(0u);
    while (written < meta.size) {
        UINT want = (meta.size - written > FW_READ_CHUNK) ?
                    FW_READ_CHUNK : (UINT)(meta.size - written);

        if (f_read(&fp, s_buf, want, &br) != FR_OK || br != want) {
            (void)f_close(&fp);
            boot_oled_msg("UPDATE FAILED", "READ");
            return -4;
        }

        if (boot_flash_write(BOOT_APP_START + written, s_buf, br) != 0) {
            (void)f_close(&fp);
            boot_oled_msg("UPDATE FAILED", "WRITE");
            return -4;
        }

        written += br;
        HAL_Delay(FW_WRITE_DELAY_MS);

        if ((written % FW_PROGRESS_STEP) == 0u || written == meta.size) {
            uint8_t percent = (uint8_t)(((uint64_t)written * 100u) / meta.size);
            boot_oled_progress(percent);
        }
    }
    (void)f_close(&fp);

    if (written != meta.size) {
        boot_oled_msg("UPDATE FAILED", "SIZE");
        return -4;
    }

    boot_oled_stage("VERIFYING");
    boot_flash_flush();
    crc = crc32_flash(BOOT_APP_START, meta.size);
    if (crc != meta.crc32) {
        boot_oled_msg("UPDATE FAILED", "VERIFY");
        return -5;
    }

    /* 最后提交升级元数据；兼容直烧 App 的无 trailer 启动路径不提供断电原子性。 */
    if (boot_flash_write(BOOT_APP_TRAILER_ADDR, (const uint8_t *)&meta,
                         sizeof(meta)) != 0) {
        boot_oled_msg("UPDATE FAILED", "TRAILER");
        return -6;
    }
    boot_flash_flush();

    /* 最终回读：trailer + 整包 CRC 都通过才算升级成功 */
    {
        boot_app_info_t check;
        (void)boot_fw_probe_app(&check);
        if (!check.valid || !check.meta_valid) {
            boot_oled_msg("UPDATE FAILED", "VERIFY");
            return -6;
        }
    }

    boot_oled_msg("UPDATE DONE", "SUCCESS");
    boot_puts("[BOOT] update done\r\n");
    HAL_Delay(BOOT_SUCCESS_HOLD_MS);
    return 1;
}
