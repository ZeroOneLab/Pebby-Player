/*
	Copyright 2025 Lu Zhihao

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
*/

#ifndef WEGUI_4KEY_PORT_H_
#define WEGUI_4KEY_PORT_H_

#include "key_dev.h"

/*---------------------
	*  ---默认EC接口---
	*  |A  | A8
	*  |B  | A10
	*  |K  | A9 
	*
	*  -默认蜂鸣器接口-
	*  A1
----------------------*/
/*
   ___|    ___|    ___    
  |   |   |   |   |   |   
A_|   |___|   |___|   |___
     _|_     _|_     ___   
    | | |   | | |   |   |  
B___| | |___| | |___|   |__
      |       |
	
	提示:若外接编码器无反应,尝试动一动开发板上的编码器
	
*/

//-------------------------------------按键配置-------------------------------------
/* 方向键 io 初始化宏（GPIO 由 key_gpio_create 完成，此处为空实现） */
#define key_up_io_init()
#define key_down_io_init()
#define key_left_io_Init()
#define key_right_io_init()

typedef struct {
    key_base_t *up;      /**< 上键 */
    key_base_t *left;    /**< 左键 */
    key_base_t *down;    /**< 下键 */
    key_base_t *right;   /**< 右键 */
    key_base_t *center;  /**< 中键 */
} wegui_keys_t;

/**
 * @brief   绑定五键设备，复制设备指针
 * @param   [in] keys: 设备绑定；未使用的按键可为空
 * @retval  无
 * @note    在端口初始化前调用，设备对象在使用期间保持有效。
 */
void wegui_bind_keys(const wegui_keys_t *keys);
#define BOOL_KEY_UP_IS_PRESSED()     key_up_is_pressed()
#define BOOL_KEY_DOWN_IS_PRESSED()   key_down_is_pressed()
#define BOOL_KEY_RIGHT_IS_PRESSED()  key_right_is_pressed()
#define BOOL_KEY_LEFT_IS_PRESSED()   key_left_is_pressed()

typedef enum Key_return // 返回值
{
	key_return_none = 0,
	start_short_press,	   // 开始短按
	start_long_press,	   // 开始长按
	start_long_long_press, // 开始超长按
	long_press_trig,	   // 连续长按(机关枪)
	long_long_press_trig,  // 连续超长按(机关枪)
	end_short_press,	   // 短按结束
	end_long_press,		   // 长按结束
	end_long_long_press,   // 超长按结束

} Key_return_t;

/*--------------------------------------------------------------
  * 名称: wegui_4key_port_init()
  * 功能: 初始化五键状态与蜂鸣器
----------------------------------------------------------------*/
void wegui_4key_port_init(void);

/*--------------------------------------------------------------
  * 名称: wegui_4key_port_task(uint16_t ms)
  * 传入: ms 距离上次轮询的毫秒数
  * 功能: 轮询五键并分发按键事件
----------------------------------------------------------------*/
void wegui_4key_port_task(uint16_t ms);
/*--------------------------------------------------------------
  * 名称: wegui_4key_port_irq()
  * 功能: 在定时中断中驱动蜂鸣器
----------------------------------------------------------------*/
void wegui_4key_port_irq(void);

/** @brief 自绘页面按键：1 上、2 左、3 下、4 右、5 中。 */
typedef void (*wegui_program_key_cb_t)(uint8_t key, Key_return_t event);

/** @brief 在 UI 任务初始化时注册自绘页面的按键处理函数。 */
void wegui_set_program_key_callback(wegui_program_key_cb_t callback);

/**
 * @brief   等待五键全部松开后恢复输入
 * @param   无
 * @retval  无
 * @note    仅在 UI 任务调用。立即清除检测状态，丢弃当前按住及松开事件，
 *          供同一页面切换输入上下文时使用。
 */
void wegui_wait_key_release(void);

/** @brief 当前按键是否已被消费，仍在等待全部松开。 */
uint8_t wegui_key_release_pending(void);

enum {
    WEGUI_INPUT_DIRECTION = 0x01u,
    WEGUI_INPUT_CENTER = 0x02u,
    WEGUI_INPUT_RIGHT = 0x04u, /**< 与 DIRECTION 同时置位，供临时引导页使用 */
};
/**
 * @brief 按键输入门禁，在五键状态机之前调用
 * @param [in] pressed: WEGUI_INPUT_* 按键位掩码
 * @return 非 0 表示消费本轮按键并等待全部松开；0 表示继续正常处理
 */
typedef uint8_t (*wegui_input_gate_t)(uint8_t pressed);

/** @brief 注册按键输入门禁；传 NULL 取消。 */
void wegui_set_input_gate(wegui_input_gate_t gate);

//-----------------------------蜂鸣器拓展-----------------------------
typedef struct
{
	uint16_t bz_freq;  //声调频率
	uint16_t stop1_time;//开始停顿时间
	uint16_t tone_time;//声调播放时间
	uint16_t stop2_time;//结束停顿时间
}bz_Music_t;

typedef struct
{
	const bz_Music_t *music;
	uint16_t p_num;
	uint16_t timer;
	uint8_t step;
}musicPlayer_t;

#define BZ_FREQ_PERIOD(freq_hz) ((uint16_t)(1000000/freq_hz-1))

/*--------------------------------------------------------------
  * 名称: buzz_set_freq(uint16_t hz)
  * 传入: hz 频率
  * 功能: 设置蜂鸣器发声频率
  * 说明: 设置范围[50:10000]
----------------------------------------------------------------*/
void buzz_set_freq(uint16_t hz);

/*--------------------------------------------------------------
  * 名称: buzz_set_volume(uint8_t volume)
  * 传入: volume 音量
  * 功能: 设置底层音量(占空比)
  * 说明: 范围[0:16]
----------------------------------------------------------------*/
void buzz_set_volume(uint8_t volume);

/*--------------------------------------------------------------
  * 名称: buzz_on()
  * 功能: 打开蜂鸣器
----------------------------------------------------------------*/
void buzz_on(void);

/*--------------------------------------------------------------
  * 名称: buzz_off()
  * 功能: 关闭蜂鸣器
----------------------------------------------------------------*/
void buzz_off(void);

/*--------------------------------------------------------------
  * 名称: buzz_play_music(const bz_Music_t *music)
  * 传入: music "乐谱"指针
  * 功能: 播放"乐谱"音乐
----------------------------------------------------------------*/
void buzz_play_music(const bz_Music_t *music);

/*--------------------------------------------------------------
  * 名称: buzz_music_player_is_busy()
  * 返回: 播放音乐中返回1 空闲中返回0
  * 功能: 
----------------------------------------------------------------*/
uint8_t buzz_music_player_is_busy(void);

#endif
