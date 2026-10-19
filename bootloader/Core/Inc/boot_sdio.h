#ifndef BOOT_SDIO_H
#define BOOT_SDIO_H

#include <stdint.h>

int      boot_sd_card_present(void);
int      boot_sdio_init(void);
void     boot_sdio_deinit(void);
int      boot_sdio_is_ready(void);
uint32_t boot_sdio_get_block_count(void);
int      boot_sdio_read_blocks(uint8_t *buf, uint32_t block_addr, uint32_t count);

#endif /* BOOT_SDIO_H */
