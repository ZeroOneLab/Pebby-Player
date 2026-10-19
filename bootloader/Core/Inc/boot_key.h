#ifndef BOOT_KEY_H
#define BOOT_KEY_H

/**
 * @brief   读取中键是否在上电时被按住
 * @retval  1 按住（强制升级）；0 未按住
 */
int boot_key_force_requested(void);

#endif /* BOOT_KEY_H */
