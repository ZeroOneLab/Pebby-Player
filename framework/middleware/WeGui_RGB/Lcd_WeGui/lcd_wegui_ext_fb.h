/**
 * @file    lcd_wegui_ext_fb.h
 * @brief   WeGui 文件浏览器扩展 —— 文件浏览、选择与可选文件字库
 *
 * @note    浏览功能由 WEGUI_FB_EN 控制，关闭时浏览接口为空实现。
 *          外置字模接口由 WEGUI_FONT_CHINESE_EN == 2 控制，可独立调用。
 */

#ifndef LCD_WEGUI_EXT_FB_H
#define LCD_WEGUI_EXT_FB_H

#include <stdint.h>

#include "lcd_wegui_driver.h"

/* ================================================================
 *  配置常量
 * ================================================================ */

#define FB_SLOT_COUNT   4U          /**< 屏幕同时显示的文件条目数 */
#define FB_MAX_DEPTH    10U         /**< 最大目录嵌套层数           */
#define FB_PATH_LEN     256U        /**< 浏览和选中回调的完整路径，含结尾零 */
#define FB_NAME_LEN     128U        /**< 章节标题和未选中行的预览，选中时使用完整文件名 */

#if WEGUI_FONT_CHINESE_EN == 2
#define FB_EXT_FONT_BITMAP_BYTES 24u /**< 12x12 点阵，纵向按 8 点对齐 */

/**
 * @brief   从配置的外置字库文件读取一个汉字或符号的点阵
 * @param   [in] unicode: U+0080 至 U+FFFF 的码点，不接受代理码点
 * @param   [out] bitmap: 调用方持有的缓冲区，成功时写入 24 字节点阵
 * @param   [in] size: 缓冲区字节数，至少 FB_EXT_FONT_BITMAP_BYTES
 * @retval  ERR_OK 读取成功，缺字槽位为占位框
 * @retval  ERR_PARAM 缓冲区无效
 * @retval  ERR_RANGE 码点超出支持范围
 * @retval  ERR_FS_CORRUPT 字库文件头不匹配或点阵槽位不完整
 * @retval  其他 ERR_* 字库不可用或读取失败，输出保持不变
 * @note    无需初始化或进入浏览器。按文件系统版本校验，无常驻句柄；仅在
 *          UI 任务的文本准备阶段调用，调用方缓存结果，绘制回调不访问文件。
 */
int fb_ext_font_get_bitmap(uint32_t unicode, uint8_t *bitmap, uint32_t size);

/**
 * @brief   同步准备两行文本的外置字形
 * @param   [in] first:  第一条 UTF-8 文本，可为 NULL
 * @param   [in] second: 第二条 UTF-8 文本，可为 NULL
 * @retval  ERR_OK 读取成功或无需外置字形（片内字库已覆盖）
 * @retval  其他 ERR_* 字库不可用或读取失败，当前文本回退片内字库
 * @note    调用约束同 fb_text_prepare_list。
 */
int fb_text_prepare(const char *first, const char *second);

/**
 * @brief   同步准备一组文本的外置字形
 * @param   [in] texts: UTF-8 文本数组，元素可为 NULL
 * @param   [in] count: 元素个数
 * @retval  ERR_OK 读取成功或无需外置字形（片内字库已覆盖）
 * @retval  其他 ERR_* 字库不可用或读取失败，当前文本回退片内字库
 * @note    仅限 UI 任务的文本准备阶段。所有页面共享缓存，超出容量的字形回退片内字库。
 */
int fb_text_prepare_list(const char *const *texts, uint8_t count);

/**
 * @brief   替换当前页面的字形需求，等待 fb_text_update 分批加载
 * @param   [in] texts: UTF-8 文本数组，可为 NULL，元素也可为 NULL
 * @param   [in] count: 文本数，按数组顺序安排字形
 * @retval  无
 * @note    仅限 UI 任务。返回后可释放数组及文本。
 */
void fb_text_schedule(const char *const *texts, uint8_t count);

/**
 * @brief   加载至多一批缺失字形
 * @param   无
 * @retval  ERR_OK 本批成功或无待加载字形
 * @retval  其他 ERR_* 文件系统或字库错误，本轮需求停止加载
 * @note    仅限 UI 任务，在绘制前调用。绘制时未命中字形回退片内字库。
 */
int fb_text_update(void);

/** 取走本次挂载的首个实际缺字错误。仅 UI 在可显示提示时调用。 */
int fb_font_take_notice(void);

/**
 * @brief   取消当前页面的字形需求，保留已缓存的点阵
 * @param   无
 * @retval  无
 */
void fb_text_clear(void);

/**
 * @brief   使用普通页面外置字模绘制 UTF-8 文本
 * @param   [in] x: 左侧坐标，可为负（滚动）
 * @param   [in] y: 上侧坐标
 * @param   [in] text: UTF-8 文本
 * @retval  无
 * @note    外置缓存未命中时逐字回退片内字库；本函数不访问文件。
 */
void fb_text_draw(int16_t x, int16_t y, const char *text);
#endif

/* ================================================================
 *  全局变量（供菜单定义 .subMenu 引用）
 * ================================================================ */

extern struct menu_t fb_slots[FB_SLOT_COUNT];  /**< 文件浏览器动态菜单槽位 */

/* ================================================================
 *  类型
 * ================================================================ */

/** @brief 文件选中回调：传入最多 FB_PATH_LEN - 1 字节的完整路径，仅在回调期间有效。 */
typedef void (*fb_callback_t)(const char *path);

/** 过滤仅作用于物理目录。判定函数在文件系统持锁期间执行，不能做 I/O。 */
typedef struct {
    uint8_t (*file)(const char *name);
    uint8_t (*directory)(const char *name, uint8_t attributes, uint8_t root);
    wegui_string_t empty;
} fb_filter_t;

/** 平铺列表的数据入口；回调仅在 UI 任务读取阶段调用，返回 ERR_*。 */
typedef struct {
    int (*count)(uint16_t *count); /**< 返回真实条目数，错误不解释为空列表 */
    int (*path)(uint16_t index, char *path, uint32_t size); /**< 1 起序号，输出完整路径 */
} fb_list_source_t;

/** 文本列表复用可见窗口，序号从 1 起，标签保留完整文本。 */
typedef struct {
    int (*label)(uint32_t index, char *text, uint32_t size);
    void (*select)(uint32_t index);
} fb_text_list_source_t;

/* ================================================================
 *  API
 * ================================================================ */

/** @brief 设置根路径（必须在 fb_begin 之前调用） */
void fb_set_path(const char *path);

/** @brief 注册文件选中回调 */
void fb_set_callback(fb_callback_t cb);

/** @brief 进入文件浏览器 */
void fb_begin(void);
void fb_begin_filtered(const fb_filter_t *filter);

/**
 * @brief   使用平铺路径列表启动浏览，共用文件浏览器的四个显示槽位
 * @param   [in] source: 调用方静态持有的数据入口
 * @retval  ERR_OK 成功；ERR_PARAM 回调缺失；其他 ERR_* 数量读取失败
 * @note    不提供目录层级；确认交给 fb_set_callback，返回键退出当前菜单。
 */
int fb_list_begin(const fb_list_source_t *source);

/** 在当前菜单显示文本列表，原先挂起的文件浏览位置可在退出后恢复。 */
int fb_text_list_begin(const fb_text_list_source_t *source, uint32_t count);
void fb_text_list_end(void);

/**
 * @brief   查询当前列表中的真实选中序号
 * @param   无
 * @return  1 起序号；0 表示标题或浏览器未激活。
 */
uint16_t fb_get_index(void);

#if WEGUI_FB_EN
uint8_t fb_draw_empty(void);
uint8_t fb_row_is_dir(uint8_t slot);
/** 文件名、光标、字形预读和横滚共用同一个起点。 */
int16_t fb_name_x(void);
void fb_draw_marker(uint8_t slot, int16_t name_x, int16_t y);
void fb_refresh_markers(void);

/**
 * @brief   推进选中文件名的滚动，并准备可见字形
 * @param   [in] ms: 距离上次调用的毫秒数
 * @retval  无
 * @note    由 WeGui 主循环在绘制前调用，仅对已激活的文件浏览器生效。
 */
void fb_tick(uint16_t ms);

/**
 * @brief   按字库配置绘制文件名，其他浏览器文案使用片内字库
 * @param   [in] x: 菜单条目左侧坐标，不小于零
 * @param   [in] y: 菜单条目上侧坐标
 * @param   [in] text: 当前浏览器槽位持有的 UTF-8 字符串
 * @retval  无
 * @note    选中的长文件名在文字区域内往返滚动；本函数不读取文件、不分配内存。
 */
void fb_draw_utf8_string(int16_t x, int16_t y, char *text);
#endif

/** @brief 退出文件浏览器 */
void fb_quit(void);

/**
 * @brief   按键处理，由浏览器独立更新目录索引与显示光标
 * @param   [in] key: 1=上，2=返回，3=下，4=确认
 * @param   [in] allow_loop: 上下移动时是否允许首尾循环，长按连发传 0
 * @retval  1 操作已执行
 * @retval  0 非当前浏览器、边界未移动或操作失败
 */
uint8_t fb_key_handler(uint8_t key, uint8_t allow_loop);

/** @brief 查询当前菜单是否为已激活的文件浏览器 */
uint8_t fb_is_active(void);

/* === 状态挂起 / 恢复 === */

/**
 * @brief   挂起文件浏览器（保存全部状态，标记非活跃）
 * @param   无
 * @retval  无
 * @note    用于临时离开浏览器后恢复现场，如进入播放界面。
 *          挂起后可通过 fb_resume 恢复，或通过 fb_begin 重新初始化。
 */
void fb_suspend(void);

/**
 * @brief   恢复挂起的文件浏览器状态
 * @param   无
 * @retval  无
 * @note    在挂起时的菜单实例内调用。目录缓存失效时重读目录，
 *          平铺列表始终刷新，条目减少时修正光标和窗口位置。
 */
void fb_resume(void);

/**
 * @brief   在文件浏览器中定位到指定目录下的文件
 * @param   [in] dir: 目标目录路径，平铺列表可传 NULL
 * @param   [in] file_idx: 从 1 起的文件或列表序号
 * @retval  无
 * @note    刷新可见窗口。切换目录时重新统计条目并清除目录历史。
 */
void fb_set_cursor(const char *dir, uint16_t file_idx);

/**
 * @brief   在当前文件浏览器的有效可见窗口内定位文件
 * @param   [in] dir: 与当前路径比较的完整目录路径
 * @param   [in] name: 非空文件名
 * @retval  1 已定位到同名文件
 * @retval  0 未命中、浏览器未激活或缓存已失效
 * @note    仅检查已经加载的窗口，不遍历目录。
 */
uint8_t fb_select_visible_file(const char *dir, const char *name);

/**
 * @brief   在已激活的目录浏览器中打开文件所在目录并选中该文件
 * @param   [in] root: 浏览根路径，不带结尾斜杠
 * @param   [in] path: 根路径下的完整文件路径，使用 '/' 分隔
 * @retval  ERR_OK 已选中文件；ERR_NOT_FOUND 目录可读但文件已不存在
 * @retval  其他 ERR_* 无法打开目标目录，保留当前位置
 * @note    跨目录定位后，左键仍逐级返回到根目录。
 */
int fb_reveal_file(const char *root, const char *path);

#endif /* LCD_WEGUI_EXT_FB_H */
