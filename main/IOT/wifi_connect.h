#ifndef WIFI_CONNECT_H
#define WIFI_CONNECT_H
#include "esp_err.h"
#include "esp_http_server.h"


void wifi_sta_init(void);  // 恢复无参数版本
void wifi_wait_connected(void);   // 阻塞等待 IP 获取
extern httpd_handle_t http_server;
#endif
 