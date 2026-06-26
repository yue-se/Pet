#include "pump.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "esp_log.h"

extern bool g_pump_state;

static const char *TAG = "pump";
static QueueHandle_t pump_cmd_queue = NULL;

typedef enum {
    PUMP_CMD_OFF = 0,
    PUMP_CMD_ON,
} pump_cmd_t;

esp_err_t pump_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PUMP_GPIO_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
    gpio_set_level(PUMP_GPIO_PIN, 0);
    
    pump_cmd_queue = xQueueCreate(5, sizeof(pump_cmd_t));
    return ESP_OK;
}

void pump_set_state(bool on)
{
    if (pump_cmd_queue) {
        pump_cmd_t cmd = on ? PUMP_CMD_ON : PUMP_CMD_OFF;
        xQueueSend(pump_cmd_queue, &cmd, 0);
    } else {
        // 降级：直接操作 GPIO
        gpio_set_level(PUMP_GPIO_PIN, on ? 1 : 0);
    }
}

void pump_task(void *pv)
{
    ESP_LOGI(TAG, "水泵任务启动");
    pump_cmd_t cmd;
    bool current_state = false;
    TickType_t work_end_time = 0;
    
    while (1) {
        if (xQueueReceive(pump_cmd_queue, &cmd, pdMS_TO_TICKS(10)) == pdTRUE) {
            if (cmd == PUMP_CMD_ON && !current_state) {
                gpio_set_level(PUMP_GPIO_PIN, 1);
                current_state = true;
                g_pump_state = true;          // 更新全局变量
                work_end_time = xTaskGetTickCount() + pdMS_TO_TICKS(3000);
                ESP_LOGI(TAG, "水泵启动");
            } else if (cmd == PUMP_CMD_OFF && current_state) {
                gpio_set_level(PUMP_GPIO_PIN, 0);
                current_state = false;
                g_pump_state = false;         // 更新全局变量
                ESP_LOGI(TAG, "水泵立即关闭");
            }
        }
        
        if (current_state && xTaskGetTickCount() >= work_end_time) {
            gpio_set_level(PUMP_GPIO_PIN, 0);
            current_state = false;
            g_pump_state = false;             // 更新全局变量
            ESP_LOGI(TAG, "水泵自动关闭（运行3秒）");
        }
        
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void set_pump(bool on) {
    pump_set_state(on);   // 之前已实现的队列发送函数
}
