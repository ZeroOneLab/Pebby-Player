/**
 * @file    usbd_audio.h
 * @brief   Full-Speed USB Audio Class 1.0 播放类。
 */
#ifndef USBD_AUDIO_H
#define USBD_AUDIO_H

#include "usbd_def.h"

USBD_StatusTypeDef usbd_audio_register(USBD_HandleTypeDef *pdev);

void usbd_audio_bus_stopped(void);
void usbd_audio_bus_resumed(void);

#endif /* USBD_AUDIO_H */
