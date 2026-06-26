#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "driver/uart.h"
#include "wifi_connect.h"
#include "camera_driver.h"
#include "BSP/hx711.h"
#include "BSP/dht11.h"
#include "BSP/ir_sensor.h"
#include "BSP/pump.h"
#include "BSP/servo.h"
#include "onenet_mqtt.h"
#include "onenet_dm.h"
#include "mqtt_protocol.h"
#include "websocket_video.h"

// ==================== 全局变量 ====================
double g_temperature = 25.0;
double g_humidity = 50.0;
double g_weight = 0.0;
bool g_ir_detected = false;
bool g_pump_state = false;
bool g_toy_state = false;

// 传感器数据互斥锁（ESP32 上 double 是 64 位，读写非原子）
SemaphoreHandle_t g_sensor_mutex = NULL;

static const char *TAG = "MAIN";

// ==================== 任务优先级定义 ====================
#define PRIO_PUMP       4   
#define PRIO_FEED       6   // 闭环控制：投喂任务
#define PRIO_MQTT       5   // MQTT 协议（框架默认）
#define PRIO_SENSOR     4   // 传感器采集：hx711 / dht11 / ir
#define PRIO_TELEMETRY  3   // 遥测上报
#define PRIO_VIDEO      5   // 视频流
#define PRIO_HEARTBEAT  1   // 心跳（最低）

// 声明任务函数
static void heartbeat_task(void *arg);
static void telemetry_task(void *arg);
static void video_send_task(void *arg);

extern httpd_handle_t http_server;
#define BACKEND_URL "http://39e01dc3.r32.cpolar.top"

void app_main(void)
{
    // 初始化 NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // WiFi 连接
    wifi_sta_init();
    wifi_wait_connected();

    // 创建传感器数据互斥锁
    g_sensor_mutex = xSemaphoreCreateMutex();

    // 外设初始化
    dht11_init();
    camera_init();
    ir_sensor_init();
    pump_init();
    hx711_set_threshold(10.0f);
    servos_init();

    websocket_video_start();
    mqtt_protocol_start();

    // ==================== 创建任务 ====================

    // 安全关键：水泵（队列驱动，优先级最高）
    xTaskCreate(pump_task, "pump_task", 4096, NULL, PRIO_PUMP, NULL);

    // 传感器采集（优先级相同，轮流执行）
    xTaskCreate(hx711_task, "hx711_task", 4096, NULL, PRIO_SENSOR, NULL);
    xTaskCreate(dht11_task, "dht11_task", 4096, NULL, PRIO_SENSOR, NULL);
    xTaskCreate(ir_sensor_task, "ir_sensor_task", 4096, NULL, PRIO_SENSOR, NULL);

    // 遥测上报（每 5 秒）
    xTaskCreate(telemetry_task, "telemetry", 4096, NULL, PRIO_TELEMETRY, NULL);

    // 视频流（耗时操作，低优先级）
    xTaskCreate(video_send_task, "video_send", 8192, NULL, PRIO_VIDEO, NULL);

    // 心跳（最低优先级）
    xTaskCreate(heartbeat_task, "heartbeat", 2048, NULL, PRIO_HEARTBEAT, NULL);

    ESP_LOGI(TAG, "所有任务已启动，Free heap: %d bytes", (int)esp_get_free_heap_size());
}

// ==================== 心跳任务 ====================
static void heartbeat_task(void *arg) {
    while (1) {
        mqtt_publish_heartbeat();
        vTaskDelay(pdMS_TO_TICKS(15000));
    }
}

// ==================== 遥测上报任务 ====================
static void telemetry_task(void *arg) {
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(5000));

        // 加锁读取传感器数据
        double temp, humi, weight;
        bool ir;
        if (xSemaphoreTake(g_sensor_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            temp = g_temperature;
            humi = g_humidity;
            weight = g_weight;
            ir = g_ir_detected;
            xSemaphoreGive(g_sensor_mutex);
        } else {
            continue;  // 获取锁失败，跳过本次上报
        }

        mqtt_publish_telemetry(temp, humi, weight, ir ? 1 : 0, 5.0);
    }
}

// ==================== 视频发送任务 ====================
static void video_send_task(void *arg) {
    ESP_LOGI("VIDEO", "视频发送任务启动");

    vTaskDelay(pdMS_TO_TICKS(3000));

    while (!websocket_video_is_connected()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    const TickType_t frame_interval = pdMS_TO_TICKS(200);
    int frame_count = 0;
    TickType_t last_stat_time = xTaskGetTickCount();

    while (1) {
        if (websocket_video_is_connected()) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (fb) {
                ESP_LOGD("VIDEO", "Frame size: %u bytes", fb->len);
                websocket_video_send_frame(fb->buf, fb->len);
                esp_camera_fb_return(fb);

                frame_count++;
                TickType_t now = xTaskGetTickCount();
                if (now - last_stat_time > pdMS_TO_TICKS(5000)) {
                    ESP_LOGI("VIDEO", "发送帧数: %d / 5s", frame_count);
                    frame_count = 0;
                    last_stat_time = now;
                }
            } else {
                ESP_LOGW("VIDEO", "获取帧失败");
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        vTaskDelay(frame_interval);
    }
}
