/**
 * @file    usb_audio_svc.h
 * @brief   USB PCM 流与音频输出设备之间的缓冲和时钟反馈。
 */
#ifndef USB_AUDIO_SVC_H
#define USB_AUDIO_SVC_H

#include "audio_dev.h"

#define USB_AUDIO_SAMPLE_RATE_HZ  48000u
#define USB_AUDIO_FRAME_BYTES     4u
/* 异步主机每个 USB 帧可比标称值多发一个 PCM 帧。 */
#define USB_AUDIO_MAX_PACKET      ((USB_AUDIO_SAMPLE_RATE_HZ / 1000u + 1u) * USB_AUDIO_FRAME_BYTES)

/* 任务上下文。开始后才连接 USB，停止前先关闭 USB 端点。 */
int usb_audio_svc_start(audio_dev_base_t *dev);
void usb_audio_svc_set_volume(uint8_t volume);
int usb_audio_svc_stop(void);

/* USB 回调。控制状态切换也可在任务上下文使用。 */
void usb_audio_svc_set_active(uint8_t active);
uint8_t *usb_audio_svc_rx_buffer(void);
void usb_audio_svc_received(uint16_t bytes);
uint32_t usb_audio_svc_feedback(void);

#endif /* USB_AUDIO_SVC_H */
