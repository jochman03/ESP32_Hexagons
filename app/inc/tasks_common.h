/*
 *  tasks_common.h
 *
 *  Created on: 9 mar 2026
 *  Author: jochman03
 */

#ifndef MAIN_TASKS_COMMON_H_
#define MAIN_TASKS_COMMON_H_

// app_hex task
#define APP_HEX_TASK_STACK_SIZE 2048
#define APP_HEX_TASK_PRIORITY   5
#define APP_HEX_TASK_CORE_ID    1

// app_wifi task
#define APP_WIFI_TASK_STACK_SIZE 4096
#define APP_WIFI_TASK_PRIORITY   5
#define APP_WIFI_TASK_CORE_ID    0

// network_http_server task
#define NETWORK_HTTP_SERVER_TASK_STACK_SIZE 8192
#define NETWORK_HTTP_SERVER_TASK_PRIORITY   4
#define HTTP_SERVER_TASK_CORE_ID            0

// HTTP Server monitor task
#define HTTP_SERVER_MONITOR_STACK_SIZE 4096
#define HTTP_SERVER_MONITOR_PRIORITY   3
#define HTTP_SERVER_MONITOR_CORE_ID    0

// app_state task
#define APP_STATE_TASK_STACK_SIZE 4096
#define APP_STATE_TASK_PRIORITY   4
#define APP_sTATE_TASK_CORE_ID    1

#endif /* MAIN_TASKS_COMMON_H_ */
