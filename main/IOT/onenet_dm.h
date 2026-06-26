#ifndef _ONENET_DM_H_
#define _ONENET_DM_H_
#include "cJson.h"
#include "stdbool.h"

/**
 * 物模型数据初始化
 * @param 无
 * @return 无
 */
void onenet_dm_set_temperature(double temp);
void onenet_dm_set_humidity(double hum);
void onenet_dm_set_weight(double weight);     // 压力/hx711
void onenet_dm_set_ir(bool detected);         // 红外传感器状态
void onenet_dm_set_pump(bool running);        // 水泵状态
void onenet_dm_set_toy(bool swinging);        // 玩具（舵机摆动）状态
void onenet_dm_set_camera(bool on);           // 摄像头开关状态

/**
 * 处理onenet下行的数据
 * @param property_js 包含下行数据的json
 * @return 无
 */
void onenet_property_handle(cJSON* property_js);

/**
 * 生成上报所有数据的cJSON对象
 * @param 无
 * @return cJSON对象，包含所有属性值
 */
cJSON* onenet_property_upload_dm(void);

#endif
