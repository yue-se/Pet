#include "servo.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "SERVO";

// LEDC 配置
#define LEDC_TIMER      LEDC_TIMER_0
#define LEDC_MODE       LEDC_LOW_SPEED_MODE
#define LEDC_DUTY_RES   LEDC_TIMER_13_BIT
#define LEDC_FREQ_HZ    50

// 角度映射（13-bit, 50Hz: 614≈1500µs, 1024≈2500µs）
#define ANGLE_0_DUTY    614
#define ANGLE_180_DUTY  1024

#define SERVO1_GPIO     5
#define SERVO1_CHANNEL  0
#define SERVO2_GPIO     6
#define SERVO2_CHANNEL  1

// 舵机1（投喂口）角度限制
#define SERVO1_MAX_ANGLE 60.0f

static TaskHandle_t swing_task_handle = NULL;
static SemaphoreHandle_t stop_swing_sem = NULL;

// 角度 -> 占空比转换
static uint32_t angle_to_duty(float angle)
{
    if (angle < 0) angle = 0;
    if (angle > 180) angle = 180;
    return ANGLE_0_DUTY + (uint32_t)((ANGLE_180_DUTY - ANGLE_0_DUTY) * (angle / 180.0f));
}

// 设置角度
static void set_angle(int channel, float angle)
{
    uint32_t duty = angle_to_duty(angle);
    ledc_set_duty(LEDC_MODE, channel, duty);
    ledc_update_duty(LEDC_MODE, channel);
}

// 摆动任务（带延时和可中断）
static void swing_task(void *arg)
{
    ESP_LOGI(TAG, "Swing task started (will stop after 30s)");
    const TickType_t step_delay = pdMS_TO_TICKS(500);
    const TickType_t timeout = pdMS_TO_TICKS(30000);
    TickType_t start_time = xTaskGetTickCount();

    while (xTaskGetTickCount() - start_time < timeout) {
        set_angle(SERVO2_CHANNEL, 0);
        // 分段等待，每 50ms 检查一次停止信号
        for (TickType_t t = 0; t < step_delay; t += pdMS_TO_TICKS(50)) {
            if (xSemaphoreTake(stop_swing_sem, pdMS_TO_TICKS(50)) == pdTRUE) goto stop;
        }

        set_angle(SERVO2_CHANNEL, 60);
        for (TickType_t t = 0; t < step_delay; t += pdMS_TO_TICKS(50)) {
            if (xSemaphoreTake(stop_swing_sem, pdMS_TO_TICKS(50)) == pdTRUE) goto stop;
        }
    }
    ESP_LOGI(TAG, "Swing timeout, stopping");

stop:
    set_angle(SERVO2_CHANNEL, 0);
    ESP_LOGI(TAG, "Swing task stopped");
    swing_task_handle = NULL;
    vTaskDelete(NULL);
}

// 初始化舵机
void servos_init(void)
{
    ledc_timer_config_t timer_conf = {
        .speed_mode = LEDC_MODE,
        .duty_resolution = LEDC_DUTY_RES,
        .timer_num = LEDC_TIMER,
        .freq_hz = LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer_conf);

    ledc_channel_config_t ch1 = {
        .gpio_num = SERVO1_GPIO,
        .speed_mode = LEDC_MODE,
        .channel = SERVO1_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .duty = ANGLE_0_DUTY,
        .hpoint = 0,
        .intr_type = LEDC_INTR_DISABLE,
    };
    ledc_channel_config(&ch1);

    ledc_channel_config_t ch2 = {
        .gpio_num = SERVO2_GPIO,
        .speed_mode = LEDC_MODE,
        .channel = SERVO2_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .duty = ANGLE_0_DUTY,
        .hpoint = 0,
        .intr_type = LEDC_INTR_DISABLE,
    };
    ledc_channel_config(&ch2);

    stop_swing_sem = xSemaphoreCreateBinary();
    if (stop_swing_sem == NULL) {
        ESP_LOGE(TAG, "Failed to create semaphore");
    }
    ESP_LOGI(TAG, "Servos initialized (0°)");
}

void servo1_set_angle(float angle)
{
    if (angle < 0) angle = 0;
    if (angle > SERVO1_MAX_ANGLE) angle = SERVO1_MAX_ANGLE;
    set_angle(SERVO1_CHANNEL, angle);
    ESP_LOGI(TAG, "Servo1 -> %.1f°", angle);
}

void servo2_start_swing(void)
{
    if (swing_task_handle != NULL) {
        ESP_LOGW(TAG, "Swing already running");
        return;
    }
    xSemaphoreTake(stop_swing_sem, 0);
    xTaskCreate(swing_task, "swing_task", 2048, NULL, 5, &swing_task_handle);
}

void servo2_stop_swing(void)
{
    if (swing_task_handle == NULL) {
        set_angle(SERVO2_CHANNEL, 0);
        return;
    }
    xSemaphoreGive(stop_swing_sem);
    for (int i = 0; i < 20; i++) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (swing_task_handle == NULL) break;
    }
    if (swing_task_handle != NULL) {
        vTaskDelete(swing_task_handle);
        swing_task_handle = NULL;
    }
    set_angle(SERVO2_CHANNEL, 0);
}

void servo2_set_angle(float angle)
{
    set_angle(SERVO2_CHANNEL, angle);
    ESP_LOGI(TAG, "Servo2 -> %.1f°", angle);
}
