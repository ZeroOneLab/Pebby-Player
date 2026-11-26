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

/* 任务上下文。调用方串行管理播放会话与音频设备所有权。 */
int usb_audio_svc_start(audio_dev_base_t *dev);
void usb_audio_svc_set_volume(uint8_t volume);
int usb_audio_svc_stop(void);

typedef struct {
    uint32_t rx_packets;
    uint32_t rx_frames;
    uint32_t invalid_packets;
    uint32_t out_incomplete;
    uint32_t overruns;
    uint32_t underruns;
    uint32_t fill_bytes;
    uint32_t min_read_bytes;
    uint32_t max_fill_bytes;
    uint32_t feedback_sent;
    uint32_t feedback_done;
    uint32_t feedback_incomplete;
    uint32_t feedback_q14;
    uint8_t host_active;
    uint8_t enabled;
    uint8_t output_on;
} usb_audio_stats_t;

/** @brief 任务上下文读取当前会话统计，音频输出无需停流。 */
void usb_audio_svc_get_stats(usb_audio_stats_t *stats);

/* USB 回调。主机流状态可先于播放会话建立，也可在任务上下文更新。 */
void usb_audio_svc_set_active(uint8_t active);
void usb_audio_svc_received(const uint8_t *packet, uint16_t bytes);
void usb_audio_svc_feedback_sent(uint32_t value);
void usb_audio_svc_feedback_result(uint8_t completed);
void usb_audio_svc_out_incomplete(void);
uint32_t usb_audio_svc_feedback(void);

#endif /* USB_AUDIO_SVC_H */
