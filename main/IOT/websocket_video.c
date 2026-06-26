#include "websocket_video.h"
#include "esp_websocket_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"

static const char *TAG = "WS_VIDEO";
static esp_websocket_client_handle_t ws_client = NULL;
static bool ws_connected = false;

// 后端 WebSocket 地址（替换为你的实际设备 UUID）
#define WS_URI "ws://39.96.82.24:8080/api/ws/video/HBSI_PET_ZXH114514xcfvbfgvdfedrg?type=esp32"

//本地
//#define WS_URI "ws://10.2.2.3:8765"


static void ws_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    switch (event_id) {
        case WEBSOCKET_EVENT_CONNECTED:
            ESP_LOGI(TAG, "WebSocket 连接成功");
            ws_connected = true;
            break;
        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "WebSocket 断开连接（由对端或网络原因）");
            ws_connected = false;
            // 不主动重连，库会自动重连（disable_auto_reconnect=false）
            break;
        default:
            break;
    }
}
esp_err_t websocket_video_start(void) {
    if (ws_client) {
        ESP_LOGW(TAG, "WebSocket 已启动");
        return ESP_OK;
    }

    esp_websocket_client_config_t ws_cfg = {
        .uri = WS_URI,
        .disable_auto_reconnect = false,
        .reconnect_timeout_ms = 10000,
        .network_timeout_ms = 10000,
        .ping_interval_sec = 30,
        .buffer_size = 65536,   // 增大到 64KB，可容纳大部分 JPEG
        .task_stack = 8192,     // 增大任务栈
    };

    ws_client = esp_websocket_client_init(&ws_cfg);
    if (!ws_client) {
        ESP_LOGE(TAG, "WebSocket 客户端初始化失败");
        return ESP_FAIL;
    }

    esp_websocket_register_events(ws_client, WEBSOCKET_EVENT_ANY, ws_event_handler, NULL);
    esp_websocket_client_start(ws_client);
    ESP_LOGI(TAG, "WebSocket 启动中...");
    return ESP_OK;
}

void websocket_video_send_frame(const uint8_t *data, size_t len) {
    if (!ws_client || !ws_connected) return;
    
    // 直接发送原始二进制数据，不进行任何编码
    // timeout 设为 1000ms，确保有足够时间获取锁
    int ret = esp_websocket_client_send_bin(ws_client, (const char*)data, len, pdMS_TO_TICKS(1000));
    if (ret < 0) {
        ESP_LOGW(TAG, "发送失败，错误码: %d，标记断开", ret);
        ws_connected = false;
    }
     //if (!ws_client) return;
    //esp_websocket_client_send_bin(ws_client, (const char*)data, len, pdMS_TO_TICKS(5000));
}


bool websocket_video_is_connected(void) {
    return ws_connected;
}