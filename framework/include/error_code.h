/**
 * @file    error_code.h
 * @brief   统一错误码体系——全项目通用
 *
 * 设计参考 Linux errno 与 Zephyr RTOS 负数错误码体系：
 *   - 0 表示成功
 *   - 负值表示错误，按职责分类段管理
 *   - 错误码定义覆盖嵌入式全场景，不依赖于当前使用量
 *
 * 使用示例：
 *   #include "error_code.h"
 *   err_code_t ret = some_func();
 *   if (ret != ERR_OK) {
 *       LOG_E("failed: %s (%d)", err_code_name(ret), ret);
 *   }
 *
 * 扩展原则：
 *   - 复用已有枚举值，不定义语义重复的新值
 *   - 新增模块特有错误码追加到对应分类段末尾
 *   - 各模块禁止自行 #define 错误码，全部收敛于此文件
 */

#ifndef ERROR_CODE_H
#define ERROR_CODE_H

/* ====================================================================
 *  类型定义
 * ==================================================================== */

typedef int err_code_t;

/* ====================================================================
 *  成功
 * ==================================================================== */

#define ERR_OK   0   /**< 操作成功 */

/* ====================================================================
 *  通用错误  -1 ~ -19
 *
 *  参考 Linux errno base：
 *    -1  EPERM    操作不允许
 *    -2  ENOENT   无此文件/目录
 *    -4  EINTR    系统调用被中断
 *    -5  EIO      I/O 错误
 *    -11 EAGAIN   资源暂时不可用，请重试
 *    -12 ENOMEM   内存不足
 *    -13 EACCES   权限不足
 *    -14 EFAULT   地址错误
 *    -16 EBUSY    设备/资源忙
 *    -17 EEXIST   文件已存在
 *    -19 ENODEV   无此设备
 *    -22 EINVAL   参数非法
 *    -27 EFBIG    文件过大
 *    -28 ENOSPC   设备无剩余空间
 *    -34 ERANGE   数值超出范围
 *    -38 ENOSYS   功能未实现
 *    -110 ETIMEDOUT 连接超时
 *    -122 EDQUOT  超出配额
 * ==================================================================== */

#define ERR_FAIL        (-1)   /**< 通用/未分类失败 */
#define ERR_TIMEOUT     (-2)   /**< 操作超时 */
#define ERR_BUSY        (-3)   /**< 资源忙/互斥锁冲突 */
#define ERR_NO_MEM      (-4)   /**< 内存不足/资源分配失败 */
#define ERR_PARAM       (-5)   /**< 参数非法（NULL 指针、越界等） */
#define ERR_NOT_READY   (-6)   /**< 模块未初始化/资源未就绪 */
#define ERR_NOT_FOUND   (-7)   /**< 目标不存在 */
#define ERR_FULL        (-8)   /**< 容量已满（队列/缓冲区/列表） */
#define ERR_EMPTY       (-9)   /**< 容器为空（队列/缓冲区） */
#define ERR_EXIST       (-10)  /**< 资源已存在（重复创建/订阅） */
#define ERR_NOT_SUPPORT (-11)  /**< 操作不支持/功能未实现 */
#define ERR_PERM        (-12)  /**< 权限不足/访问被拒绝 */
#define ERR_RANGE       (-13)  /**< 数值/索引超出有效范围 */
#define ERR_NODEV       (-14)  /**< 设备不存在/未注册 */
#define ERR_FAULT       (-15)  /**< 地址错误/硬件异常 */

/* ====================================================================
 *  I/O 与通信错误  -20 ~ -29
 * ==================================================================== */

#define ERR_IO          (-20)  /**< 通用 I/O 错误 */
#define ERR_CRC         (-21)  /**< CRC/校验和错误 */
#define ERR_ACK         (-22)  /**< ACK/NACK 应答错误 */
#define ERR_FRAME       (-23)  /**< 帧/协议格式错误 */
#define ERR_OVERFLOW    (-24)  /**< 上溢（数据超出上限） */
#define ERR_UNDERFLOW   (-25)  /**< 下溢（数据低于下限） */
#define ERR_NO_DEVICE   (-26)  /**< 设备无应答（I2C NACK 等） */
#define ERR_HW          (-27)  /**< 硬件错误（AT 无响应、外设异常等） */

/* ====================================================================
 *  并发与同步错误  -30 ~ -39
 * ==================================================================== */

#define ERR_AGAIN       (-30)  /**< 暂时不可用，请重试 */
#define ERR_WOULD_BLOCK (-31)  /**< 操作会阻塞（非阻塞模式下） */
#define ERR_INTR        (-32)  /**< 操作被中断 */
#define ERR_DEADLK      (-33)  /**< 检测到死锁 */
#define ERR_LOCKED      (-34)  /**< 资源已被锁定 */
#define ERR_WRONG_CONTEXT (-35) /**< 从错误的上下文调用（API 误用，非运行时故障） */

/* ====================================================================
 *  文件系统与存储  -40 ~ -49（预留）
 * ==================================================================== */

#define ERR_FS_FULL     (-40)  /**< 存储空间已满 */
#define ERR_FS_CORRUPT  (-41)  /**< 文件系统损坏 */
#define ERR_FS_NOENT    (-42)  /**< 文件/目录不存在 */
#define ERR_FS_NAMETOOLONG (-43) /**< 文件名过长 */

/* ====================================================================
 *  网络与协议  -50 ~ -59（预留）
 * ==================================================================== */

#define ERR_NET_DOWN    (-50)  /**< 网络不可用 */
#define ERR_NET_UNREACH (-51)  /**< 网络不可达 */
#define ERR_NET_RESET   (-52)  /**< 连接被重置 */
#define ERR_NET_ABORT   (-53)  /**< 连接被中止 */
#define ERR_NET_AUTH    (-54)  /**< 网络认证失败（WiFi 密码/SIM PIN 错误） */

/* ====================================================================
 *  应用自定义  -100 ~（预留扩展）
 * ==================================================================== */

/* ====================================================================
 *  辅助函数：err_code → 可读字符串
 * ==================================================================== */

/**
 * @brief   错误码转可读字符串（调试/日志用）
 * @param   [in] code: 错误码
 * @retval  静态只读字符串；未定义编码返回 "UNKNOWN"
 */
static inline const char *err_code_name(err_code_t code)
{
    switch (code) {
    case ERR_OK:             return "OK";
    case ERR_FAIL:           return "FAIL";
    case ERR_TIMEOUT:        return "TIMEOUT";
    case ERR_BUSY:           return "BUSY";
    case ERR_NO_MEM:         return "NO_MEM";
    case ERR_PARAM:          return "PARAM";
    case ERR_NOT_READY:      return "NOT_READY";
    case ERR_NOT_FOUND:      return "NOT_FOUND";
    case ERR_FULL:           return "FULL";
    case ERR_EMPTY:          return "EMPTY";
    case ERR_EXIST:          return "EXIST";
    case ERR_NOT_SUPPORT:    return "NOT_SUPPORT";
    case ERR_PERM:           return "PERM";
    case ERR_RANGE:          return "RANGE";
    case ERR_NODEV:          return "NODEV";
    case ERR_FAULT:          return "FAULT";
    case ERR_HW:             return "HW";
    case ERR_IO:             return "IO";
    case ERR_CRC:            return "CRC";
    case ERR_ACK:            return "ACK";
    case ERR_FRAME:          return "FRAME";
    case ERR_OVERFLOW:       return "OVERFLOW";
    case ERR_UNDERFLOW:      return "UNDERFLOW";
    case ERR_NO_DEVICE:      return "NO_DEVICE";
    case ERR_AGAIN:          return "AGAIN";
    case ERR_WOULD_BLOCK:    return "WOULD_BLOCK";
    case ERR_INTR:           return "INTR";
    case ERR_DEADLK:         return "DEADLK";
    case ERR_LOCKED:         return "LOCKED";
    case ERR_WRONG_CONTEXT:  return "WRONG_CONTEXT";
    case ERR_FS_FULL:        return "FS_FULL";
    case ERR_FS_CORRUPT:     return "FS_CORRUPT";
    case ERR_FS_NOENT:       return "FS_NOENT";
    case ERR_FS_NAMETOOLONG: return "FS_NAMETOOLONG";
    case ERR_NET_DOWN:       return "NET_DOWN";
    case ERR_NET_UNREACH:    return "NET_UNREACH";
    case ERR_NET_RESET:      return "NET_RESET";
    case ERR_NET_ABORT:      return "NET_ABORT";
    case ERR_NET_AUTH:       return "NET_AUTH";
    default:                 return "UNKNOWN";
    }
}

#endif /* ERROR_CODE_H */
