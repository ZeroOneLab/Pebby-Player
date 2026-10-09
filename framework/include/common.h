/**
 * @file    common.h
 * @brief   项目通用宏定义（语言级基础设施，纯头文件，跨所有层引用）
 *
 * 本文件仅包含零成本、编译期的通用宏，不包含任何类型定义或函数声明。
 * 禁止向此文件添加业务逻辑、外设相关定义、第三方库依赖。
 */

#ifndef COMMON_H
#define COMMON_H

/* ====================================================================
 *  结构体操作宏
 * ==================================================================== */

/**
 * @brief   通过成员指针反推父结构体指针
 * @param   [in] ptr:    成员指针
 * @param   [in] type:   父结构体类型名
 * @param   [in] member: 成员在父结构体中的字段名
 * @retval  父结构体指针
 */
#define container_of(ptr, type, member) \
    ((type *)((unsigned long)(ptr) - (unsigned long)(&((type *)0)->member)))

/**
 * @brief   获取结构体成员的偏移量（字节）
 * @param   [in] type:   结构体类型名
 * @param   [in] member: 成员字段名
 * @retval  偏移量（size_t）
 */
#define offset_of(type, member) ((unsigned long)(&((type *)0)->member))

/* ====================================================================
 *  数组与位操作宏
 * ==================================================================== */

/**
 * @brief   获取静态数组的元素个数
 * @param   [in] arr: 静态数组名（指针无效）
 * @retval  数组元素个数
 */
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))

/**
 * @brief   生成指定位的掩码
 * @param   [in] n: 位序号（0 ~ 31）
 * @retval  位掩码
 */
#define BIT(n) (1UL << (n))

/* ====================================================================
 *  数值运算宏
 * ==================================================================== */

/**
 * @brief   取两数中较小值
 * @param   [in] a: 值 a
 * @param   [in] b: 值 b
 * @retval  较小值
 */
#define MIN(a, b) ((a) < (b) ? (a) : (b))

/**
 * @brief   取两数中较大值
 * @param   [in] a: 值 a
 * @param   [in] b: 值 b
 * @retval  较大值
 */
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/**
 * @brief   数值向上对齐
 * @param   [in] x:      待对齐值
 * @param   [in] align:  对齐粒度（必须为 2 的幂）
 * @retval  对齐后的值
 */
#define ALIGN_UP(x, align)   (((x) + ((align) - 1)) & ~((align) - 1))

/**
 * @brief   数值向下对齐
 * @param   [in] x:      待对齐值
 * @param   [in] align:  对齐粒度（必须为 2 的幂）
 * @retval  对齐后的值
 */
#define ALIGN_DOWN(x, align) ((x) & ~((align) - 1))

/* ====================================================================
 *  编译辅助宏
 * ==================================================================== */

/**
 * @brief   标记未使用的变量，消除编译器警告
 * @param   [in] x: 变量名
 * @retval  无
 */
#ifndef UNUSED
    #define UNUSED(x) ((void)(x))
#endif

/**
 * @brief   空指针常量
 * @param   无
 * @retval  空指针
 */
#ifndef NULL
    #define NULL ((void *)0)
#endif

#endif /* COMMON_H */
