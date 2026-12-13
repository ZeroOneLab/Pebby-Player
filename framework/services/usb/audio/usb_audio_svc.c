/**
 * @file    usb_audio_svc.c
 * @brief   接收 USB PCM，按音频设备的节拍输出。
 */
#include "app_config.h"
#if APP_USB_AUDIO_EN
#define LOG_TAG                  "usb_audio"
#include "usb_audio_svc.h"
#include "audio_eq.h"
#include "audio_svc.h"
#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"
#include <string.h>

#define USB_AUDIO_STACK_WORDS    320u
#define USB_AUDIO_RING_BYTES     4096u
#define USB_AUDIO_BLOCK_BYTES    (2u * USB_AUDIO_SAMPLE_RATE_HZ / 1000u * USB_AUDIO_FRAME_BYTES)
#define USB_AUDIO_TARGET_BYTES   (4u * USB_AUDIO_BLOCK_BYTES)
#define USB_AUDIO_RATE_Q14       ((USB_AUDIO_SAMPLE_RATE_HZ / 1000u) << 14)
#define USB_AUDIO_FEEDBACK_LIMIT 1024

typedef struct {
    audio_dev_base_t *dev;
    os_semaphore_handle_t wake;
    os_semaphore_handle_t stopped;
    volatile uint8_t active;
    volatile uint8_t closing;
    volatile uint8_t output_on;
    volatile uint32_t generation;
    volatile uint32_t write_pos;
    volatile uint32_t read_pos;
    volatile uint32_t out_incomplete;
    volatile uint32_t overruns;
    uint32_t underruns;
    volatile uint32_t rx_packets;
    volatile uint32_t rx_frames;
    volatile uint32_t invalid_packets;
    volatile uint32_t max_fill_bytes;
    uint32_t min_read_bytes;
    volatile uint32_t feedback_sent;
    volatile uint32_t feedback_done;
    volatile uint32_t feedback_incomplete;
    volatile uint32_t feedback_q14;
    int32_t feedback_error;
    int stop_result;
    uint32_t pcm[2][USB_AUDIO_BLOCK_BYTES / sizeof(uint32_t)];
    uint8_t ring[USB_AUDIO_RING_BYTES];
} usb_audio_stream_t;

static usb_audio_stream_t * volatile s_stream;
static volatile uint8_t s_host_active;

static uint32_t ring_fill(const usb_audio_stream_t *stream)
{
    return stream->write_pos - stream->read_pos;
}

/* 中断生产数据；任务复制一块后才释放对应环形缓冲区。 */
static int read_block(usb_audio_stream_t *stream, uint32_t generation,
                      uint8_t *block)
{
    uint32_t fill;
    uint32_t offset;
    uint32_t first;

    os_svc_enter_critical();
    if (stream->generation != generation || stream->closing) {
        os_svc_exit_critical();
        return ERR_AGAIN;
    }
    fill = ring_fill(stream);
    if (fill < stream->min_read_bytes) stream->min_read_bytes = fill;
    if (fill < USB_AUDIO_BLOCK_BYTES) {
        stream->underruns++;
        os_svc_exit_critical();
        memset(block, 0, USB_AUDIO_BLOCK_BYTES);
        return ERR_OK;
    }

    offset = stream->read_pos & (USB_AUDIO_RING_BYTES - 1u);
    first = USB_AUDIO_RING_BYTES - offset;
    if (first > USB_AUDIO_BLOCK_BYTES) first = USB_AUDIO_BLOCK_BYTES;
    memcpy(block, stream->ring + offset, first);
    memcpy(block + first, stream->ring, USB_AUDIO_BLOCK_BYTES - first);
    stream->read_pos += USB_AUDIO_BLOCK_BYTES;
    os_svc_exit_critical();
    return ERR_OK;
}

static int start_output(usb_audio_stream_t *stream, uint8_t volume)
{
    int ret = audio_dev_set_volume(stream->dev, volume);
    if (ret != ERR_OK) return ret;
    audio_svc_set_usb_output_active(1u);
    audio_svc_apply_output_effects(stream->dev, 1u);
    ret = audio_dev_enable(stream->dev, 1u);
    if (ret == ERR_OK) stream->output_on = 1u;
    else audio_svc_set_usb_output_active(0u);
    return ret;
}

static int stop_output(usb_audio_stream_t *stream)
{
    int ret;

    if (!stream->output_on) return ERR_OK;
    ret = audio_dev_enable(stream->dev, 0u);
    audio_svc_set_usb_output_active(0u);
    stream->output_on = 0u;
    LOG_I("stream totals: underruns=%lu overruns=%lu out_incomplete=%lu",
          (unsigned long)stream->underruns, (unsigned long)stream->overruns,
          (unsigned long)stream->out_incomplete);
    return ret;
}

static void stream_task(void *arg)
{
    usb_audio_stream_t *stream = arg;
    audio_eq_t eq = {0};
    uint32_t generation = 0u;
    uint8_t next = 0u;
    uint8_t failed = 0u;
    uint8_t applied_volume = 0u;

    while (!stream->closing) {
        uint32_t current = stream->generation;
        int ret = ERR_OK;

        if (current != generation) {
            ret = stop_output(stream);
            audio_eq_reset(&eq);
            generation = current;
            next = 0u;
            failed = 0u;
        }
        if (ret == ERR_OK && stream->active && !failed &&
            stream->generation == generation) {
            uint8_t volume;

            audio_svc_get_volume(&volume);

            if (!stream->output_on) {
                uint8_t ready;

                os_svc_enter_critical();
                ready = stream->generation == generation &&
                        ring_fill(stream) >= USB_AUDIO_TARGET_BYTES;
                os_svc_exit_critical();
                if (ready) {
                    ret = start_output(stream, volume);
                    if (ret == ERR_OK) applied_volume = volume;
                }
            } else {
                audio_svc_apply_output_effects(stream->dev, 0u);
                if (volume != applied_volume) {
                    ret = audio_dev_set_volume(stream->dev, volume);
                    if (ret == ERR_OK) applied_volume = volume;
                }
            }
            while (ret == ERR_OK && stream->output_on) {
                uint8_t *block = (uint8_t *)stream->pcm[next];

                ret = audio_dev_wait_writable(stream->dev, 2u, OS_NO_WAIT);
                if (ret == ERR_TIMEOUT) {
                    ret = ERR_OK;
                    break;
                }
                if (ret != ERR_OK) break;
                ret = read_block(stream, generation, block);
                if (ret != ERR_OK) break;
                audio_eq_process(&eq, USB_AUDIO_SAMPLE_RATE_HZ, block, USB_AUDIO_BLOCK_BYTES);
                if (stream->generation != generation || stream->closing) {
                    ret = ERR_AGAIN;
                    break;
                }
                ret = audio_dev_write(stream->dev, block, USB_AUDIO_BLOCK_BYTES);
                if (ret == ERR_OK) next ^= 1u;
            }
        }
        if (ret != ERR_OK && ret != ERR_AGAIN) {
            LOG_W("audio output failed: %d", ret);
            (void)stop_output(stream);
            failed = 1u;
        }
        /* 有输出时即使掉包也照常推进 DMA；闲时等 USB 唤醒。 */
        (void)os_svc_semaphore_take(stream->wake, stream->output_on ? 1u : OS_WAIT_FOREVER);
    }

    stream->stop_result = stop_output(stream);
    os_svc_semaphore_give(stream->stopped);
    os_svc_task_delete(NULL);
}

/* 仅在任务尚未创建或已确认退出后释放。 */
static void release_stream(usb_audio_stream_t *stream)
{
    if (stream->stopped) os_svc_semaphore_delete(stream->stopped);
    if (stream->wake) os_svc_semaphore_delete(stream->wake);
    os_svc_free(stream);
}

int usb_audio_svc_start(audio_dev_base_t *dev)
{
    const audio_dev_config_t config = {
        .sample_rate = USB_AUDIO_SAMPLE_RATE_HZ, .bits = 16u, .channels = 2u
    };
    usb_audio_stream_t *stream;
    int ret;

    if (!dev) return ERR_PARAM;
    if (s_stream) return ERR_BUSY;

    stream = os_svc_malloc(sizeof(*stream));
    if (!stream) return ERR_NO_MEM;
    memset(stream, 0, sizeof(*stream));
    stream->dev = dev;
    stream->min_read_bytes = UINT32_MAX;
    stream->wake = os_svc_semaphore_create(1u, 0u);
    stream->stopped = os_svc_semaphore_create(1u, 0u);
    if (!stream->wake || !stream->stopped) {
        release_stream(stream);
        return ERR_NO_MEM;
    }

    /* 已独占设备，枚举前静音换钟。等到攒够 8 ms 再换钟，环形缓冲只剩约 13 ms。 */
    ret = audio_dev_config(dev, &config);
    if (ret != ERR_OK) {
        release_stream(stream);
        return ret;
    }
    if (!os_svc_task_create("usb_audio", stream_task, stream,
                            USB_AUDIO_STACK_WORDS, OS_PRIO_HIGH)) {
        release_stream(stream);
        return ERR_NO_MEM;
    }
    os_svc_enter_critical();
    stream->active = s_host_active;
    s_stream = stream;
    os_svc_exit_critical();
    return ERR_OK;
}

int usb_audio_svc_stop(void)
{
    usb_audio_stream_t *stream = s_stream;
    int ret;

    if (!stream) return ERR_OK;
    /* USB 端点可继续接收。先在屏蔽 USB IRQ 时撤下播放会话，再回收资源。 */
    os_svc_enter_critical();
    s_stream = NULL;
    stream->closing = 1u;
    os_svc_exit_critical();
    os_svc_semaphore_give(stream->wake);
    /* 输出任务只等待 USB 信号或执行带超时的设备操作。 */
    os_svc_semaphore_take(stream->stopped, OS_WAIT_FOREVER);
    ret = stream->stop_result;
    release_stream(stream);
    return ret;
}

void usb_audio_svc_set_active(uint8_t active)
{
    usb_audio_stream_t *stream;
    int isr = os_svc_in_isr();

    if (!isr) os_svc_enter_critical();
    s_host_active = active;
    stream = s_stream;
    if (stream && stream->active != active) {
        stream->write_pos = 0u;
        stream->read_pos = 0u;
        stream->feedback_error = 0;
        stream->active = active;
        stream->generation++;
        if (isr) os_svc_semaphore_give_isr(stream->wake);
        else os_svc_semaphore_give(stream->wake);
    }
    if (!isr) os_svc_exit_critical();
}

void usb_audio_svc_received(const uint8_t *packet, uint16_t bytes)
{
    usb_audio_stream_t *stream = s_stream;
    uint32_t fill;
    uint32_t offset;
    uint32_t first;

    if (!stream || !stream->active) return;
    if (bytes == 0u || bytes > USB_AUDIO_MAX_PACKET || bytes % USB_AUDIO_FRAME_BYTES != 0u) {
        stream->invalid_packets++;
        return;
    }
    stream->rx_packets++;
    stream->rx_frames += bytes / USB_AUDIO_FRAME_BYTES;
    fill = ring_fill(stream);
    if (bytes > USB_AUDIO_RING_BYTES - fill) {
        stream->overruns++;
        return;
    }

    offset = stream->write_pos & (USB_AUDIO_RING_BYTES - 1u);
    first = USB_AUDIO_RING_BYTES - offset;
    if (first > bytes) first = bytes;
    memcpy(stream->ring + offset, packet, first);
    memcpy(stream->ring, packet + first, bytes - first);
    stream->write_pos += bytes;
    fill += bytes;
    if (fill > stream->max_fill_bytes) stream->max_fill_bytes = fill;
    os_svc_semaphore_give_isr(stream->wake);
}

void usb_audio_svc_get_stats(usb_audio_stats_t *stats)
{
    usb_audio_stream_t *stream;

    memset(stats, 0, sizeof(*stats));
    os_svc_enter_critical();
    stats->host_active = s_host_active;
    stream = s_stream;
    if (stream) {
        stats->enabled = 1u;
        stats->output_on = stream->output_on;
        stats->rx_packets = stream->rx_packets;
        stats->rx_frames = stream->rx_frames;
        stats->invalid_packets = stream->invalid_packets;
        stats->out_incomplete = stream->out_incomplete;
        stats->overruns = stream->overruns;
        stats->underruns = stream->underruns;
        stats->fill_bytes = ring_fill(stream);
        stats->min_read_bytes = stream->min_read_bytes == UINT32_MAX ? 0u : stream->min_read_bytes;
        stats->max_fill_bytes = stream->max_fill_bytes;
        stats->feedback_sent = stream->feedback_sent;
        stats->feedback_done = stream->feedback_done;
        stats->feedback_incomplete = stream->feedback_incomplete;
        stats->feedback_q14 = stream->feedback_q14;
    }
    os_svc_exit_critical();
}

void usb_audio_svc_out_incomplete(void)
{
    usb_audio_stream_t *stream = s_stream;

    if (stream && stream->active) stream->out_incomplete++;
}

void usb_audio_svc_feedback_sent(uint32_t value)
{
    usb_audio_stream_t *stream = s_stream;

    if (stream) {
        stream->feedback_sent++;
        stream->feedback_q14 = value;
    }
}

void usb_audio_svc_feedback_result(uint8_t completed)
{
    usb_audio_stream_t *stream = s_stream;

    if (!stream) return;
    if (completed) stream->feedback_done++;
    else stream->feedback_incomplete++;
}

uint32_t usb_audio_svc_feedback(void)
{
    usb_audio_stream_t *stream = s_stream;
    int32_t error;
    int32_t correction;

    if (!stream || !stream->output_on) return USB_AUDIO_RATE_Q14;

    /* 平滑 DMA 分块带来的水位抖动；缓冲越满，主机送样速度越慢。 */
    error = (int32_t)ring_fill(stream) - (int32_t)USB_AUDIO_TARGET_BYTES;
    stream->feedback_error += (error * 64 - stream->feedback_error) / 8;
    correction = stream->feedback_error / 16;
    if (correction > USB_AUDIO_FEEDBACK_LIMIT) correction = USB_AUDIO_FEEDBACK_LIMIT;
    if (correction < -USB_AUDIO_FEEDBACK_LIMIT) correction = -USB_AUDIO_FEEDBACK_LIMIT;
    return (uint32_t)((int32_t)USB_AUDIO_RATE_Q14 - correction);
}
#endif /* APP_USB_AUDIO_EN */
