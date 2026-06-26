#ifndef CAMERA_DRIVER_H
#define CAMERA_DRIVER_H
#include "esp_camera.h"
#include "esp_http_server.h"
#include "stdbool.h"


#define PWDN_GPIO_NUM     -1
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      -1
#define SIOD_GPIO_NUM      39
#define SIOC_GPIO_NUM      38

#define Y9_GPIO_NUM        18
#define Y8_GPIO_NUM        17
#define Y7_GPIO_NUM        16
#define Y6_GPIO_NUM        15
#define Y5_GPIO_NUM        14
#define Y4_GPIO_NUM        13
#define Y3_GPIO_NUM        12
#define Y2_GPIO_NUM        11

#define VSYNC_GPIO_NUM      47
#define HREF_GPIO_NUM       48
#define PCLK_GPIO_NUM       45

esp_err_t camera_init(void);
esp_err_t http_index_handler(httpd_req_t *req);
esp_err_t http_stream_handler(httpd_req_t *req);
void set_camera_power(bool on);

#endif