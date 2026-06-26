#ifndef DHT11_H
#define DHT11_H

#include "esp_err.h"
#include "driver/gpio.h"

#define DHT11_GPIO_PIN GPIO_NUM_4

esp_err_t dht11_init(void);
esp_err_t dht11_read(float *temperature, float *humidity);
void dht11_task(void *pv);

#endif