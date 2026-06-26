#ifndef _ONENET_MQTT_H_
#define _ONENET_MQTT_H_
#include "esp_err.h"
#include "stdbool.h"

extern bool onenet_connected_flg;

//产品ID
#define  ONENET_PRODUCT_ID  "5ods4R97Vx"

//产品秘钥
#define  ONENET_ACCESS_KEY  "XyPV33MxRWFBa1sL2Q2vYZNt+7l3W78/oS8bVfFXMcc="

//设备名称
#define ONENET_DEVICE_NAME  "PET"

/**
 * 上报数据
 * @param data 数据
 * @return 错误
 */
esp_err_t onenet_post_property_data(const char* data);

/**
 * 启动onenet连接
 * @return 错误码
 */
esp_err_t onenet_start(void);

/**
 * 停止onenet连接
 * @param 无
 * @return 错误码
 */
esp_err_t onenet_stop(void);

#endif
