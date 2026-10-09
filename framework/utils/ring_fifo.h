/**
 * @file    ring_fifo.h
 * @brief   变长记录字节环形缓冲 —— 按字节预算存放整条记录，消费端零拷贝
 *
 * 设计模式：
 *   - 池 = 一段定长字节区，记录按"长度前缀 + 数据"紧凑排布，一条占多少算多少，
 *     无需为最大消息预留空间
 *   - 读写位置用 [0, bytes) 内的偏移 + 独立已用字节计数，回避环形缓冲
 *     "读写位置相等时分不清空/满"的经典歧义
 *   - 记录不跨边界：尾部放不下时写入一条跳过标记，下一条从池首开始。
 *     代价是每次回绕浪费不足一条记录的空间，换来的是 peek 返回的地址
 *     物理连续 —— 消费端可把该地址直接交给零拷贝发送接口
 *   - 记录长度按 4 字节对齐，故记录数据地址始终 4 字节对齐
 *   - 池为空时读写位置自动归零，因此“单条记录 ≤ 池容量”就一定能写入一次
 *   - 零依赖、无动态分配、不做并发保护（互斥由调用方负责）
 *
 * 生产/消费模型：
 *   - 生产者两步：acquire 取写空间 → 直接写入 → commit
 *   - 消费者两步：peek 取读地址（不推进）→ 取用 → release
 *   - acquire 成功后必须 commit（本模块不提供撤销），否则池状态不再自洽
 *
 * 使用示例：
 *   static uint8_t     pool[2048];
 *   static ring_fifo_t fifo;
 *   ring_fifo_init(&fifo, pool, sizeof(pool));
 *
 *   uint8_t *w = ring_fifo_acquire(&fifo, len);          // 生产者
 *   if (w != NULL) { memcpy(w, src, len); ring_fifo_commit(&fifo); }
 *
 *   uint32_t n;
 *   void *r = ring_fifo_peek(&fifo, &n);                 // 消费者
 *   if (r != NULL) { send(r, n); ring_fifo_release(&fifo); }
 */

#ifndef RING_FIFO_H
#define RING_FIFO_H

#include <stdint.h>
#include <stddef.h>

/* ================================================================
 *  常量
 * ================================================================ */

#define RING_FIFO_PREFIX_BYTES   4u   /**< 单条记录的长度前缀字节数          */
#define RING_FIFO_MIN_BYTES      8u   /**< 池容量下限（够放一条空记录 + 跳过标记）*/

/* ================================================================
 *  类型
 * ================================================================ */

/** @brief 缓冲上下文（由本模块维护，调用方按需静态分配即可） */
typedef struct {
    uint8_t *pool;    /**< 数据池（调用方提供，须 4 字节对齐）  */
    uint32_t bytes;   /**< 池字节数（须为 4 的倍数）           */
    uint32_t head;    /**< 写位置 [0, bytes)                  */
    uint32_t tail;    /**< 读位置 [0, bytes)                  */
    uint32_t used;    /**< 已用字节（含前缀与对齐填充）         */
    uint32_t pend;    /**< 已申请未提交的数据长度（内部占位）    */
} ring_fifo_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   初始化：绑定数据池并清零状态
 * @param   [out] f:     上下文
 * @param   [in]  pool:  数据池（须 4 字节对齐）
 * @param   [in]  bytes: 池字节数（须为 4 的倍数且不小于 RING_FIFO_MIN_BYTES）
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数无效
 */
int ring_fifo_init(ring_fifo_t *f, uint8_t *pool, uint32_t bytes);

/**
 * @brief   查询一条 len 字节记录实际占用的池字节数
 * @param   [in] len: 记录数据长度
 * @retval  占用字节数（含长度前缀与对齐填充）
 * @note    用于判断"这条记录是否塞得进当前池"，避免与"空间不足"混为一谈
 */
uint32_t ring_fifo_record_bytes(uint32_t len);

/**
 * @brief   申请一条 len 字节记录的写空间（生产者第一步）
 * @param   [in]  f:   上下文
 * @param   [in]  len: 记录数据长度（可为 0）
 * @retval  非 NULL  可写起始地址（4 字节对齐，可直接写入 len 字节）
 * @retval  NULL     空间不足、单条超池容量，或上一次 acquire 尚未 commit
 * @note    成功后必须调用 ring_fifo_commit()，否则池状态不再自洽
 */
void *ring_fifo_acquire(ring_fifo_t *f, uint32_t len);

/**
 * @brief   提交上一条申请（生产者第二步）
 * @param   [in] f: 上下文
 * @note    无待提交记录时为空操作
 */
void ring_fifo_commit(ring_fifo_t *f);

/**
 * @brief   取队首记录地址（消费者第一步，不推进读位置）
 * @param   [in]  f:   上下文
 * @param   [out] len: 记录数据长度（可 NULL）
 * @retval  非 NULL  池内连续地址，长度 *len
 * @retval  NULL     无记录可读
 * @note    地址在 ring_fifo_release() 前保持有效；取用完毕必须 release
 */
void *ring_fifo_peek(ring_fifo_t *f, uint32_t *len);

/**
 * @brief   释放队首记录（消费者第二步，推进读位置）
 * @param   [in] f: 上下文
 * @note    无记录可读时为空操作
 */
void ring_fifo_release(ring_fifo_t *f);

/**
 * @brief   清空缓冲（丢弃全部未读记录）
 * @param   [in] f: 上下文
 */
void ring_fifo_reset(ring_fifo_t *f);

/**
 * @brief   查询已用字节数
 * @param   [in] f: 上下文
 * @retval  已用字节数（含长度前缀与对齐填充）
 */
uint32_t ring_fifo_used(const ring_fifo_t *f);

/**
 * @brief   查询剩余空闲字节数
 * @param   [in] f: 上下文
 * @retval  空闲字节数
 * @note    尾部填充会额外吃掉不足一条记录的连续空间，故本值足够时
 *           acquire 仍可能因"当前写位置贴尾"而失败
 */
uint32_t ring_fifo_space(const ring_fifo_t *f);

#endif /* RING_FIFO_H */
