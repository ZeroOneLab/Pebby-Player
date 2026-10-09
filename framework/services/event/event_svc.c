#include "event_svc.h"

#define LOG_TAG "event_svc"
#include "log_svc.h"

#include <stddef.h>
#include <string.h>

#include "common.h"
#include "os_svc.h"
#include "error_code.h"

/* ================================================================
 *  内部常量
 * ================================================================ */

#define EVENT_MAX_SUBSCRIBERS     8    /**< 最大订阅者总数           */
#define EVENT_QUEUE_SIZE          8    /**< 事件队列深度             */
#define EVENT_DATA_MAX_SIZE       32   /**< 事件数据最大字节数       */
#define EVENT_TASK_STACK_WORDS    128  /**< 事件分发任务栈大小（字） */

/* === 订阅者节点 === */
typedef struct {
    event_type_t     type;      /**< 订阅的事件类型 */
    event_callback_t callback;  /**< 回调函数指针 */
    void            *user_data; /**< 用户透传数据 */
    uint8_t          active;    /**< 激活标记: 0=空闲, 1=占用 */
} event_subscriber_t;

/* === 事件消息（队列元素） === */
typedef struct {
    event_type_t  type;          /**< 事件类型 */
    uint8_t       data[EVENT_DATA_MAX_SIZE]; /**< 事件数据（值拷贝） */
    uint32_t      size;          /**< 有效数据长度（字节） */
} event_msg_t;

#define EVENT_TASK_NAME "event_svc"

static event_subscriber_t s_subscribers[EVENT_MAX_SUBSCRIBERS];
static os_mutex_handle_t  s_mutex;
static os_queue_handle_t  s_queue;
static uint8_t            s_initialized;

/* ====================================================================
 *  事件分发任务
 * ==================================================================== */

static void event_task(void *arg)
{
    UNUSED(arg);

    event_msg_t msg;

    while (1) {
        if (os_svc_queue_recv(s_queue, &msg, OS_WAIT_FOREVER) != 0) continue;

        /* 持锁复制匹配的订阅者到本地数组，避免回调中持锁 */
        event_callback_t callbacks[EVENT_MAX_SUBSCRIBERS];
        void            *user_datas[EVENT_MAX_SUBSCRIBERS];
        uint8_t          count = 0;

        if (os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER) == 0) {
            for (int i = 0; i < EVENT_MAX_SUBSCRIBERS; i++) {
                if (s_subscribers[i].active && s_subscribers[i].type == msg.type) {
                    callbacks[count]  = s_subscribers[i].callback;
                    user_datas[count] = s_subscribers[i].user_data;
                    count++;
                }
            }
            os_svc_mutex_unlock(s_mutex);
        }

        for (uint8_t i = 0; i < count; i++) {
            callbacks[i](msg.type, msg.data, msg.size, user_datas[i]);
        }
    }
}

/* ====================================================================
 *  生命周期
 * ==================================================================== */

int event_svc_init(void)
{
    if (s_initialized) return 0;

    s_mutex = os_svc_mutex_create();
    if (!s_mutex) {
        LOG_E("mutex create failed");
        return ERR_NO_MEM;
    }

    s_queue = os_svc_queue_create(EVENT_QUEUE_SIZE, sizeof(event_msg_t));
    if (!s_queue) {
        LOG_E("queue create failed");
        return ERR_NO_MEM;
    }

    os_task_handle_t task = os_svc_task_create(EVENT_TASK_NAME,
                                           event_task,
                                           (void *)0,
                                           EVENT_TASK_STACK_WORDS,
                                           OS_PRIO_HIGH);
    if (!task) {
        LOG_E("task create failed");
        return ERR_NO_MEM;
    }

    for (int i = 0; i < EVENT_MAX_SUBSCRIBERS; i++) {
        s_subscribers[i].active = 0;
    }

    s_initialized = 1;
    LOG_I("initialized, subscribers: %d, queue: %d, data: %d bytes",
          EVENT_MAX_SUBSCRIBERS, EVENT_QUEUE_SIZE, EVENT_DATA_MAX_SIZE);
    return ERR_OK;
}

/* ====================================================================
 *  订阅管理
 * ==================================================================== */

int event_svc_subscribe(event_type_t type, event_callback_t callback, void *user_data)
{
    LOG_ASSERT(callback);

    if (!s_initialized) return ERR_NOT_READY;

    if (os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER) != 0) return ERR_BUSY;

    /* 检查重复订阅 */
    for (int i = 0; i < EVENT_MAX_SUBSCRIBERS; i++) {
        if (s_subscribers[i].active &&
            s_subscribers[i].type == type &&
            s_subscribers[i].callback == callback) {
            os_svc_mutex_unlock(s_mutex);
            LOG_W("duplicate subscribe, type: %d", type);
            return ERR_EXIST;
        }
    }

    /* 查找空闲槽位 */
    for (int i = 0; i < EVENT_MAX_SUBSCRIBERS; i++) {
        if (!s_subscribers[i].active) {
            s_subscribers[i].type      = type;
            s_subscribers[i].callback  = callback;
            s_subscribers[i].user_data = user_data;
            s_subscribers[i].active    = 1;
            os_svc_mutex_unlock(s_mutex);
            return ERR_OK;
        }
    }

    os_svc_mutex_unlock(s_mutex);
    LOG_E("subscriber list full, type: %d", type);
    return ERR_FULL;
}

int event_svc_unsubscribe(event_type_t type, event_callback_t callback)
{
    LOG_ASSERT(callback);

    if (!s_initialized) return ERR_NOT_READY;

    if (os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER) != 0) return ERR_BUSY;

    for (int i = 0; i < EVENT_MAX_SUBSCRIBERS; i++) {
        if (s_subscribers[i].active &&
            s_subscribers[i].type == type &&
            s_subscribers[i].callback == callback) {
            s_subscribers[i].active = 0;
            os_svc_mutex_unlock(s_mutex);
            return ERR_OK;
        }
    }

    os_svc_mutex_unlock(s_mutex);
    return ERR_NOT_FOUND;
}

/* ====================================================================
 *  事件发布
 * ==================================================================== */

static void build_msg(event_msg_t *msg, event_type_t type, const void *data, uint32_t size)
{
    msg->type = type;

    if (size > EVENT_DATA_MAX_SIZE) size = EVENT_DATA_MAX_SIZE;

    msg->size = size;
    if (data && size) memcpy(msg->data, data, size);
}

int event_svc_publish(event_type_t type, const void *data, uint32_t size)
{
    if (!s_initialized) return ERR_NOT_READY;

    event_msg_t msg;
    build_msg(&msg, type, data, size);

    if (os_svc_queue_send(s_queue, &msg, OS_NO_WAIT) != 0) {
        LOG_W("queue full, type: %d", type);
        return ERR_FULL;
    }

    return ERR_OK;
}

int event_svc_publish_isr(event_type_t type, const void *data, uint32_t size)
{
    if (!s_initialized) return ERR_NOT_READY;

    event_msg_t msg;
    build_msg(&msg, type, data, size);

    if (os_svc_queue_send_isr(s_queue, &msg) != 0) {
        return ERR_FULL;
    }

    return ERR_OK;
}
