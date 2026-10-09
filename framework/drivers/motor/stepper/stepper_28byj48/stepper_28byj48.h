/**
 * @file    stepper_28byj48.h
 * @brief   28BYJ-48 步进电机驱动（4 相 5 线，ULN2003 驱动板）
 *
 * 硬件：28BYJ-48 为单极 4 相步进电机，5 根线（1 电源 + 4 相线 IN1~IN4），
 *       需配 ULN2003 驱动板；MCU 仅需 4 个 GPIO 输出。
 *       内置减速比 1:64，输出轴步距角 = 5.625° / 64 = 0.0879°，
 *       输出轴每圈 = 4096 步（双拍/单拍）或 8192 步（半步）。
 *
 * 驱动模式：
 *   - WAVE 单拍：每次仅通一相，扭矩小、最省电；
 *   - FULL 双拍：每次通两相，扭矩大，默认推荐；
 *   - HALF 半步：单/双相交替，分辨率翻倍、更平滑，速度减半。
 *
 * 设计原则：
 *   - 步进节奏由内部软件定时器（os_svc_timer）驱动，step() 为异步接口；
 *   - 完成/停止后可按配置断电（release_on_stop=1），避免线圈持续发热；
 *   - 位置为开环计数，回零/限位逻辑由应用层组合实现。
 *
 * 使用示例：
 *   1) 定义 stepper_28byj48_t motor，准备 stepper_28byj48_pin_t[4] 引脚数组
 *      （gpio_idx 序号，顺序对应 ULN2003 板 IN1~IN4）；
 *   2) 显式给出 stepper_28byj48_config_t 配置（驱动模式/方向/步速/断电策略），
 *      调用 stepper_28byj48_create(&motor, "curtain", pins, &cfg) 完成创建并登记；
 *   3) stepper_dev_enable(&motor.base) 使能后，stepper_dev_angle(&motor.base, 180.0f)
 *      异步转到 180°，用 stepper_dev_is_running 查询是否转完。
 */

#ifndef STEPPER_28BYJ48_H
#define STEPPER_28BYJ48_H

#include "stepper_dev.h"

/* ================================================================
 *  驱动模式
 * ================================================================ */

#define STEPPER_28BYJ48_MODE_WAVE   0  /**< 单拍：4 拍/循环，扭矩小，最省电  */
#define STEPPER_28BYJ48_MODE_FULL   1  /**< 双拍：4 拍/循环，扭矩大（默认）  */
#define STEPPER_28BYJ48_MODE_HALF   2  /**< 半步：8 拍/循环，更平滑，分辨率×2 */

/* ================================================================
 *  可调参数
 * ================================================================ */

#define STEPPER_28BYJ48_PHASE_CNT   4        /**< 相线数量                  */
#define STEPPER_28BYJ48_STEPS_FULL  4096u    /**< 双拍/单拍 输出轴每圈步数  */
#define STEPPER_28BYJ48_STEPS_HALF  8192u    /**< 半步 输出轴每圈步数       */

typedef struct {
    uint8_t  drive_mode;        /**< 驱动模式：STEPPER_28BYJ48_MODE_xxx   */
    uint8_t  default_dir;       /**< 默认方向（接线修正）：0=反向 1=正向  */
    uint16_t step_delay_ms;     /**< 每步间隔（ms），决定转速，慢速建议≥10 */
    uint8_t  release_on_stop;   /**< 停止后断电：1=断电省电(防发热) 0=保持 */
} stepper_28byj48_config_t;

/** @brief 单相 GPIO 定义（gpio_idx，create 的 pins 数组元素类型） */
typedef struct {
    uint8_t gpio_idx; /**< GPIO 逻辑序号（bsp_gpio s_ch[]） */
} stepper_28byj48_pin_t;

typedef struct {
    stepper_t      base;        /**< 基类（必须放在首位）                */
    uint8_t        gpio_idx[STEPPER_28BYJ48_PHASE_CNT]; /**< 4 相 GPIO 逻辑序号 */
    const uint8_t *seq;         /**< 步序表（当前模式）                  */
    uint8_t        seq_len;     /**< 步序表长度（4 或 8）                */
    uint8_t        seq_idx;     /**< 当前相序索引                        */
    uint8_t        logical_dir; /**< 逻辑方向（steps 符号）：1=正向 0=反向 */
    uint8_t        phys_dir;    /**< 物理方向（经 default_dir 修正）：1=正 0=反 */
    int32_t        steps_left;  /**< 剩余步数                            */
    uint8_t        default_dir; /**< 默认方向（接线修正）                */
    uint16_t       step_delay_ms;   /**< 每步间隔（ms）                  */
    uint8_t        release_on_stop; /**< 停止后是否断电                  */
    void          *timer;       /**< 步进节奏软件定时器句柄（os_timer_handle_t） */
} stepper_28byj48_t;

/**
 * @brief   创建 28BYJ-48 步进电机实例（内部初始化 GPIO + 登记到 stepper registry）
 * @param   [out] dev:  实例指针
 * @param   [in]  name: 设备名称（供 stepper_dev_registry_find 查找）
 * @param   [in]  pins: 4 相控制线 GPIO 数组（长度 STEPPER_28BYJ48_PHASE_CNT，
 *                  对应 ULN2003 板 IN1~IN4 输入，数组下标顺序即相序位顺序）
 * @param   [in]  cfg:  配置（必传，须显式说明各字段；NULL 返回 ERR_PARAM）
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数无效
 * @retval  ERR_NO_MEM 定时器创建失败
 * @retval  ERR_FULL   注册表已满
 */
int stepper_28byj48_create(stepper_28byj48_t *dev, const char *name,
                           const stepper_28byj48_pin_t pins[STEPPER_28BYJ48_PHASE_CNT],
                           const stepper_28byj48_config_t *cfg);

#endif /* STEPPER_28BYJ48_H */
