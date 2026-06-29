#include "onenet_dm.h"
#include "driver/gpio.h"
#include <string.h>
#include "BSP/dht11.h"
#include "BSP/hx711.h"
#include "BSP/ir_sensor.h"
#include "BSP/pump.h"
#include "BSP/servo.h"
#include "BSP/camera_driver.h"
#include "mqtt_protocol.h"
#include "esp_log.h"


// 添加传感器数据变量
static double temperature = 25.0;
static double humidity = 50.0;
static double weight = 0.0;
static bool ir_detected = false;
static bool pump_running = false;
static bool toy_swinging = false;
static bool camera_on = true;

void onenet_dm_set_temperature(double temp) { temperature = temp; }
void onenet_dm_set_humidity(double hum) { humidity = hum; }
void onenet_dm_set_weight(double w) { weight = w; }
void onenet_dm_set_ir(bool detected) { ir_detected = detected; }
void onenet_dm_set_pump(bool running) { pump_running = running; }
void onenet_dm_set_toy(bool swinging) { toy_swinging = swinging; }
void onenet_dm_set_camera(bool on) { camera_on = on; }


/**
 * 生成上报所有数据的cJSON对象
 * @param 无
 * @return cJSON对象，包含所有属性值
 */
cJSON* onenet_property_upload_dm(void)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "id", "123");
    cJSON_AddStringToObject(root, "version", "1.0");
    cJSON* params_js = cJSON_AddObjectToObject(root, "params");

    // 温度
    cJSON* temp_js = cJSON_AddObjectToObject(params_js, "temperature");
    cJSON_AddNumberToObject(temp_js, "value", temperature);
    
    // 湿度
    cJSON* hum_js = cJSON_AddObjectToObject(params_js, "humidity");
    cJSON_AddNumberToObject(hum_js, "value", humidity);

    // 红外传感器（修正标识符）
    cJSON* ir_js = cJSON_AddObjectToObject(params_js, "ir_sensor");
    cJSON_AddBoolToObject(ir_js, "value", ir_detected);

    // 压力/重量（修正标识符）
    int weight_int = (int)(weight * 10 + 0.5);   // 四舍五入取整（单位：0.1g）
    double weight_rounded = weight_int / 10.0;
    cJSON* weight_js = cJSON_AddObjectToObject(params_js, "hx711");
    cJSON_AddNumberToObject(weight_js, "value", weight_rounded);
    
    // 水泵
    cJSON* pump_js = cJSON_AddObjectToObject(params_js, "pump");
    cJSON_AddBoolToObject(pump_js, "value", pump_running);
    
    // 玩具
    cJSON* toy_js = cJSON_AddObjectToObject(params_js, "toy");
    cJSON_AddBoolToObject(toy_js, "value", toy_swinging);
    
    // 摄像头（修正标识符）
    cJSON* camera_js = cJSON_AddObjectToObject(params_js, "camera_driver");
    cJSON_AddBoolToObject(camera_js, "value", camera_on);

    return root;
}

/**
 * 处理onenet下行的数据
 * @param property_js 包含下行数据的json
 * @return 无
 */
void onenet_property_handle(cJSON* property_js)
{
    cJSON *params = cJSON_GetObjectItem(property_js, "params");
    if (!params) return;

    cJSON *item = params->child;
    while (item) {
        const char *key = item->string;
        if (strcmp(key, "pump") == 0 && cJSON_IsBool(item)) {
            bool val = cJSON_IsTrue(item);
            set_pump(val);
            onenet_dm_set_pump(val);
        }
        else if (strcmp(key, "camera_ver") == 0 && cJSON_IsBool(item)) {
            bool val = cJSON_IsTrue(item);
            set_camera_power(val);
            onenet_dm_set_camera(val);
        }
        else if (strcmp(key, "on_off") == 0 && cJSON_IsBool(item)) {
        bool val = cJSON_IsTrue(item);
        if (val) mqtt_start_feed();
        else     servo1_set_angle(0);
        }
        else if (strcmp(key, "toy") == 0 && cJSON_IsBool(item)) {
        bool val = cJSON_IsTrue(item);
        if (val) servo2_start_swing();
        else     servo2_stop_swing();
        }

        // 可扩展其他可写属性
        item = item->next;
    }
}

