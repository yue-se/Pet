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
#define FILTER_SIZE 3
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
        weight_queue = xQueueCreate(10, sizeof(float));  // 加大队列，防止喂食期间丢事件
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

// HX711 超时后复位芯片：连续发 25+ 个时钟脉冲直到 DT 拉高
static void hx711_reset(void)
{
    gpio_set_level(SCK_PIN, 0);
    esp_rom_delay_us(100);
    for (int i = 0; i < 30; i++) {
        gpio_set_level(SCK_PIN, 1);
        esp_rom_delay_us(5);
        gpio_set_level(SCK_PIN, 0);
        esp_rom_delay_us(5);
        if (gpio_get_level(DT_PIN) == 1 && i >= 24) break;
    }
    gpio_set_level(SCK_PIN, 0);
    esp_rom_delay_us(100);
}

long hx711_read(void)
{
    uint32_t data = 0;
    uint32_t timeout = 0;
    while (gpio_get_level(DT_PIN) == 1) {
        esp_rom_delay_us(1);
        if (++timeout > 100000) {
            ESP_LOGE(TAG, "HX711 read timeout, resetting...");
            hx711_reset();  // ← 复位芯片，恢复就绪状态
            return 0;
        }
    }

    for (int i = 0; i < 24; i++) {
        gpio_set_level(SCK_PIN, 1);
        esp_rom_delay_us(5);
        data = (data << 1) | gpio_get_level(DT_PIN);
        gpio_set_level(SCK_PIN, 0);
        esp_rom_delay_us(5);
    }

    // 第 25 个脉冲：设置增益 128
    gpio_set_level(SCK_PIN, 1);
    esp_rom_delay_us(5);
    gpio_set_level(SCK_PIN, 0);

    data ^= 0x800000;
    return (long)data;
}

long hx711_read_average(int times)
{
    long sum = 0;
    int valid = 0;
    for (int i = 0; i < times; i++) {
        long val = hx711_read();
        if (val != 0) {  // 跳过超时返回的 0，避免拉低平均值
            sum += val;
            valid++;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return valid > 0 ? sum / valid : 0;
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

void hx711_task(void *pv)
{
    hx711_init();
    init_queue();
    vTaskDelay(pdMS_TO_TICKS(1000));
    hx711_tare(50);
    ESP_LOGI(TAG, "电子秤就绪，重量变化超过 %.1f g 时触发", weight_threshold);

    float last_weight = 0.0f;
    while (1) {
        long raw_adc = hx711_read_average(10) - offset;
        float raw_weight = (float)raw_adc / hx711_scale;

        // 每 5 秒输出一次原始 ADC 值，方便标定校准因子
        static int dbg_cnt = 0;
        if (++dbg_cnt >= 16) {  // 300ms * 16 ≈ 5s
            ESP_LOGI(TAG, "原始ADC=%ld, 当前CAL_FACTOR=%.0f, 重量=%.1fg", raw_adc, hx711_scale, raw_weight);
            dbg_cnt = 0;
        }

        // 第一级：中位值滤波，剔除脉冲干扰
        float filtered = median_filter(raw_weight);

        // 第二级：一阶低通，平滑抖动（alpha=0.5，加快响应）
        filtered = low_pass_filter(filtered, 0.5f);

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
            // 无论队列是否满都更新，防止 diff 累积导致后续误触发
            last_weight = filtered;
            ESP_LOGI(TAG, "重量变化: %.1f g (已触发)", filtered);
        }

        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
