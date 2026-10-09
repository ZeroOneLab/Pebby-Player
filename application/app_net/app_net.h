/**
 * @file    app_net.h
 * @brief   应用层网络装配 —— 启动网络基础设施服务
 */

#ifndef APP_NET_H
#define APP_NET_H

/**
 * @brief   启动网络基础设施服务（解析设备句柄 + 起状态巡检任务）
 * @param   无
 * @retval  ERR_OK:        服务已启动
 * @retval  ERR_NOT_FOUND: 注册表里没有配置的网络设备
 * @retval  ERR_FAIL:      net_svc 初始化失败
 * @note    调用前须已完成设备创建（APP_NET0_CREATE）与入网（net_dev_init）
 */
int app_net_init(void);

#endif /* APP_NET_H */
