#ifndef BOOT_SDIO_H
#define BOOT_SDIO_H

#include <stdint.h>

int      boot_sd_card_present(void);
int      boot_sdio_init(void);
void     boot_sdio_deinit(void);
int      boot_sdio_is_ready(void);
uint32_t boot_sdio_get_block_count(void);
int      boot_sdio_read_blocks(uint8_t *buf, uint32_t block_addr, uint32_t count);

/* 限制单次升级检查的 SDIO 等待。首次访问 SDIO 前须配置卡检测引脚。 */
void boot_sdio_scan_begin(void);
int  boot_sdio_scan_aborted(void);
int  boot_sdio_scan_end(void);  /* 返回非零表示检查期间超时或拔卡。 */

#endif /* BOOT_SDIO_H */
