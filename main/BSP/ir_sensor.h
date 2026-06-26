#ifndef IR_SENSOR_H
#define IR_SENSOR_H

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define IR_GPIO_PIN GPIO_NUM_9

esp_err_t ir_sensor_init(void);
void ir_sensor_task(void *pv);

// 获取红外状态变化队列句柄
QueueHandle_t ir_sensor_get_event_queue(void);

#endif