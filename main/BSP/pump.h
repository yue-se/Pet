#ifndef PUMP_H
#define PUMP_H

#include "esp_err.h"
#include "stdbool.h"

#define PUMP_GPIO_PIN GPIO_NUM_7
#define PUMP_WORK_TIME_MS 3000
#define LOCK_TIME_MS 60000

esp_err_t pump_init(void);
void pump_task(void *pv);
void pump_set_state(bool on);
void set_pump(bool on);

#endif
