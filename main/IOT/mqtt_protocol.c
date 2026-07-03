// mqtt_protocol.c
// 功能：封装MQTT连接、订阅、发布、回调处理
#include "mqtt_protocol.h"
#include "mqtt_client.h"
#include "esp_log.h"
#include "cJSON.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "BSP/servo.h"
#include "BSP/pump.h"
#include "BSP/hx711.h"

extern double g_weight;
extern SemaphoreHandle_t g_sensor_mutex;

static const char *TAG = "MQTT";

// 任务优先级（与 main.c 保持一致）
#define PRIO_FEED       6

// ==================== 设备状态机 ====================
typedef enum {
    DEVICE_IDLE = 0,
    DEVICE_FEEDING,
    DEVICE_WATERING,
    DEVICE_PLAYING,
} device_state_t;

static const char *state_names[] = {"空闲", "投喂中", "喂水中", "逗猫中"};

static struct {
    device_state_t state;
    SemaphoreHandle_t mutex;
    char request_id[64];
    TickType_t busy_since;   // 进入忙状态的时间戳
} g_device = {
    .state = DEVICE_IDLE,
    .mutex = NULL,
    .request_id = "",
    .busy_since = 0,
};

static bool device_try_start(device_state_t new_state, const char *request_id) {
    if (!g_device.mutex) return false;

    if (xSemaphoreTake(g_device.mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        if (g_device.state != DEVICE_IDLE) {
            // 安全超时：忙状态超过 60 秒自动重置（防止任务崩溃导致永久卡死）
            if (xTaskGetTickCount() - g_device.busy_since > pdMS_TO_TICKS(60000)) {
                ESP_LOGW(TAG, "设备忙超时（%s），强制重置", state_names[g_device.state]);
                g_device.state = DEVICE_IDLE;
                g_device.request_id[0] = '\0';
            } else {
                ESP_LOGW(TAG, "设备忙（%s），拒绝 %s", state_names[g_device.state], state_names[new_state]);
                xSemaphoreGive(g_device.mutex);
                return false;
            }
        }
        g_device.state = new_state;
        g_device.busy_since = xTaskGetTickCount();
        strncpy(g_device.request_id, request_id ? request_id : "", sizeof(g_device.request_id) - 1);
        g_device.request_id[sizeof(g_device.request_id) - 1] = '\0';
        xSemaphoreGive(g_device.mutex);
        ESP_LOGI(TAG, "状态切换: 空闲 -> %s", state_names[new_state]);
        return true;
    }
    return false;
}

// 操作完成，回到 IDLE
static void device_finish(void) {
    if (g_device.mutex && xSemaphoreTake(g_device.mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        ESP_LOGI(TAG, "状态切换: %s -> 空闲", state_names[g_device.state]);
        g_device.state = DEVICE_IDLE;
        g_device.request_id[0] = '\0';
        xSemaphoreGive(g_device.mutex);
    }
}

// 获取当前状态（0=空闲, 1=投喂中, 2=喂水中, 3=逗猫中）
int device_get_state(void) {
    return (int)g_device.state;
}

// ==================== 内部状态变量 ====================
static esp_mqtt_client_handle_t mqtt_client = NULL;
static bool mqtt_connected = false;

// ==================== 辅助函数 ====================

void mqtt_publish_ack(const char *request_id, int status, const char *cmd) {
    if (!mqtt_connected || !mqtt_client) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "request_id", request_id);
    cJSON_AddNumberToObject(root, "status", status);
    cJSON_AddStringToObject(root, "cmd", cmd ? cmd : "");
    char *payload = cJSON_PrintUnformatted(root);
    if (payload) {
        esp_mqtt_client_publish(mqtt_client, TOPIC_ACK, payload, 0, 1, 1);
        ESP_LOGI(TAG, "ACK sent: request_id=%s, status=%d, cmd=%s", request_id, status, cmd ? cmd : "");
        free(payload);
    }
    cJSON_Delete(root);
}

void mqtt_publish_telemetry(float temp, float hum, float weight, int infrared, float voltage) {
    if (!mqtt_connected || !mqtt_client) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "temperature", temp);
    cJSON_AddNumberToObject(root, "humidity", hum);
    cJSON_AddNumberToObject(root, "food_weight", weight);
    cJSON_AddNumberToObject(root, "infrared_status", infrared);
    cJSON_AddNumberToObject(root, "device_voltage", voltage);
    char *payload = cJSON_PrintUnformatted(root);
    if (payload) {
        esp_mqtt_client_publish(mqtt_client, TOPIC_TELEMETRY, payload, 0, 1, 0);
        ESP_LOGD(TAG, "Telemetry published");
        free(payload);
    }
    cJSON_Delete(root);
}

void mqtt_publish_heartbeat(void) {
    if (!mqtt_connected || !mqtt_client) return;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "firmware_version", FIRMWARE_VERSION);
    char *payload = cJSON_PrintUnformatted(root);
    if (payload) {
        esp_mqtt_client_publish(mqtt_client, TOPIC_HEARTBEAT, payload, 0, 1, 0);
        ESP_LOGD(TAG, "Heartbeat sent");
        free(payload);
    }
    cJSON_Delete(root);
}

bool mqtt_is_connected(void) {
    return mqtt_connected;
}

// ==================== 投喂任务（事件驱动） ====================

#define DEFAULT_FEED_GRAMS  20.0   // OneNET on_off 默认投喂量
typedef struct {
    double target_grams;
    char request_id[64];
} feed_task_params_t;

static void feed_task(void *pvParameters) {
    feed_task_params_t *params = (feed_task_params_t *)pvParameters;
    double target = params->target_grams;
    free(params);

    ESP_LOGI(TAG, "投喂任务启动: 目标 %.1f g", target);

    // 加锁读取起始重量
    double start_weight;
    if (xSemaphoreTake(g_sensor_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        start_weight = g_weight;
        xSemaphoreGive(g_sensor_mutex);
    } else {
        start_weight = 0;
    }

    servo1_set_angle(60);  // 打开投喂口

    // 等待 HX711 事件队列
    QueueHandle_t weight_queue = hx711_get_event_queue();

    // 清空队列中的旧事件（猫吃饭等产生的历史重量变化），只关心投喂后的增量
    {
        float dummy;
        while (xQueueReceive(weight_queue, &dummy, 0) == pdTRUE) {
            ESP_LOGI(TAG, "丢弃旧重量事件: %.1f g", dummy);
        }
    }
    const TickType_t total_timeout = pdMS_TO_TICKS(30000);    // 总超时 30 秒
    const TickType_t stall_timeout = pdMS_TO_TICKS(10000);    // 无变化超时 10 秒
    TickType_t start_tick = xTaskGetTickCount();
    TickType_t last_change_tick = start_tick;                 // 上次重量变化的时间
    double last_dispensed = 0;                                // 上次检测到的出粮量
    bool reached = false;
    bool empty_hopper = false;

    while (xTaskGetTickCount() - start_tick < total_timeout) {
        float weight = 0;
        if (xQueueReceive(weight_queue, &weight, pdMS_TO_TICKS(500)) == pdTRUE) {
            double dispensed = weight - start_weight;

            // 重量有变化（增量 >= 1g），更新时间戳
            if (dispensed - last_dispensed >= 1.0) {
                last_change_tick = xTaskGetTickCount();
                last_dispensed = dispensed;
            }

            ESP_LOGI(TAG, "重量事件: %.1f g, 已出粮 %.1f g / 目标 %.1f g", weight, dispensed, target);

            if (dispensed >= target) {
                reached = true;
                break;
            }
        }

        // 检测无粮：开门后 10 秒内重量没有任何增长
        if (xTaskGetTickCount() - last_change_tick > stall_timeout) {
            ESP_LOGW(TAG, "储粮仓无粮：10 秒内重量无变化");
            empty_hopper = true;
            break;
        }
    }

    servo1_set_angle(0);  // 关闭投喂口

    if (reached) {
        ESP_LOGI(TAG, "投喂达标，关闭投喂口");
    } else if (empty_hopper) {
        ESP_LOGW(TAG, "储粮仓无粮，关闭投喂口");
    } else {
        ESP_LOGW(TAG, "投喂超时（30s），已强制关闭");
    }

    device_finish();
    ESP_LOGI(TAG, "投喂任务结束");
    vTaskDelete(NULL);
}

void mqtt_start_feed(void) {
    feed_task_params_t *params = malloc(sizeof(feed_task_params_t));
    if (!params) return;
    params->target_grams = DEFAULT_FEED_GRAMS;
    params->request_id[0] = '\0';
    xTaskCreate(feed_task, "feed_task", 4096, params, PRIO_FEED, NULL);
}

// ==================== 喂水任务（异步，不阻塞 MQTT） ====================
typedef struct {
    int seconds;
    char request_id[64];
} water_task_params_t;

static void water_task(void *pvParameters) {
    water_task_params_t *params = (water_task_params_t *)pvParameters;
    int seconds = params->seconds;
    free(params);

    ESP_LOGI(TAG, "喂水任务启动: %d 秒", seconds);

    pump_set_state(true);
    vTaskDelay(pdMS_TO_TICKS(seconds * 1000));
    pump_set_state(false);

    ESP_LOGI(TAG, "喂水完成");

    device_finish();
    vTaskDelete(NULL);
}

// ==================== 逗猫任务（异步） ====================
typedef struct {
    char action[16];
    char request_id[64];
} play_task_params_t;

static void play_task(void *pvParameters) {
    play_task_params_t *params = (play_task_params_t *)pvParameters;
    char action[16];
    strncpy(action, params->action, sizeof(action) - 1);
    action[sizeof(action) - 1] = '\0';
    free(params);

    ESP_LOGI(TAG, "逗猫任务启动: %s", action);

    if (strcmp(action, "START") == 0) {
        servo2_start_swing();
        // swing_task 自带 30 秒超时，等待它结束
        vTaskDelay(pdMS_TO_TICKS(30500));
    } else if (strcmp(action, "STOP") == 0) {
        servo2_stop_swing();
    } else if (strcmp(action, "CLICK") == 0) {
        servo2_stop_swing();
        servo2_set_angle(30);
        vTaskDelay(pdMS_TO_TICKS(300));
        servo2_set_angle(0);
    }

    device_finish();
    ESP_LOGI(TAG, "逗猫任务结束");
    vTaskDelete(NULL);
}

// ==================== 下行指令解析与执行 ====================
static void handle_command(const char *payload, int payload_len) {
    cJSON *root = cJSON_Parse(payload);
    if (!root) {
        ESP_LOGE(TAG, "Invalid JSON command");
        return;
    }

    cJSON *cmd_js = cJSON_GetObjectItem(root, "cmd");
    cJSON *params_js = cJSON_GetObjectItem(root, "params");
    cJSON *req_id_js = cJSON_GetObjectItem(root, "request_id");
    const char *cmd = cJSON_GetStringValue(cmd_js);
    const char *request_id = cJSON_GetStringValue(req_id_js);

    if (!cmd) {
        ESP_LOGE(TAG, "Missing 'cmd' field");
        cJSON_Delete(root);
        return;
    }

    ESP_LOGI(TAG, "收到指令: %s, request_id: %s", cmd, request_id);

    // ----- 投喂指令 -----
    if (strcmp(cmd, "FEED") == 0) {
        cJSON *val_js = cJSON_GetObjectItem(params_js, "value");
        if (val_js && cJSON_IsNumber(val_js)) {
            double grams = val_js->valuedouble;
            ESP_LOGI(TAG, "投喂目标: %.2f g", grams);

            if (!device_try_start(DEVICE_FEEDING, request_id)) {
                mqtt_publish_ack(request_id, 0, "FEED");
                cJSON_Delete(root);
                return;
            }

            feed_task_params_t *params = malloc(sizeof(feed_task_params_t));
            if (params) {
                params->target_grams = grams;
                strncpy(params->request_id, request_id ? request_id : "", sizeof(params->request_id) - 1);
                params->request_id[sizeof(params->request_id) - 1] = '\0';

                if (xTaskCreate(feed_task, "feed_task", 4096, params, PRIO_FEED, NULL) == pdPASS) {
                    mqtt_publish_ack(request_id, 1, "FEED");  // 立刻回 ACK
                    cJSON_Delete(root);
                    return;
                }
                free(params);
            }
            device_finish();
            mqtt_publish_ack(request_id, 0, "FEED");
        } else {
            ESP_LOGE(TAG, "FEED 缺少 value 参数");
            mqtt_publish_ack(request_id, 0, "FEED");
        }
    }
    // ----- 喂水指令 -----
    else if (strcmp(cmd, "WATER") == 0) {
        cJSON *val_js = cJSON_GetObjectItem(params_js, "value");
        if (val_js && cJSON_IsNumber(val_js)) {
            int seconds = val_js->valueint;
            ESP_LOGI(TAG, "喂水持续: %d s", seconds);

            if (!device_try_start(DEVICE_WATERING, request_id)) {
                mqtt_publish_ack(request_id, 0, "WATER");
                cJSON_Delete(root);
                return;
            }

            water_task_params_t *params = malloc(sizeof(water_task_params_t));
            if (params) {
                params->seconds = seconds;
                strncpy(params->request_id, request_id ? request_id : "", sizeof(params->request_id) - 1);
                params->request_id[sizeof(params->request_id) - 1] = '\0';

                if (xTaskCreate(water_task, "water_task", 2048, params, PRIO_FEED, NULL) == pdPASS) {
                    mqtt_publish_ack(request_id, 1, "WATER");  // 立刻回 ACK
                    cJSON_Delete(root);
                    return;
                }
                free(params);
            }
            device_finish();
            mqtt_publish_ack(request_id, 0, "WATER");
        } else {
            ESP_LOGE(TAG, "WATER 缺少 value 参数");
            mqtt_publish_ack(request_id, 0, "WATER");
        }
    }
    // ----- 逗猫棒控制 -----
    else if (strcmp(cmd, "PLAY") == 0) {
        cJSON *dir_js = cJSON_GetObjectItem(params_js, "direction");
        cJSON *act_js = cJSON_GetObjectItem(params_js, "action");
        if (dir_js && act_js) {
            const char *action = cJSON_GetStringValue(act_js);
            ESP_LOGI(TAG, "逗猫棒: action=%s", action);

            if (!device_try_start(DEVICE_PLAYING, request_id)) {
                mqtt_publish_ack(request_id, 0, "PLAY");
                cJSON_Delete(root);
                return;
            }

            play_task_params_t *params = malloc(sizeof(play_task_params_t));
            if (params) {
                strncpy(params->action, action, sizeof(params->action) - 1);
                params->action[sizeof(params->action) - 1] = '\0';
                strncpy(params->request_id, request_id ? request_id : "", sizeof(params->request_id) - 1);
                params->request_id[sizeof(params->request_id) - 1] = '\0';

                if (xTaskCreate(play_task, "play_task", 4096, params, PRIO_FEED, NULL) == pdPASS) {
                    mqtt_publish_ack(request_id, 1, "PLAY");  // 立刻回 ACK
                    cJSON_Delete(root);
                    return;
                }
                free(params);
            }
            device_finish();
            mqtt_publish_ack(request_id, 0, "PLAY");
        } else {
            ESP_LOGE(TAG, "PLAY 缺少 direction 或 action");
            mqtt_publish_ack(request_id, 0, "PLAY");
        }
    }
    else {
        ESP_LOGW(TAG, "未知指令: %s", cmd);
        mqtt_publish_ack(request_id, 0, cmd);
    }

    cJSON_Delete(root);
}

// ==================== MQTT 事件回调 ====================
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT 连接成功");
            mqtt_connected = true;
            esp_mqtt_client_subscribe_single(mqtt_client, TOPIC_COMMAND, 1);
            ESP_LOGI(TAG, "已订阅主题: %s", TOPIC_COMMAND);
            mqtt_publish_heartbeat();
            break;

        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "MQTT 断开连接");
            mqtt_connected = false;
            break;

        case MQTT_EVENT_DATA:
            if (strstr(event->topic, TOPIC_COMMAND)) {
                handle_command(event->data, event->data_len);
            } else {
                ESP_LOGI(TAG, "收到未知主题消息: %.*s", event->topic_len, event->topic);
            }
            break;

        case MQTT_EVENT_PUBLISHED:
            ESP_LOGD(TAG, "消息发布成功, msg_id=%d", event->msg_id);
            break;

        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT 发生错误");
            break;

        default:
            break;
    }
}

// ==================== 启动 MQTT ====================
esp_err_t mqtt_protocol_start(void) {
    if (mqtt_client) {
        ESP_LOGW(TAG, "MQTT 已启动，无需重复初始化");
        return ESP_OK;
    }

    // 初始化设备状态机互斥锁
    g_device.mutex = xSemaphoreCreateMutex();

    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
        .broker.verification = {
            .skip_cert_common_name_check = true,
        },
        .credentials = {
            .client_id = DEVICE_UUID,
            .username = MQTT_USERNAME,
            .authentication = {
                .password = MQTT_PASSWORD,
            },
        },
        .session.keepalive = 20,
        .network.disable_auto_reconnect = false,
    };

    mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!mqtt_client) {
        ESP_LOGE(TAG, "MQTT 客户端初始化失败");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(mqtt_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(mqtt_client);
    ESP_LOGI(TAG, "MQTT 协议启动完成，正在连接服务器...");
    return ESP_OK;
}

esp_err_t mqtt_protocol_stop(void) {
    if (mqtt_client) {
        esp_mqtt_client_destroy(mqtt_client);
        mqtt_client = NULL;
        mqtt_connected = false;
        ESP_LOGI(TAG, "MQTT 已停止");
    }
    return ESP_OK;
}
