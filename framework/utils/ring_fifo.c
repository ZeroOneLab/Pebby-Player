/**
 * @file    ring_fifo.c
 * @brief   变长记录字节环形缓冲实现
 */

#include "ring_fifo.h"

#include <string.h>

#include "error_code.h"

/* ================================================================
 *  内部常量
 * ================================================================ */

#define RING_FIFO_SKIP        0xFFFFFFFFu            /**< 尾部跳过标记（数据长度取不到此值）*/
#define RING_FIFO_PEND_NONE   0xFFFFFFFFu            /**< pend 空闲标志                    */
#define RING_FIFO_MAX_DATA    (RING_FIFO_SKIP - 1u)  /**< 单条数据长度上限                 */
#define RING_FIFO_ALIGN       4u                     /**< 记录长度对齐字节数               */

/* ================================================================
 *  内部函数
 * ================================================================ */

/** @brief 单条 len 字节记录占用的池字节数（长度前缀 + 数据 + 对齐填充） */
static uint32_t _record_bytes(uint32_t len)
{
    return (RING_FIFO_PREFIX_BYTES + len + (RING_FIFO_ALIGN - 1u))
           & ~(RING_FIFO_ALIGN - 1u);
}

/** @brief 位置推进 need 字节并按池容量回绕
 *  @note  调用方保证 pos + need <= bytes，故最多回绕到 0 */
static uint32_t _advance(uint32_t pos, uint32_t need, uint32_t bytes)
{
    pos += need;
    if (pos >= bytes)
        pos = 0u;
    return pos;
}

/** @brief 消费读位置处的尾部跳过标记
 *  @retval 被跳过的字节数（0 = 该处不是跳过标记） */
static uint32_t _consume_pad(ring_fifo_t *f)
{
    uint32_t hdr;
    uint32_t pad;

    if (f->used < RING_FIFO_PREFIX_BYTES)
        return 0u;

    memcpy(&hdr, f->pool + f->tail, RING_FIFO_PREFIX_BYTES);
    if (hdr != RING_FIFO_SKIP)
        return 0u;

    /* 跳过标记只写在池尾，长度即到池尾的距离 */
    pad = f->bytes - f->tail;
    f->tail = 0u;
    f->used -= pad;
    return pad;
}

/** @brief 定位读位置处的有效记录头部
 *  @param [out] len: 记录数据长度
 *  @retval ERR_OK    成功
 *  @retval ERR_EMPTY 无记录可读（或池内容异常） */
static int _queue_front(ring_fifo_t *f, uint32_t *len)
{
    uint32_t hdr;

    (void)_consume_pad(f);
    if (f->used < RING_FIFO_PREFIX_BYTES)
        return ERR_EMPTY;

    memcpy(&hdr, f->pool + f->tail, RING_FIFO_PREFIX_BYTES);
    if (hdr == RING_FIFO_SKIP || _record_bytes(hdr) > f->bytes)
        return ERR_EMPTY;               /* 池内容异常：不返回无意义数据 */

    *len = hdr;
    return ERR_OK;
}

/* ================================================================
 *  API
 * ================================================================ */

/* 初始化：绑定数据池并清零状态 */
int ring_fifo_init(ring_fifo_t *f, uint8_t *pool, uint32_t bytes)
{
    if (f == NULL || pool == NULL)
        return ERR_PARAM;
    if (bytes < RING_FIFO_MIN_BYTES || (bytes % RING_FIFO_ALIGN) != 0u)
        return ERR_PARAM;
    if (((uintptr_t)pool & (RING_FIFO_ALIGN - 1u)) != 0u)
        return ERR_PARAM;

    f->pool  = pool;
    f->bytes = bytes;
    f->head  = 0u;
    f->tail  = 0u;
    f->used  = 0u;
    f->pend  = RING_FIFO_PEND_NONE;
    return ERR_OK;
}

/* 查询一条记录实际占用的池字节数 */
uint32_t ring_fifo_record_bytes(uint32_t len)
{
    return _record_bytes(len);
}

/* 申请写空间（生产者第一步） */
void *ring_fifo_acquire(ring_fifo_t *f, uint32_t len)
{
    uint32_t need, free, off, pad, hdr;

    if (f == NULL || f->pool == NULL)
        return NULL;
    if (f->pend != RING_FIFO_PEND_NONE || len > RING_FIFO_MAX_DATA)
        return NULL;

    need = _record_bytes(len);
    if (need > f->bytes)
        return NULL;                    /* 单条就超过整池 */
    free = f->bytes - f->used;
    if (free < need)
        return NULL;                    /* 空间不足 */

    /* 空池归零，使整池连续可用（否则尾部填充会计入占用） */
    if (f->used == 0u)
        f->head = f->tail = 0u;

    off = f->head;
    if (off + need > f->bytes) {
        /* 尾部放不下：写入跳过标记，改从池首写 */
        pad = f->bytes - off;
        if (free < pad + need)
            return NULL;
        hdr = RING_FIFO_SKIP;
        memcpy(f->pool + off, &hdr, RING_FIFO_PREFIX_BYTES);
        f->used += pad;
        off = 0u;
    }

    f->head = off;                      /* commit 从该位置继续推进 */
    f->pend = len;
    return f->pool + off + RING_FIFO_PREFIX_BYTES;
}

/* 提交申请（生产者第二步：写长度前缀 + 推进写位置） */
void ring_fifo_commit(ring_fifo_t *f)
{
    uint32_t need, hdr;

    if (f == NULL || f->pool == NULL || f->pend == RING_FIFO_PEND_NONE)
        return;

    need = _record_bytes(f->pend);
    hdr  = f->pend;
    memcpy(f->pool + f->head, &hdr, RING_FIFO_PREFIX_BYTES);

    f->head = _advance(f->head, need, f->bytes);
    f->used += need;
    f->pend  = RING_FIFO_PEND_NONE;
}

/* 取队首记录地址（消费者第一步，零拷贝） */
void *ring_fifo_peek(ring_fifo_t *f, uint32_t *len)
{
    uint32_t n;

    if (f == NULL || f->pool == NULL)
        return NULL;
    if (_queue_front(f, &n) != ERR_OK)
        return NULL;

    if (len != NULL)
        *len = n;
    return f->pool + f->tail + RING_FIFO_PREFIX_BYTES;
}

/* 释放队首记录（消费者第二步） */
void ring_fifo_release(ring_fifo_t *f)
{
    uint32_t len, need;

    if (f == NULL || f->pool == NULL)
        return;
    if (_queue_front(f, &len) != ERR_OK)
        return;

    need = _record_bytes(len);
    f->tail = _advance(f->tail, need, f->bytes);
    f->used -= need;
}

/* 清空缓冲 */
void ring_fifo_reset(ring_fifo_t *f)
{
    if (f == NULL || f->pool == NULL)
        return;

    f->head = 0u;
    f->tail = 0u;
    f->used = 0u;
    f->pend = RING_FIFO_PEND_NONE;
}

/* 查询已用字节数 */
uint32_t ring_fifo_used(const ring_fifo_t *f)
{
    return (f != NULL) ? f->used : 0u;
}

/* 查询剩余空闲字节数 */
uint32_t ring_fifo_space(const ring_fifo_t *f)
{
    return (f != NULL) ? (f->bytes - f->used) : 0u;
}
