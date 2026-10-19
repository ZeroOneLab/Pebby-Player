/**
 * @file    boot_key.c
 * @brief   上电中键检测（引脚由 boot_board.h 配置，上拉，LOW 有效）
 */

#include "boot_key.h"

#include "boot_board.h"

int boot_key_force_requested(void)
{
    GPIO_InitTypeDef gpio = {0};

    BOOT_KEY_CLK_ENABLE();

    gpio.Pin  = BOOT_KEY_PIN;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(BOOT_KEY_PORT, &gpio);

    HAL_Delay(20);

    return (HAL_GPIO_ReadPin(BOOT_KEY_PORT, BOOT_KEY_PIN) == GPIO_PIN_RESET) ? 1 : 0;
}
