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

#include "lcd_driver_config.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_ext_fb.h"

#if (WEGUI_PORT == _GUI_KEY_PORT)
#include "stddef.h"
#include "wegui_4key_port.h"
#include "lcd_wegui_menu_mlist.h"
#include "lcd_wegui_tip.h"

static key_base_t *s_key_up;
static key_base_t *s_key_down;
static key_base_t *s_key_right;
static key_base_t *s_key_left;
static key_base_t *s_key_center;

/* 绑定已初始化的五键设备。 */
void wegui_bind_keys(const wegui_keys_t *keys)
{
    if (!keys) return;
    s_key_up = keys->up;
    s_key_down = keys->down;
    s_key_left = keys->left;
    s_key_right = keys->right;
    s_key_center = keys->center;
}

static uint8_t key_up_is_pressed(void)    { return s_key_up ? key_is_pressed(s_key_up) : 0; }
static uint8_t key_down_is_pressed(void)  { return s_key_down ? key_is_pressed(s_key_down) : 0; }
static uint8_t key_right_is_pressed(void) { return s_key_right ? key_is_pressed(s_key_right) : 0; }
static uint8_t key_left_is_pressed(void)  { return s_key_left ? key_is_pressed(s_key_left) : 0; }

static uint8_t key_center_is_pressed(void) { return s_key_center ? key_is_pressed(s_key_center) : 0; }

static uint8_t key_pressed_mask(void)
{
    uint8_t pressed = key_center_is_pressed() ? WEGUI_INPUT_CENTER : 0u;

	if (key_right_is_pressed()) pressed |= WEGUI_INPUT_DIRECTION | WEGUI_INPUT_RIGHT;
	if (key_up_is_pressed() || key_down_is_pressed() || key_left_is_pressed())
		pressed |= WEGUI_INPUT_DIRECTION;
    return pressed;
}

static wegui_program_key_cb_t s_program_key;

void wegui_set_program_key_callback(wegui_program_key_cb_t callback)
{
    s_program_key = callback;
}

static wegui_input_gate_t s_input_gate;

void wegui_set_input_gate(wegui_input_gate_t gate)
{
    s_input_gate = gate;
}

static void program_key_event(uint8_t key, Key_return_t event)
{
    if (s_program_key) s_program_key(key, event);
}

#define BUZZ_TIM_HANDLE (&htim3)
#define BUZZ_TIM_CHANNEL (TIM_CHANNEL_2)

static uint8_t s_buzz_volume = 1;

//-----------------------------蜂鸣器拓展-----------------------------
musicPlayer_t bz_Player;

//<<系统控制音>>
const bz_Music_t music_ctrl[] =
	{
		//{8000Hz,停顿50ms,播放20ms,再停顿0ms}
		{BZ_FREQ_PERIOD(8000), 50, 20, 0},
		{0, 0, 0, 0},
};

/*--------------------------------------------------------------
  * 名称: buzz_set_freq(uint16_t hz)
  * 传入: hz 频率
  * 功能: 设置蜂鸣器发声频率
  * 说明: 设置范围[50:10000]
----------------------------------------------------------------*/
void buzz_set_freq(uint16_t hz)
{
	uint32_t arr = 0;

	if (hz < 50U)
	{
		hz = 50U;
	}
	if (hz > 10000U)
	{
		hz = 10000U;
	}

	arr = (1000000U / hz);
	if (arr > 0U)
	{
		arr -= 1U;
	}

	// __HAL_TIM_SET_AUTORELOAD(BUZZ_TIM_HANDLE, arr);
	// __HAL_TIM_SET_COUNTER(BUZZ_TIM_HANDLE, 0U);
	buzz_set_volume(s_buzz_volume);
}
/*--------------------------------------------------------------
  * 名称: buzz_set_volume(uint8_t volume)
  * 传入: volume 音量
  * 功能: 设置底层音量(占空比)
  * 说明: 范围[0:16]
----------------------------------------------------------------*/
void buzz_set_volume(uint8_t volume)
{
	// uint32_t arr = __HAL_TIM_GET_AUTORELOAD(BUZZ_TIM_HANDLE);

	if (volume > 16U)
	{
		volume = 16U;
	}

	s_buzz_volume = volume;
	// __HAL_TIM_SET_COMPARE(BUZZ_TIM_HANDLE, BUZZ_TIM_CHANNEL, ((arr + 1U) * volume) / 80U);
}
/*--------------------------------------------------------------
  * 名称: buzz_on()
  * 功能: 打开蜂鸣器
----------------------------------------------------------------*/
void buzz_on()
{
}
/*--------------------------------------------------------------
  * 名称: buzz_off()
  * 功能: 关闭蜂鸣器
----------------------------------------------------------------*/
void buzz_off()
{
	// __HAL_TIM_SET_COMPARE(BUZZ_TIM_HANDLE, BUZZ_TIM_CHANNEL, 0U);
	// __HAL_TIM_SET_COUNTER(BUZZ_TIM_HANDLE, 0U);
}
/*--------------------------------------------------------------
  * 名称: buzz_play_music(const bz_Music_t *music)
  * 传入: music "乐谱"指针
  * 功能: 播放"乐谱"音乐
----------------------------------------------------------------*/
void buzz_play_music(const bz_Music_t *music)
{
	bz_Player.music = music;
	bz_Player.p_num = 0;
	bz_Player.step = 0;
}
/*--------------------------------------------------------------
  * 名称: buzz_music_player_is_busy()
  * 返回: 播放音乐中返回1 空闲中返回0
  * 功能:
----------------------------------------------------------------*/
uint8_t buzz_music_player_is_busy()
{
	if (bz_Player.music != NULL)
	{
		return 1;
	}
	else
	{
		return 0;
	}
}
/*--------------------------------------------------------------
  * 名称: Buzz_Init()
  * 功能: 蜂鸣器系统初始化
----------------------------------------------------------------*/
static void Buzz_Init()
{

	buzz_set_volume(1U);
	buzz_off();
}
static void buzz_timer_irq()
{
	static const bz_Music_t *lastime_music = NULL;
	if (lastime_music != bz_Player.music)
	{
		buzz_off();
		lastime_music = bz_Player.music;
	}
	else if (bz_Player.music != NULL)
	{
		switch (bz_Player.step)
		{
		case 0: // 0.设置声调
		{
			if ((bz_Player.music[bz_Player.p_num].bz_freq != 0x00) ||
				(bz_Player.music[bz_Player.p_num].stop1_time != 0) ||
				(bz_Player.music[bz_Player.p_num].tone_time != 0x00) ||
				(bz_Player.music[bz_Player.p_num].stop2_time != 0))
			{
				if (bz_Player.music[bz_Player.p_num].bz_freq != 0x00)
				{
					// 设置周期值
					// __HAL_TIM_SET_AUTORELOAD(BUZZ_TIM_HANDLE, bz_Player.music[bz_Player.p_num].bz_freq);
					// __HAL_TIM_SET_COUNTER(BUZZ_TIM_HANDLE, 0U);
					// 重新设置占空比值音量
					buzz_set_volume(wegui.setting.voice_volume);
				}
				if (bz_Player.music[bz_Player.p_num].stop1_time == 0)
				{
					if ((bz_Player.music[bz_Player.p_num].tone_time != 0) && (bz_Player.music[bz_Player.p_num].bz_freq != 0x00))
					{
						buzz_on();
					}
					bz_Player.step = 2;
				}
				else
				{
					buzz_off();
					bz_Player.step = 1;
				}
				bz_Player.timer = 0;
			}
			else
			{
				buzz_off();
				bz_Player.music = NULL;
			}
		}
		break;
		case 1: // 1.停顿
		{
			if (++bz_Player.timer >= bz_Player.music[bz_Player.p_num].stop1_time)
			{
				if ((bz_Player.music[bz_Player.p_num].tone_time != 0) && (bz_Player.music[bz_Player.p_num].bz_freq != 0x00))
				{
					buzz_on();
					bz_Player.step = 3;
				}
				else
				{
					bz_Player.step = 2;
				}
				bz_Player.timer = 0;
			}
		}
		break;
		case 2: // 2.播放
		{
			if (++bz_Player.timer >= bz_Player.music[bz_Player.p_num].tone_time)
			{
				if (bz_Player.music[bz_Player.p_num].stop2_time > 0)
				{
					buzz_off();
				}
				bz_Player.timer = 0;
				bz_Player.step = 3;
			}
		}
		break;
		case 3: // 3.再停顿
		{
			if (++bz_Player.timer >= bz_Player.music[bz_Player.p_num].stop2_time)
			{
				bz_Player.p_num++;
				bz_Player.step = 0;
			}
		}
		break;
		}
	}
}

//-------------------------------------按键结构体-------------------------------------

typedef enum Key_state // 按键状态
{
	key_state_none = 0,
	short_press_and_hold,	  // 短按中
	long_press_and_hold,	  // 长按中
	long_long_press_and_hold, // 超长按中
} Key_state_t;

typedef struct mykey // 变量结构体
{
	Key_state_t keysw_state;
	uint16_t keysw_det_count;  // 时间计数值1
	uint16_t keysw_det_count2; // 时间计数值2
} mykey_t;

/*--------------------------------------------------------------
  * 创建五个按键结构体
----------------------------------------------------------------*/
mykey_t key_left;
mykey_t key_right;
mykey_t key_up;
mykey_t key_down;
static mykey_t s_key_center_state;
static menu_t *s_key_menu;
static uint8_t s_wait_release;

//----------------------------短按长按超长按+连续长按超长按------------------------------------
#define key_delay_count 10			// 按下消抖次数
#define key_long_count 500			//"短按"到"长按"的计数时间
#define key_long_trig_count 80		//"连续长按"的机关枪间隔触发时间
#define key_long_long_count 2000	//"长按"到"超长按"的计数时间
#define key_long_long_trig_count 12 //"连续超长按"的机关枪间隔触发时间

Key_return_t Keysw_det(mykey_t *p, uint8_t pin_state, uint16_t ms_stick)
{
	if (pin_state)
	{
		p->keysw_det_count += ms_stick;
		switch (p->keysw_state)
		{
		case key_state_none:
		{
			p->keysw_det_count2 = 0;
			if (p->keysw_det_count >= key_delay_count)
			{
				p->keysw_state = short_press_and_hold;
				p->keysw_det_count = 0;
				return start_short_press;
			}
		}
		break;
		case short_press_and_hold:
		{
			p->keysw_det_count2 = 0;
			if (p->keysw_det_count >= key_long_count)
			{
				p->keysw_state = long_press_and_hold;
				p->keysw_det_count = 0;
				return start_long_press;
			};
		}
		break;
		case long_press_and_hold:
		{
			p->keysw_det_count2 += ms_stick;
			if ((p->keysw_det_count >= key_long_long_count))
			{
				p->keysw_state = long_long_press_and_hold;
				p->keysw_det_count = 0;
				return start_long_long_press;
			}
			if (p->keysw_det_count2 >= key_long_trig_count)
			{
				p->keysw_det_count2 -= key_long_trig_count;
				return long_press_trig;
			}
		}
		break;
		case long_long_press_and_hold:
		{
			if (p->keysw_det_count >= key_long_long_trig_count)
			{
				p->keysw_det_count = 0;
				return long_long_press_trig;
			}
		}
		break;
		}
	}
	else
	{
		p->keysw_det_count2 = 0;
		switch (p->keysw_state)
		{
		case key_state_none:
		{
			p->keysw_det_count = 0;
		}
		break;
		case short_press_and_hold:
		{
			p->keysw_det_count = 0;
			p->keysw_state = key_state_none;
			return end_short_press;
		} // break;
		case long_press_and_hold:
		{
			p->keysw_det_count = 0;
			p->keysw_state = key_state_none;
			return end_long_press;
		} // break;
		case long_long_press_and_hold:
		{
			p->keysw_det_count = 0;
			p->keysw_state = key_state_none;
			return end_long_press;
		} // break;
		}
	}
	return key_return_none;
}
/*--------------------------------------------------------------
  * 名称: key_par_init(mykey_t *p)
  * 功能: 按键结构体初始化
----------------------------------------------------------------*/
void key_par_init(mykey_t *p)
{
	p->keysw_state = key_state_none;
	p->keysw_det_count = 0;
	p->keysw_det_count2 = 0;
}

/* 统一清除五键检测状态，供页面切换和熄屏唤醒等待使用。 */
static void key_port_reset_all(void)
{
	key_par_init(&key_up);
	key_par_init(&key_down);
	key_par_init(&key_left);
	key_par_init(&key_right);
	key_par_init(&s_key_center_state);
}

/* 清除检测状态并拦截当前按住操作，直到五键全部松开。 */
void wegui_wait_key_release(void)
{
	s_wait_release = 1;
	key_port_reset_all();
}

uint8_t wegui_key_release_pending(void)
{
	return s_wait_release;
}

/*--------------------------------------------------------------
  * 名称: key_up_func(uint16_t ms_stick)
  * 传入: ms_stick 距离上次运行的时间,传入用于计算时间
  * 功能: 自定义按键功能
  * 说明: 范围[0:16]
----------------------------------------------------------------*/
static void key_up_func(uint16_t ms_stick)
{
	Key_return_t i = Keysw_det(&key_up, BOOL_KEY_UP_IS_PRESSED(), ms_stick);
	switch (wegui.tip.state)
	{
	//-------------------弹窗忙率:优先处理弹窗---------------------
	case ENTERING:
	case DISPLAYING:
	{
		switch (wegui.tip.type)
		{
		case message:
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				wegui_tip_quit();
				wegui_wait_key_release();
				buzz_play_music(music_ctrl);
				break;
			default:
				break;
			}
		}
		break;
		case slider:
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				wegui_tip_save_and_quit();
				wegui_wait_key_release();
				buzz_play_music(music_ctrl);
				break;
			default:
				break;
			}
		}
		break;
		}
	}
	break;
	//-------------------弹窗空闲:处理菜单/APP---------------------
	default:
		case FREE:	  // 弹窗已退出
		case EXITING: // 弹窗正在退出
		{
			switch (wegui.menu->menuType)
			{
			case mList: // 列表菜单
			{
				switch (i)
				{
				case start_short_press:	   // 开始短按
				case start_long_press:	   // 开始长按
				case long_press_trig:	   // 连续长按
				case long_long_press_trig: // 连续超长按
					/* 只有首次按下允许循环，长按连发到边界后停住。 */
					if (fb_is_active() ? fb_key_handler(1, i == start_short_press)
					                   : wegui_mlist_cursor_Prev(i == start_short_press))
					{
						buzz_play_music(music_ctrl);
					}
					break;
				default:
					break;
				}
			}
			break;
			case mPorgram: // 自定义功能APP
				program_key_event(1, i);
				break;
			case wCheckBox: // 控件:复选框(默认不会进入控件菜单,只会以Tip弹窗形式运行)
				break;
			case wSlider: // 控件:滑条(默认不会进入控件菜单,只会以Tip弹窗形式运行)
				break;
			case wMessage:
				break;
			}
		}
	break;
	}
}

/*--------------------------------------------------------------
  * 名称: key_down_func(uint16_t ms_stick)
  * 传入: ms_stick 距离上次运行的时间
  * 功能: 自定义按键功能
  * 说明: 传入ms_stick用于按键计算时间
----------------------------------------------------------------*/
static void key_down_func(uint16_t ms_stick)
{
	Key_return_t i = Keysw_det(&key_down, BOOL_KEY_DOWN_IS_PRESSED(), ms_stick);
	switch (wegui.tip.state)
	{
	//-------------------弹窗忙率:优先处理弹窗---------------------
	case ENTERING:
	case DISPLAYING:
	{
		switch (wegui.tip.type)
		{
		case message:
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				wegui_tip_quit();
				wegui_wait_key_release();
				buzz_play_music(music_ctrl);
				break;
			default:
				break;
			}
		}
		break;
		case slider:
			if (i == start_short_press && wegui.tip.cancel_on_down)
			{
				wegui_tip_quit();
				wegui_wait_key_release();
				buzz_play_music(music_ctrl);
			}
			break;
		}
	}
	break;
	//-------------------弹窗空闲:处理菜单/APP---------------------
	case FREE:	  // 弹窗已退出
	case EXITING: // 弹窗正在退出
	default:
	{
		switch (wegui.menu->menuType)
		{
		case mList: // 列表菜单
		{
			switch (i)
			{
			case start_short_press:	   // 开始短按
			case start_long_press:	   // 开始长按
			case long_press_trig:	   // 连续长按
			case long_long_press_trig: // 连续超长按
				/* 松开再按才允许跨过边界，超长按加速也遵循此规则。 */
				if (fb_is_active() ? fb_key_handler(3, i == start_short_press)
				                   : wegui_mlist_cursor_Next(i == start_short_press))
				{
					buzz_play_music(music_ctrl);
				}
				break;
			default:
				break;
			}
		}
		break;
		case mPorgram: // 自定义功能APP
			program_key_event(3, i);	// 自绘页面按键事件
		break;
		case wCheckBox: // 控件:复选框(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wSlider: // 控件:滑条(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wMessage:
			break;
		}
	}
	}
}

/*--------------------------------------------------------------
  * 名称: key_left_func(uint16_t ms_stick)
  * 传入: ms_stick 距离上次运行的时间
  * 功能: 自定义按键功能
  * 说明: 传入ms_stick用于按键计算时间
----------------------------------------------------------------*/
static void key_left_func(uint16_t ms_stick)
{
	Key_return_t i = Keysw_det(&key_left, BOOL_KEY_LEFT_IS_PRESSED(), ms_stick);
	switch (wegui.tip.state)
	{
	//-------------------弹窗忙率:优先处理弹窗---------------------
	case ENTERING:
	case DISPLAYING:
	{
		switch (wegui.tip.type)
		{
		case message:
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				wegui_tip_quit();
				wegui_wait_key_release();
				break;
			default:
				break;
			}
		}
		break;
		case slider:
		{
			switch (i)
			{
			case start_short_press:	   // 开始短按
			case start_long_press:	   // 开始长按
			case long_press_trig:	   // 连续长按
			case long_long_press_trig: // 连续超长按
				if (wegui_tip_value_dec())
				{
					buzz_play_music(music_ctrl);
				}
				break;
			default:
				break;
			}
		}
		break;
		}
	}
	break;
	//-------------------弹窗空闲:处理菜单/APP---------------------
	case FREE:	  // 弹窗已退出
	case EXITING: // 弹窗正在退出
	default:
	{
		switch (wegui.menu->menuType)
		{
		case mList: // 列表菜单
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				if (fb_is_active())
				{
					fb_key_handler(2, 0);
				}
				else if (wegui_mlist_Back_menu())
				{
					buzz_play_music(music_ctrl);
				}
				break;
			default:
				break;
			}
		}
		break;
		case mPorgram: // 自定义功能APP
			program_key_event(2, i);	// 自绘页面按键事件
		break;
		case wCheckBox: // 控件:复选框(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wSlider: // 控件:滑条(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wMessage:
			break;
		}
	}
	break;
	}
}

static void key_right_func(uint16_t ms_stick)
{
	Key_return_t i = Keysw_det(&key_right, BOOL_KEY_RIGHT_IS_PRESSED(), ms_stick);
	//-------------------弹窗忙率:优先处理弹窗---------------------
	switch (wegui.tip.state)
	{
	case ENTERING:
	case DISPLAYING:
	{
		switch (wegui.tip.type)
		{
		case message:
		{
			switch (i)
			{
			case start_short_press: // 开始短按
				wegui_tip_quit();
				wegui_wait_key_release();
				buzz_play_music(music_ctrl);
				break;
			default:
				break;
			}
		}
		break;
		case slider:
		{
			switch (i)
			{
			case start_short_press:	   // 开始短按
			case start_long_press:	   // 开始长按
			case long_press_trig:	   // 连续长按
			case long_long_press_trig: // 连续超长按
				if (wegui_tip_value_add())
				{
					buzz_play_music(music_ctrl);
				}
				break;
			default:
				break;
			}
		}
		break;
		}
	}
	break;
	//-------------------弹窗空闲:处理菜单/APP---------------------
	case FREE:	  // 弹窗已退出
	case EXITING: // 弹窗正在退出
	default:
	{
		switch (wegui.menu->menuType)
		{
		case mList: // 列表菜单
		{
			switch (i)
			{
			case start_short_press: // 开始短按
			{
				if (fb_is_active())
				{
					fb_key_handler(4, 0);
				}
				else if (wegui_mlist_Enter_cursor()) // 光标确认
				{
					buzz_play_music(music_ctrl);
				}
				break;
			}
			default:
				break;
			}
		}
		break;
		case mPorgram: // 自定义功能APP
			program_key_event(4, i);	// 自绘页面按键事件
		break;
		case wCheckBox: // 控件:复选框(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wSlider: // 控件:滑条(默认不会进入控件菜单,只会以Tip弹窗形式运行)
			break;
		case wMessage:
			break;
		}
	}
	break;
	}
}

static void key_center_func(uint16_t ms_stick)
{
	Key_return_t event = Keysw_det(&s_key_center_state, key_center_is_pressed(), ms_stick);
	if (event == key_return_none) return;
	if (wegui.tip.state == ENTERING || wegui.tip.state == DISPLAYING)
	{
		/* 弹窗消费整次按键，弹窗超时也不能让松键落到下一层。 */
		if (event == start_short_press)
		{
			if (wegui.tip.type == slider) wegui_tip_save_and_quit();
			else wegui_tip_quit();
			wegui_wait_key_release();
		}
		return;
	}
	if (wegui.menu->menuType == mPorgram)
		program_key_event(5, event);
	else if (wegui.menu->menuType == mList)
	{
		/* 列表在短按松开时确认，长按留给收藏、歌单的行操作。 */
		if (event == end_short_press)
		{
			if (fb_is_active()) fb_key_handler(4, 0);
			else if (wegui_mlist_Enter_cursor()) buzz_play_music(music_ctrl);
			wegui_wait_key_release();
		}
		else if (fb_is_active() && event == start_long_press)
			program_key_event(5, event);
	}
}

/* 进入或离开自绘页面时等待松键，普通菜单切换沿用原有检测状态 */
static uint8_t key_port_wait_release(void)
{
	if (s_key_menu != wegui.menu)
	{
		if (wegui.menu->menuType == mPorgram ||
		    (s_key_menu && s_key_menu->menuType == mPorgram))
		{
			wegui_wait_key_release();
		}
		s_key_menu = wegui.menu;
	}
	if (!s_wait_release) return 0;
	if (key_up_is_pressed() || key_down_is_pressed() || key_left_is_pressed() ||
	    key_right_is_pressed() || key_center_is_pressed()) return 1;
	s_wait_release = 0;
	return 1;
}

/*--------------------------------------------------------------
  * 名称: wegui_4key_port_init()
  * 功能: 初始化五键状态与蜂鸣器
----------------------------------------------------------------*/
void wegui_4key_port_init(void)
{
	// 按键io初始化
	key_left_io_Init();
	key_up_io_init();
	key_down_io_init();
	key_right_io_init();

	// 按键变量初始化
	key_par_init(&key_left);
	key_par_init(&key_right);
	key_par_init(&key_up);
	key_par_init(&key_down);
	key_par_init(&s_key_center_state);
	s_key_menu = NULL;
	s_wait_release = 0;

	// 蜂鸣器
	Buzz_Init();
}

/*--------------------------------------------------------------
  * 名称: wegui_4key_port_task(uint16_t ms)
  * 传入: ms 距离上次轮询的毫秒数
  * 功能: 轮询五键并分发按键事件
----------------------------------------------------------------*/
void wegui_4key_port_task(uint16_t ms)
{
	static void (*const handlers[])(uint16_t) = {
		key_up_func, key_down_func, key_left_func, key_right_func, key_center_func
	};
	uint8_t i;

	if (!wegui.menu) return;
	if (s_input_gate && s_input_gate(key_pressed_mask()))
	{
		wegui_wait_key_release();
		return;
	}
	if (key_port_wait_release()) return;
	for (i = 0; i < sizeof(handlers) / sizeof(handlers[0]); i++)
	{
		handlers[i](ms);
		/* 同页回调可重新启用门禁，此时立即结束本轮扫描。 */
		if (s_wait_release) return;
		if (!wegui.menu) return;
		if (s_key_menu != wegui.menu && (s_key_menu->menuType == mPorgram ||
		    wegui.menu->menuType == mPorgram)) return;
	}
}

/*--------------------------------------------------------------
  * 名称: wegui_4key_port_irq()
  * 功能: 在定时中断中驱动蜂鸣器
----------------------------------------------------------------*/
void wegui_4key_port_irq(void)
{
	buzz_timer_irq();
}

#endif
