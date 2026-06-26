#include "ir_sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

extern bool g_ir_detected;
static const char *TAG = "ir_sensor";

esp_err_t ir_sensor_init(void)
{
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << IR_GPIO_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
    return ESP_OK;
}

void ir_sensor_task(void *pv)
{
    ESP_LOGI(TAG, "红外传感器任务启动");
    bool last_state = false;
    while (1) {
        bool detected = (gpio_get_level(IR_GPIO_PIN) == 0);
        if (detected != last_state) {
            g_ir_detected = detected;
            ESP_LOGI(TAG, "IR状态变化: %s", detected ? "有障碍物" : "无障碍物");
            last_state = detected;
        }
        // 关键：延时500ms，每0.5秒检测一次，CPU占用极低
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}
