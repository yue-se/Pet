#ifndef SERVO_H
#define SERVO_H

#include <stdbool.h>

// 初始化两个舵机（上电时自动归零）
void servos_init(void);

// 1号舵机：直接设置角度（0~180）
void servo1_set_angle(float angle);

// 2号舵机：开始无限摆动（0°→60°→0°循环）
void servo2_start_swing(void);

// 2号舵机：停止摆动并归零
void servo2_stop_swing(void);

void servo2_set_angle(float angle);

#endif