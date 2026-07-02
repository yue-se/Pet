// mqtt_protocol.h
#ifndef MQTT_PROTOCOL_H
#define MQTT_PROTOCOL_H

#include "esp_err.h"
#include "stdbool.h"


// ========================= 设备信息（请根据后端分配修改） =========================
#define DEVICE_UUID         "HBSI_PET_ZXH114514xcfvbfgvdfedrg"   // 设备唯一ID（与后端一致）
#define FIRMWARE_VERSION    "1.0.5"

// ========================= MQTT Broker 连接信息 =========================
#define MQTT_BROKER_URI     "mqtt://h3957671.ala.dedicated.aliyun.emqxcloud.cn:1883"  // EMQX Cloud 地址
#define MQTT_USERNAME       "user001"                  // 后端分配的用户名
#define MQTT_PASSWORD       "123456"                   // 后端分配的密码

// ========================= MQTT 主题定义 =========================
#define TOPIC_COMMAND       "pet/device/" DEVICE_UUID "/command"      // 订阅：接收指令
#define TOPIC_ACK           "pet/device/" DEVICE_UUID "/ack"          // 发布：执行回执
#define TOPIC_TELEMETRY     "pet/device/" DEVICE_UUID "/telemetry"    // 发布：遥测数据
#define TOPIC_HEARTBEAT     "pet/device/" DEVICE_UUID "/heartbeat"    // 发布：心跳


// ========================= 对外接口 =========================
esp_err_t mqtt_protocol_start(void);          // 启动MQTT连接（在app_main中调用）
void mqtt_publish_telemetry(float temp, float hum, float weight, int infrared, float voltage);
void mqtt_publish_heartbeat(void);
void mqtt_publish_ack(const char *request_id, int status, const char *cmd);
bool mqtt_is_connected(void);

// 设备状态查询（0=空闲, 1=投喂中, 2=喂水中, 3=逗猫中）
int device_get_state(void);

// OneNET 等外部模块触发投喂（使用默认投喂量）
void mqtt_start_feed(void);

#endif