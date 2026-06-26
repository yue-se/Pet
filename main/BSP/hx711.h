// hx711.h
#ifndef HX711_H
#define HX711_H

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

void hx711_init(void);
long hx711_read(void);
long hx711_read_average(int times);
void hx711_tare(int times);
float hx711_get_units(int times);
void hx711_task(void *pv);

// 设置重量变化阈值（克），超过该值才触发队列发送
void hx711_set_threshold(float threshold_gram);

// 获取重量变化队列句柄，供其他任务接收
QueueHandle_t hx711_get_event_queue(void);

#endif