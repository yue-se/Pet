#include "dht11.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "rom/ets_sys.h"
#include "esp_log.h"

static const char *TAG = "dht11";

extern double g_temperature;
extern double g_humidity;
extern SemaphoreHandle_t g_sensor_mutex;

static int consecutive_failures = 0;

esp_err_t dht11_init(void)
{
    gpio_reset_pin(DHT11_GPIO_PIN);
    gpio_set_direction(DHT11_GPIO_PIN, GPIO_MODE_INPUT_OUTPUT);
    return ESP_OK;
}

static int wait_level(int level, uint32_t timeout_us)
{
    uint32_t cnt = 0;
    while (gpio_get_level(DHT11_GPIO_PIN) != level) {
        esp_rom_delay_us(1);
        if (++cnt > timeout_us) return -1;
    }
    return 0;
}

esp_err_t dht11_read(float *temp, float *humi)
{
    uint8_t data[5] = {0};

    // 主机拉低 >= 18ms（DHT11 规格要求）
    gpio_set_direction(DHT11_GPIO_PIN, GPIO_MODE_OUTPUT);
    gpio_set_level(DHT11_GPIO_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(DHT11_GPIO_PIN, 1);
    esp_rom_delay_us(40);

    gpio_set_direction(DHT11_GPIO_PIN, GPIO_MODE_INPUT);

    // 等待 DHT11 响应
    if (wait_level(0, 1000) < 0) return ESP_FAIL;
    if (wait_level(1, 1000) < 0) return ESP_FAIL;
    if (wait_level(0, 1000) < 0) return ESP_FAIL;

    // 读 40 位数据
    for (int i = 0; i < 5; i++) {
        uint8_t byte = 0;
        for (int j = 0; j < 8; j++) {
            if (wait_level(1, 1000) < 0) return ESP_FAIL;
            esp_rom_delay_us(40);
            if (gpio_get_level(DHT11_GPIO_PIN)) byte |= (1 << (7 - j));
            if (wait_level(0, 1000) < 0) return ESP_FAIL;
        }
        data[i] = byte;
    }

    // 校验和
    if (data[0] + data[1] + data[2] + data[3] != data[4]) {
        return ESP_FAIL;
    }

    // 范围校验：DHT11 有效范围 温度 0~50°C，湿度 20~90%
    float t = (float)data[2];
    float h = (float)data[0];
    if (t < 0 || t > 50 || h < 20 || h > 90) {
        ESP_LOGW(TAG, "数据超出范围: T=%.1f H=%.1f", t, h);
        return ESP_FAIL;
    }

    *humi = h;
    *temp = t;

    return ESP_OK;
}

void dht11_task(void *pv)
{
    float temp = 0.0f;
    float humi = 0.0f;

    ESP_LOGI(TAG, "DHT11 任务启动");

    while (1) {
        // 最多重试 3 次
        esp_err_t ret = ESP_FAIL;
        for (int retry = 0; retry < 3; retry++) {
            ret = dht11_read(&temp, &humi);
            if (ret == ESP_OK) break;
            vTaskDelay(pdMS_TO_TICKS(100));
        }

        if (ret == ESP_OK) {
            if (g_sensor_mutex && xSemaphoreTake(g_sensor_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                g_temperature = temp;
                g_humidity = humi;
                xSemaphoreGive(g_sensor_mutex);
            }
            consecutive_failures = 0;
            ESP_LOGI(TAG, "温度: %.1f°C, 湿度: %.1f%%", temp, humi);
        } else {
            consecutive_failures++;
            if (consecutive_failures <= 3) {
                ESP_LOGE(TAG, "读取失败 (连续失败 %d 次)", consecutive_failures);
            } else if (consecutive_failures == 4) {
                ESP_LOGE(TAG, "连续失败过多，后续日志将静默");
            }
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
