#include "hx711.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_rom_sys.h"

extern double g_weight;
extern SemaphoreHandle_t g_sensor_mutex;

static const char *TAG = "HX711";
#define DT_PIN 2
#define SCK_PIN 3
#define CAL_FACTOR 490.0f

static float hx711_scale = CAL_FACTOR;
static long offset = 0;
static float weight_threshold = 10.0f;
static QueueHandle_t weight_queue = NULL;

// ---------- 滤波器 ----------
#define FILTER_SIZE 5
static float filter_buf[FILTER_SIZE];
static int filter_idx = 0;
static bool filter_full = false;

// 插入排序取中位数，抗脉冲干扰
static float median_filter(float new_val)
{
    filter_buf[filter_idx] = new_val;
    filter_idx = (filter_idx + 1) % FILTER_SIZE;
    if (!filter_full && filter_idx == 0) filter_full = true;

    int count = filter_full ? FILTER_SIZE : filter_idx;
    if (count == 0) return new_val;

    // 插入排序
    float sorted[FILTER_SIZE];
    for (int i = 0; i < count; i++) sorted[i] = filter_buf[i];
    for (int i = 1; i < count; i++) {
        float key = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }
    return sorted[count / 2];
}

// 一阶低通滤波，平滑毛刺
static float low_pass_filter(float input, float alpha)
{
    static float last_output = 0;
    static bool initialized = false;
    if (!initialized) {
        last_output = input;
        initialized = true;
        return input;
    }
    last_output = alpha * input + (1.0f - alpha) * last_output;
    return last_output;
}

static void init_queue(void)
{
    if (weight_queue == NULL) {
        weight_queue = xQueueCreate(5, sizeof(float));
    }
}

void hx711_set_threshold(float threshold_gram)
{
    weight_threshold = threshold_gram;
}

QueueHandle_t hx711_get_event_queue(void)
{
    return weight_queue;
}

void hx711_init(void)
{
    gpio_config_t dt_conf = {
        .pin_bit_mask = (1ULL << DT_PIN),
        .mode = GPIO_MODE_INPUT,
    };
    gpio_config(&dt_conf);

    gpio_config_t sck_conf = {
        .pin_bit_mask = (1ULL << SCK_PIN),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&sck_conf);

    gpio_set_level(SCK_PIN, 0);
    ESP_LOGI(TAG, "HX711 初始化完成");
}

long hx711_read(void)
{
    uint32_t data = 0;
    uint32_t timeout = 0;
    while (gpio_get_level(DT_PIN) == 1) {
        esp_rom_delay_us(1);
        if (++timeout > 100000) {
            ESP_LOGE(TAG, "HX711 read timeout");
            return 0;
        }
    }

    for (int i = 0; i < 24; i++) {
        gpio_set_level(SCK_PIN, 1);
        esp_rom_delay_us(1);  // HX711 最小 0.1µs，1µs 已有余量
        data = (data << 1) | gpio_get_level(DT_PIN);
        gpio_set_level(SCK_PIN, 0);
        esp_rom_delay_us(1);
    }

    // 第 25 个脉冲：设置增益 128
    gpio_set_level(SCK_PIN, 1);
    esp_rom_delay_us(1);
    gpio_set_level(SCK_PIN, 0);

    data ^= 0x800000;
    return (long)data;
}

long hx711_read_average(int times)
{
    long sum = 0;
    for (int i = 0; i < times; i++) {
        sum += hx711_read();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return sum / times;
}

void hx711_tare(int times)
{
    // 采 3 组取平均，提高去皮精度
    long total = 0;
    for (int round = 0; round < 3; round++) {
        total += hx711_read_average(times);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    offset = total / 3;
    ESP_LOGI(TAG, "去皮完成 (3轮平均, offset=%ld)", offset);
}

float hx711_get_units(int times)
{
    long val = hx711_read_average(times) - offset;
    float raw = (float)val / hx711_scale;
    // 保留一位小数
    raw = (float)((int)(raw * 10 + 0.5)) / 10.0f;
    return raw;
}

void hx711_task(void *pv)
{
    hx711_init();
    init_queue();
    vTaskDelay(pdMS_TO_TICKS(1000));
    hx711_tare(50);
    ESP_LOGI(TAG, "电子秤就绪，重量变化超过 %.1f g 时触发", weight_threshold);

    float last_weight = 0.0f;
    while (1) {
        float raw_weight = hx711_get_units(10);

        // 第一级：中位值滤波，剔除脉冲干扰
        float filtered = median_filter(raw_weight);

        // 第二级：一阶低通，平滑抖动（alpha=0.3，响应速度和稳定性平衡）
        filtered = low_pass_filter(filtered, 0.3f);

        // 死区：±2g 内归零，消除微小漂移
        if (filtered > -2.0f && filtered < 2.0f) filtered = 0;

        // 保留一位小数
        filtered = (float)((int)(filtered * 10 + 0.5)) / 10.0f;

        // 加锁写入全局重量（double 在 ESP32 上非原子）
        if (g_sensor_mutex && xSemaphoreTake(g_sensor_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
            g_weight = filtered;
            xSemaphoreGive(g_sensor_mutex);
        }

        float diff = filtered - last_weight;
        if (diff < 0) diff = -diff;
        if (diff >= weight_threshold) {
            if (xQueueSend(weight_queue, &filtered, 0) != pdTRUE) {
                ESP_LOGW(TAG, "Weight queue full, dropping event");
            }
            last_weight = filtered;
            ESP_LOGI(TAG, "重量变化: %.1f g (已触发)", filtered);
        }

        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
