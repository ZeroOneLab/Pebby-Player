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
#include "lcd_wegui_menu_mlist.h"
#if WEGUI_FB_EN
#include "lcd_wegui_ext_fb.h"
#endif

mList_par_t mList_par;

void wegui_mList_Init()
{
	uint8_t max=0;
	if(lcd_driver.fonts_ASCII != 0x00)
	{
		if(max<lcd_driver.fonts_ASCII->high)
		{
			max = lcd_driver.fonts_ASCII->high;
		}
	}
	if(lcd_driver.fonts_UTF8 != 0x00)
	{
		if(max<lcd_driver.fonts_UTF8->high)
		{
			max = lcd_driver.fonts_UTF8->high;
		}
	}
	if(max == 0){max=12;}

	#ifndef MLIST_MENU_YSCAPE
		#define MLIST_MENU_YSCAPE (mList_par.list_font_high/2)
	#endif
	
	mList_par.list_font_high = max;      //菜单文字高度
	mList_par.list_y_scape = mList_par.list_font_high + MLIST_MENU_YSCAPE;    //菜单换行距离 //在.h自定义设置间距MLIST_MENU_YSCAPE

	mList_par.list_y_offset_target = 0; //菜单下移位置目标值
	mList_par.list_y_offset_cur = 0;    //菜单下移位置当前值
	mList_par.list_animation_temp_y = 0;//动画运行变量

	mList_par.cursor_id=0;              //光标指向第几个列表id
	//mList_par.cursor_box_x0=5;          //光标矩形目标位置x
	mList_par.cursor_box_y0=0;          //光标矩形目标位置y
	//mList_par.cursor_box_x0=0;          //光标矩形目标位置x
	//mList_par.cursor_box_y0=0;          //光标矩形目标位置y

	mList_par.scroll_bar_len=SCREEN_HIGH;//滚动条长度
	mList_par.scrool_timer = 0;
	mList_par.scroll_y_offset_save = 0;

	//默认菜单主题颜色
	/*
	//有主题,不还原默认颜色
	#ifdef LCD_USE_RGB565
		#if (LCD_COLOUR_BIT>=1)
		rgb_set_driver_colour(0,COLOUR_MLIST_DEFAULT_0);
		rgb_set_driver_colour(1,COLOUR_MLIST_DEFAULT_1);
		#endif
		#if (LCD_COLOUR_BIT>=2)
		rgb_set_driver_colour(2,COLOUR_MLIST_DEFAULT_2);
		rgb_set_driver_colour(3,COLOUR_MLIST_DEFAULT_3);
		#endif
		#if (LCD_COLOUR_BIT>=3)
		rgb_set_driver_colour(4,COLOUR_MLIST_DEFAULT_4);
		rgb_set_driver_colour(5,COLOUR_MLIST_DEFAULT_5);
		rgb_set_driver_colour(6,COLOUR_MLIST_DEFAULT_6);
		rgb_set_driver_colour(7,COLOUR_MLIST_DEFAULT_7);
		#endif
	#endif
	*/
}



/* 只读已经生效的单选状态，不依赖光标、菜单顺序或子项的完整描述。 */
static char *mlist_summary(menu_t *item)
{
	const mList_Par_t *list = &item->menuPar.mList_Par;
	if (!list->show_selection) return list->value_string;
	for (menu_t *p = item->subMenu; p; p = p->nextMenu) {
		if (p->menuType != wCheckBox) continue;
		const wCheckBox_Par_t *choice = &p->menuPar.wCheckBox_Par;
		if (choice->radio && choice->pstr && *choice->pstr)
			return wegui_get_string(choice->short_label, wegui.setting.language);
	}
	return NULL;
}

/* 标号按实际列表位置生成，切换语言、隐藏功能和动态改名都不影响顺序。 */
static wegui_list_row_t mlist_layout(menu_t *item, uint8_t index, int16_t y, uint8_t draw)
{
	const mList_Par_t *list = &wegui.menu->menuPar.mList_Par;
	char *s = wegui_get_string(item->discribe, wegui.setting.language);
	wegui_list_row_t row = {s, 6, 6};
#if WEGUI_FB_EN
	if (fb_is_active()) {
		row.text_x = fb_name_x();
		row.cursor_x = row.text_x + 1;
		return row;
	}
#endif
	if (wegui.setting.menu_numbers_en) {
		/* 一位和两位共享同一列，10、11 向左利用行首留白。 */
		int16_t step = lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
		row.text_x = 7 + (index >= 100u ? 3 : 2) * step;
		row.cursor_x = row.text_x;
		if (draw) {
			char number[4];
			int16_t x = index < 10u ? 3 : 0;
			my_itoa(index, number, 10);
			for (char *digit = number; *digit; ++digit, x += step)
				lcd_draw_ascii(x, y, *digit);
			lcd_draw_ascii(x, y, '.');
		}
	}
	if (list->layout_row) list->layout_row(&row, index, y, draw);
	return row;
}

void wegui_show_mList(uint16_t farmes)
{
	#define LINE0_START_X_SCAPE 3  //标题位置
	uint8_t entering = !mList_par.list_animation_temp_y;
	int16_t temp_y;
	int16_t header_y = 0;
	int16_t cursor_limit = SCREEN_WIDTH - 1;
	char* string;
	uint8_t id;//序号
	uint8_t id_min;//当前界面可视的最小菜单id号
	menu_t* p;
	uint16_t temp_show_id_max;
	
	temp_y=0;
	//---------------------------------------1.菜单-------------------------------------------------
	lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_NORMAL_TEXT);//设定笔刷颜色
	/* 返回长列表时优先恢复历史位置，避免从首行滚过整页。 */
	if (entering) mList_par.list_y_offset_cur = mList_par.list_y_offset_target;

	if(farmes != 0)
	{
		//----------------A 菜单下拉渐变动画----------------
		#if (SCREEN_HIGH < 240) //分辨率小,下拉快一点
		{
			//使用P(PID)的方式,使当前值接近目标值
			//(cur_value:当前变量, target_value目标值, P:[0快:16慢], count:连续处理count次)
			//函数名称:Value_Change_PID_P(cur_value,target_value,P,count)
			Value_Change_PID_P( mList_par.list_animation_temp_y,
													(SCREEN_HIGH-1+SCREEN_HIGH/8),
													(4),//控制菜单下拉速度[1最快:16最慢]
													farmes);
	
			Value_Change_PID_P( mList_par.list_y_offset_cur,
													mList_par.list_y_offset_target,
													2,
													farmes);
		}
		#elif (SCREEN_HIGH <= 320) //分辨率大,下拉慢一点效果好
		{
			Value_Change_PID_P( mList_par.list_animation_temp_y,
													(SCREEN_HIGH-1+SCREEN_HIGH/8),
													(5),//控制菜单下拉速度[1最快:16最慢]
													farmes);
			Value_Change_PID_P( mList_par.list_y_offset_cur,
													mList_par.list_y_offset_target,
													2,
													farmes);
		}
		#else //分辨率大,下拉慢一点效果好
		{
			Value_Change_PID_P( mList_par.list_animation_temp_y,
													(SCREEN_HIGH-1+SCREEN_HIGH/8),
													(6),//控制菜单下拉速度[1最快:16最慢]
													farmes);
			Value_Change_PID_P( mList_par.list_y_offset_cur,
													mList_par.list_y_offset_target,
													2,
													farmes);
		}
		#endif
		//----------------B 关闭动画----------------
		//mList_par.list_animation_temp_y=(SCREEN_HIGH-1+SCREEN_HIGH/8);
		//mList_par.list_y_offset_cur=mList_par.list_y_offset_target;
		
	}



	/* 依据本帧的偏移选取首行，向上快速滚动时也不会漏画刚露出的行。 */
	id_min = (mList_par.list_y_offset_cur + mList_par.list_y_scape-mList_par.list_font_high)/mList_par.list_y_scape;
	p = wegui.menu->subMenu;
	//-----显示首行标题-----
	if(id_min==0)
	{
		if(mList_par.list_animation_temp_y < (-mList_par.list_y_offset_cur))
		{
			temp_y = mList_par.list_animation_temp_y;
		}
		else
		{
			temp_y = (-mList_par.list_y_offset_cur);
		}
		string=wegui_get_string(wegui.menu->titel,wegui.setting.language);
		if (!mList_par.cursor_id && string && *string != '<') {
			lcd_draw_ascii(LINE0_START_X_SCAPE, temp_y, '<');
			lcd_draw_utf8_string(LINE0_START_X_SCAPE + 7, temp_y, string);
		} else lcd_draw_utf8_string(LINE0_START_X_SCAPE, temp_y, string);
		header_y = temp_y;

		/*
		uint8_t str[6];
		itoa(SystemCoreClock/1000000,str,10);//数值转10进制字符串, 传递回给字符串指针
		str[2]='M';str[3]='H';str[4]='z';str[5]='\0';
		lcd_draw_utf8_string	(SCREEN_WIDTH - 1 - lcd_get_utf8_string_xlen(str) - 2,
															temp_y,
															str);
		*/
		if (!wegui.draw_menu_status) {
		#if (LCD_COLOUR_BIT == 1)
			lcd_draw_utf8_string	(SCREEN_WIDTH - 1 - lcd_get_utf8_string_xlen("OLED") - 2,
															temp_y,
															"OLED");//LOGO
		#else
			lcd_draw_utf8_string	(SCREEN_WIDTH - 1 - lcd_get_utf8_string_xlen("RGB") - 2,
															temp_y,
															"RGB");//LOGO
		#endif
		}


	}
	temp_show_id_max = 1+(mList_par.list_y_offset_cur +
	(mList_par.list_y_scape-mList_par.list_font_high) + SCREEN_HIGH)/mList_par.list_y_scape;

	#if WEGUI_FB_EN
	if (fb_draw_empty()) {
		if (wegui.draw_menu_status) wegui.draw_menu_status(header_y);
		return;
	}
	#endif
	//-----显示余下菜单-----
	if(p!=0x00)
	{
		for(id=0;(id+1)<id_min;id++){p=p->nextMenu;if(p==0x00){return ;}};
		while((p!=0x00)&&(temp_y<SCREEN_HIGH)&&(id<temp_show_id_max))
		{
			temp_y=mList_par.list_y_scape*(id+1)-mList_par.list_y_offset_cur;
			#if((COLOUR_MLIST_NORMAL_TEXT != COLOUR_MLIST_WSLIDER_NUM) || (COLOUR_MLIST_NORMAL_TEXT != COLOUR_MLIST_WMESSAGE_TEXT) || (COLOUR_MLIST_NORMAL_TEXT != COLOUR_MLIST_WCHECKBOX_BORDER)|| (COLOUR_MLIST_NORMAL_TEXT != COLOUR_MLIST_WCHECKBOX_INTER))//检测有无必要更换笔刷
				lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_NORMAL_TEXT);//设定笔刷颜色
			#endif
			wegui_list_row_t row = mlist_layout(p, id + 1u, temp_y, 1u);
			#if WEGUI_FB_EN
			if (fb_is_active()) {
				fb_draw_marker(id, row.text_x, temp_y);
				fb_draw_utf8_string(row.text_x, temp_y, row.text);
			} else
			#endif
				lcd_draw_utf8_string(row.text_x, temp_y, row.text);

			/* 选项摘要、状态和滑条共用右侧布局，光标与参数之间保留两列空白。 */
			char number[7];
			char *value = NULL;
			int16_t control_x = 0;
			switch (p->menuType)
			{
				case mList:
					value = mlist_summary(p);
					break;
				case wMessage:
					value = p->menuPar.wMessage_Par.Value_string;
					lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WMESSAGE_TEXT);
					break;
				case wSlider:
					if (p->menuPar.wSliderTip_Par.pvalue) {
						value = my_itoa(*p->menuPar.wSliderTip_Par.pvalue, number, 10);
						lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WSLIDER_NUM);
					}
					break;
				case wCheckBox:
				{
					control_x = SCREEN_WIDTH - 3 - mList_par.list_font_high;
					if (p->menuPar.wCheckBox_Par.radio) {
						control_x = SCREEN_WIDTH - 15;
						lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WCHECKBOX_BORDER);
						lcd_draw_circel_part(SCREEN_WIDTH - 10, temp_y + 6, 5, C_ALL);
						if (p->menuPar.wCheckBox_Par.pstr && *p->menuPar.wCheckBox_Par.pstr) {
							lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WCHECKBOX_INTER);
							lcd_fill_circel_part(SCREEN_WIDTH - 10, temp_y + 6, 2, C_ALL);
						}
						break;
					}
					//---外框---
					lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WCHECKBOX_BORDER);//设定笔刷颜色
					lcd_draw_rbox(SCREEN_WIDTH - 1 -1 +1 - mList_par.list_font_high -2 ,
																temp_y + 1 ,
																SCREEN_WIDTH - 1 -1 -2 ,
																temp_y + mList_par.list_font_high -1,
																2);
					//--内填充--
					#if (COLOUR_MLIST_WCHECKBOX_BORDER != COLOUR_MLIST_WCHECKBOX_INTER)//检测有无必要更换笔刷
					lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_WCHECKBOX_INTER);//设定笔刷颜色
					#endif
					if(p->menuPar.wCheckBox_Par.pstr != 0x00)
					{
						if(*p->menuPar.wCheckBox_Par.pstr != 0x00)
						{
							lcd_fill_box			(SCREEN_WIDTH - 1 -1 + 1 +2 - mList_par.list_font_high-2,
																temp_y +1 +2 ,
																SCREEN_WIDTH - 1 -1 -1 -2 - 1,
																temp_y + mList_par.list_font_high -1 -2);
						}
					}
					else//没有控制对象
					{
						//画个叉叉
						lcd_draw_line(SCREEN_WIDTH - 1 -1 + 1 +2 - mList_par.list_font_high-2,
														temp_y +1 +2 ,
														SCREEN_WIDTH - 1 -1 -1 -2 - 1,
														temp_y + mList_par.list_font_high -1 -2);

						lcd_draw_line(SCREEN_WIDTH - 1 -1 -1 -2 - 1,
														temp_y +1 +2 ,
														SCREEN_WIDTH - 1 -1 + 1 +2 - mList_par.list_font_high-2,
														temp_y + mList_par.list_font_high -1 -2);
					}
				}break;
				default: break;
			}
			if (value && *value) {
				int16_t margin = p->menuType == mList ? 5 : 3;
				int16_t x = SCREEN_WIDTH - margin - lcd_get_utf8_string_xlen(value);
				/* 遇到过长的翻译时优先保留完整行名。 */
				if (row.text_x + lcd_get_utf8_string_xlen(row.text) + 4 <= x) {
					control_x = x;
					lcd_draw_utf8_string(x, temp_y, value);
				}
			}
			if (control_x && id + 1u == mList_par.cursor_id) cursor_limit = control_x - 3;

			p=p->nextMenu;
			id++;
		}
	}

	//---------------------------------------2.光标-------------------------------------------------
	#define CURSOR_X_EXTENED_LEN 3 //光标矩形左方向延长
	#define CURSOR_Y_EXTENED_LEN 3 //光标矩形右方向延长
	#define CURSOR_R 4 //光标矩形圆角

	int16_t curr_target_x0;//光标左上角目标位置x
	int16_t curr_target_y0;//光标左上角目标位置y
	int16_t text_x;

	p = wegui.menu->subMenu;
	if(p==0x00){
		mList_par.cursor_box_x0=0;mList_par.cursor_box_y0=0;mList_par.cursor_box_x1=0;mList_par.cursor_box_y1=0;
		if (id_min == 0 && wegui.draw_menu_status) wegui.draw_menu_status(header_y);
		return;
	}

	/* 返回动态列表时条目数可能减少，先把旧光标约束到仍然存在的最后一行。 */
	for (id = 1; id < mList_par.cursor_id; ++id) {
		if (!p->nextMenu) {
			mList_par.cursor_id = id;
			break;
		}
		p = p->nextMenu;
	}

	//调整菜单位置使得光标完全显示

	curr_target_y0 = (mList_par.list_y_scape)*mList_par.cursor_id-mList_par.list_y_offset_target;
	if(curr_target_y0<0)
		mList_par.list_y_offset_target = mList_par.list_y_offset_target + curr_target_y0;
	else if(curr_target_y0>SCREEN_HIGH-1-mList_par.list_font_high)
		mList_par.list_y_offset_target = mList_par.list_y_offset_target + curr_target_y0 - (SCREEN_HIGH-1 - mList_par.list_font_high);


	//标题光标位置
	if(mList_par.cursor_id==0)
	{
		curr_target_x0 = LINE0_START_X_SCAPE;
		curr_target_y0 = mList_par.list_y_offset_target;
		string=wegui_get_string(wegui.menu->titel,wegui.setting.language);
		text_x = curr_target_x0 + (string && *string != '<' ? 7 : 0);
	}
	//子菜单项光标位置
	else
	{
		curr_target_y0=mList_par.list_y_scape*mList_par.cursor_id - mList_par.list_y_offset_cur;
		wegui_list_row_t row = mlist_layout(p, mList_par.cursor_id, curr_target_y0, 0u);
		curr_target_x0 = row.cursor_x;
		text_x = row.text_x;
		string = row.text;
	}


	if (entering) {
		mList_par.cursor_box_x0 = curr_target_x0;
		mList_par.cursor_box_x1 = curr_target_x0;
		mList_par.cursor_box_y0 = curr_target_y0;
	}
	if(farmes != 0)
	{
		//----------------A 光标矩形两点移动----------------
		//使用P(PID)的方式,使当前值接近目标值
		//(cur_value:当前变量, target_value目标值, P:[0快:16慢], count:连续处理count次)
		//函数名称:Value_Change_PID_P(cur_value,target_value,P,count)
		Value_Change_PID_P( mList_par.cursor_box_y0,
												(curr_target_y0),
												(2),
												//(SCREEN_HIGH/64+1),
												(farmes));
		/* 滚动到标题时，光标完全离开序号列后才向左展开。 */
		if (mList_par.cursor_id) {
			mList_par.cursor_box_x0 = curr_target_x0;
		} else if (mList_par.cursor_box_y0 + mList_par.list_font_high <
		               mList_par.list_y_scape - mList_par.list_y_offset_cur) {
			Value_Change_PID_P(mList_par.cursor_box_x0, curr_target_x0, 3, farmes);
		}



		//----------------A 光标右上角移动----------------
		//使用P(PID)的方式,使当前值接近目标值
		//(cur_value:当前变量, target_value目标值, P:[0快:16慢], count:连续处理count次)
		//函数名称:Value_Change_PID_P(cur_value,target_value,P,count)
		int16_t right = text_x + lcd_get_utf8_string_xlen(string);
		Value_Change_PID_P(mList_par.cursor_box_x1, right, 1, farmes);

	}

	int16_t cursor_right = mList_par.cursor_box_x1 + CURSOR_Y_EXTENED_LEN;
	if (cursor_right > cursor_limit) cursor_right = cursor_limit;
	lcd_set_driver_mode(write_inverse);
	lcd_fill_rbox( mList_par.cursor_box_x0-CURSOR_X_EXTENED_LEN,
	                mList_par.cursor_box_y0,
	                cursor_right,
	                mList_par.cursor_box_y0+mList_par.list_font_high,//mList_par.cursor_box_y1,
	                CURSOR_R);//画方框, 输入x起点 Y起点, x终点, y终点, r倒圆角
	/* 首行立即显示，文字、图标、复选框和光标一起从上到下展开。 */
	if (!mList_par.list_y_offset_cur) {
		uint16_t hidden_y = mList_par.list_y_scape + mList_par.list_font_high + 1 + mList_par.list_animation_temp_y;
		if (hidden_y < SCREEN_HIGH) {
			lcd_set_driver_mode(write_0);
			lcd_fill_box(0, hidden_y, SCREEN_WIDTH - 1, SCREEN_HIGH - 1);
		}
	}



	//---------------------------------------3.滚动条-------------------------------------------------
	//#define close_scroll_time (2500/fps_2_ms(wegui.setting.ui_fps))//静止隐藏滚动条,单位ui帧
	#define close_scroll_time (2500/16)//静止隐藏滚动条,单位ui帧

	if(wegui.menu->subMenu==0x00)
	{
		mList_par.scroll_bar_len = SCREEN_HIGH;
		//scroll_bar_pos=0;
	}
	uint16_t id_max=0;
	uint16_t scroll_bar_len_y0;
	uint32_t temp;//菜单下拉总行程


	if(mList_par.scroll_y_offset_save != mList_par.list_y_offset_cur)//界面移动激活显示滚动条
	{
		mList_par.scroll_y_offset_save = mList_par.list_y_offset_cur;

		if(mList_par.scrool_timer < (close_scroll_time+2))
		{
			mList_par.scrool_timer=2;
		}
		else
		{
			mList_par.scrool_timer=0;
		}
	}


		uint16_t width = 0;
		if(mList_par.scrool_timer <= (close_scroll_time+5))//自动隐藏滚动条
		{
			mList_par.scrool_timer+=farmes;
			if(mList_par.scrool_timer < 2)
			{
				width = 1;
			}
			else if(mList_par.scrool_timer <= (close_scroll_time))
			{
				width = 2;
			}
			else if(mList_par.scrool_timer <= (close_scroll_time+2))
			{
				width = 3;
			}
			else if(mList_par.scrool_timer <= (close_scroll_time+4))
			{
				width = 2;
			}
			else if(mList_par.scrool_timer <= (close_scroll_time+6))
			{
				width = 1;
			}
			else
			{
				width = 0;
			}
		}


		if(width>0)
		{
			p = wegui.menu->subMenu;
			if (mList_par.ext_item_count > 0) {
				id_max = mList_par.ext_item_count;
			} else {
				for(id_max=0;p!=0x00;id_max++){p=p->nextMenu;}
			}
			temp=((id_max)*mList_par.list_y_scape+mList_par.list_font_high+1);//菜单下拉总行程
			if(temp < SCREEN_HIGH)
			{
				//无需滚动条
			}
			else if(temp > SCREEN_HIGH)
			{
				temp -= SCREEN_HIGH;

				mList_par.scroll_bar_len = SCREEN_HIGH - ((id_max+1)- SCREEN_HIGH / mList_par.list_y_scape)*SCREEN_HIGH/id_max;
				if(mList_par.scroll_bar_len < 10){mList_par.scroll_bar_len = 10;}

				{
					int32_t offset = (mList_par.ext_item_count > 0)
						? mList_par.ext_offset
						: mList_par.list_y_offset_cur;
					scroll_bar_len_y0 = SCREEN_HIGH - mList_par.scroll_bar_len
						- ((uint32_t)SCREEN_HIGH - mList_par.scroll_bar_len) * (temp - offset) / temp;
				}

				lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_SCROOL_BAR);//设置滚动条颜色
				lcd_fill_box( SCREEN_WIDTH-width,
									scroll_bar_len_y0,
									SCREEN_WIDTH,
									scroll_bar_len_y0+mList_par.scroll_bar_len);
			}

		}
	/* 状态区最后绘制，避免长标题、反色光标和滚动条覆盖其中的内容。 */
	if (id_min == 0 && wegui.draw_menu_status) wegui.draw_menu_status(header_y);
}


//光标前一个
uint8_t wegui_mlist_cursor_Prev(uint8_t allow_loop)
{
	if(mList_par.cursor_id > 0)
	{
		//菜单光标减1
		mList_par.cursor_id--;
		return 1;
	}
	else
	{
		if(allow_loop && wegui.setting.menu_loop_en)
		{
			uint8_t count = Get_submenu_sum(wegui.menu);
			if(count == 0) return 0;
			mList_par.cursor_id = count;
			return 1;
		}
	}
	return 0;
}
//光标下一个
uint8_t wegui_mlist_cursor_Next(uint8_t allow_loop)
{
		//当前光标位置 < 子菜单总数量
	if(mList_par.cursor_id < Get_submenu_sum(wegui.menu))
	{
		//菜单光标加1
		mList_par.cursor_id++;
		return 1;
	}
	else
	{
		if(allow_loop && wegui.setting.menu_loop_en && mList_par.cursor_id > 0)
		{
			mList_par.cursor_id = 0;
			return 1;
		}
	}
	return 0;
}

//进入光标位置菜单
uint8_t wegui_mlist_Enter_cursor()
{
	menu_t *p;
	// 标题确认与左键走同一个返回回调。
	if (mList_par.cursor_id == 0) return wegui_mlist_Back_menu();
	//--------------光标在菜单处,进入菜单----------------
	else
	{
		uint8_t id;
		//检测是否存在子菜单
		p=wegui.menu->subMenu;
		if(p==0x00){return 0;}
		//检测是否存在光标所处的菜单
		for(id=0;(id+1)<mList_par.cursor_id;id++){p=p->nextMenu;if(p==0x00){return 0;}};

		switch(p->menuType)
		{
			case wMessage:
			case wSlider:
			{
				wegui_enter_menu(p);
			}break;
			case mList:
			{
				//HISTORY
				menu_history_t i;
				i.cursor_id = mList_par.cursor_id;
				i.posi=mList_par.list_y_offset_target;
				Push_menu_historyPar(i);
				wegui_enter_menu(p);
				if (wegui.menu->subMenu && !mList_par.cursor_id) mList_par.cursor_id = 1;
			}break;
			case mPorgram:
			{
				//HISTORY
				menu_history_t i;
				i.cursor_id = mList_par.cursor_id;
				i.posi=mList_par.list_y_offset_target;
				Push_menu_historyPar(i);
				wegui_enter_menu(p);
			}break;
			case wCheckBox:
			{
				if(p->menuPar.wCheckBox_Par.pstr!=0x00)
				{
					if(*p->menuPar.wCheckBox_Par.pstr==0x00)
					{
						*p->menuPar.wCheckBox_Par.pstr = 1;
					}
					else
					{
						*p->menuPar.wCheckBox_Par.pstr = 0;
					}
					if(p->menuPar.wCheckBox_Par.Change_Value != 0x00)
					{
						p->menuPar.wCheckBox_Par.Change_Value();
					}
				}
			}
			default:break;
		}
	}
	return 1;
}

//返回上一级菜单
uint8_t wegui_mlist_Back_menu()
{
	menu_t *p;
	menu_history_t* i;
	if (wegui.menu->menuType == mList && wegui.menu->menuPar.mList_Par.back_fun)
	{
		wegui.menu->menuPar.mList_Par.back_fun();
		return 1;
	}
	//--------------返回父菜单----------------
	//检测是否存在该父菜单
	p=wegui.menu->fatherMenu;
	if(p==0x00){mList_par.cursor_id=0;mList_par.list_y_offset_target=0;return 0;}//没有父菜单
	//进入父菜单
	wegui_enter_menu(p);
	//光标

	//HISTORY
	i = Pop_menu_historyPar();
	if(i != 0x00)
	{
		mList_par.cursor_id = i->cursor_id;//光标历史记录
		mList_par.list_y_offset_target = i->posi;//位置历史记录
	}
	else
	{
		mList_par.cursor_id = 0;
		mList_par.list_y_offset_target = 0;
	}
	return 1;
}

//获取光标位置id
uint8_t wegui_mlist_get_cursor_id(void)
{
	return mList_par.cursor_id;
}

void wegui_mlist_set_cursor_id(uint8_t id)
{
	mList_par.cursor_id = id;
}
