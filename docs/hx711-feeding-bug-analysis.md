# HX711 喂食异常问题分析

**问题现象：** 第一次喂食正常，第二次喂食"瞬间放回"（投喂口打开后立刻关闭）

**涉及文件：**
- `main/BSP/hx711.c` — HX711 驱动
- `main/IOT/mqtt_protocol.c` — 喂食任务逻辑

---

## 一、故障模拟时间线

```
第一次喂食
  ├─ 碗空 (0g) → 舵机开门 → 食物落入 → 碗重 20g → 达标 → 关门 ✅
  │
猫吃饭
  ├─ 碗重 20g → 5g，HX711 检测到变化，事件入队
  │
第二次喂食
  ├─ 读取 start_weight = 5g
  ├─ 清空队列（未修复前没有这一步）→ 残留猫吃饭的旧事件
  ├─ 舵机开门
  ├─ 收到旧事件 weight=5g → dispensed=5-5=0 → 继续等
  ├─ 但此时 HX711 可能已经因超时卡死，不再产生新事件
  └─ 等待超时 → 关门 ❌ （表现为"瞬间放回"）
```

---

## 二、根因分析

### 🔴 Bug 1：HX711 超时后不复位，芯片状态卡死（核心原因）

**位置：** `hx711.c` → `hx711_read()`

```c
// 原始代码
while (gpio_get_level(DT_PIN) == 1) {
    if (++timeout > 100000) {
        return 0;  // ← 超时返回 0，但 HX711 内部状态没复位！
    }
}
```

**问题：** HX711 每次转换需要精确的 25 个时钟脉冲。如果某次读取被中断（比如被视频流任务抢占 CPU），芯片内部的时钟计数错位，后续 **所有读取都会超时**，因为芯片卡在错误状态等待错误数量的时钟脉冲。

**连锁反应：**

```
超时 → 返回 0
  → read_average 包含 0，平均值被拉低
    → raw_weight 变成巨大负数
      → 滤波器输出异常
        → 重量事件不再正常触发
          → feed_task 收不到有效事件 → 超时/异常
```

### 🟡 Bug 2：超时返回的 0 污染平均值

**位置：** `hx711.c` → `hx711_read_average()`

```c
// 原始代码
long sum = 0;
for (int i = 0; i < times; i++) {
    sum += hx711_read();  // ← 超时返回的 0 也被累加
    vTaskDelay(pdMS_TO_TICKS(1));
}
return sum / times;
```

**问题：** 10 次采样中有 1 次超时返回 0，平均值就会被拉低约 10%。如果多次超时，读数完全失真。

### 🟠 Bug 3：feed_task 未清空队列旧事件

**位置：** `mqtt_protocol.c` → `feed_task()`

**问题：** 队列是全局共享的，猫吃饭产生的重量变化事件会残留在队列中。第二次喂食启动时，这些旧事件会被当作"投喂增量"消费掉，导致出粮量计算错误。

---

## 三、修复方案

### 修复 1：新增 `hx711_reset()` 函数

超时后连续发送 30 个时钟脉冲，强制复位 HX711 到就绪状态：

```c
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
```

在 `hx711_read()` 超时时调用：

```c
if (++timeout > 100000) {
    ESP_LOGE(TAG, "HX711 read timeout, resetting...");
    hx711_reset();  // ← 复位芯片
    return 0;
}
```

### 修复 2：`read_average` 跳过无效读数

```c
long hx711_read_average(int times)
{
    long sum = 0;
    int valid = 0;
    for (int i = 0; i < times; i++) {
        long val = hx711_read();
        if (val != 0) {       // ← 跳过超时返回的 0
            sum += val;
            valid++;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return valid > 0 ? sum / valid : 0;
}
```

### 修复 3：队列扩容 5 → 10

```c
weight_queue = xQueueCreate(10, sizeof(float));  // 原来是 5
```

### 修复 4：feed_task 启动前清空队列

```c
// 清空队列中的旧事件，只关心投喂后的增量
{
    float dummy;
    while (xQueueReceive(weight_queue, &dummy, 0) == pdTRUE) {
        ESP_LOGI(TAG, "丢弃旧重量事件: %.1f g", dummy);
    }
}
```

---

## 四、修改文件清单

| 文件 | 修改内容 |
|------|----------|
| `main/BSP/hx711.c` | 新增 `hx711_reset()`；超时时调用复位；`read_average` 跳过 0 值；队列 5→10 |
| `main/IOT/mqtt_protocol.c` | `feed_task` 启动前清空队列旧事件 |

---

## 五、验证方法

1. 烧录固件后打开串口日志
2. 第一次喂食 → 观察是否正常出粮
3. 手动从碗中取走部分食物（模拟猫吃饭）
4. 第二次喂食 → 观察是否正常出粮
5. 关注日志中是否出现 `HX711 read timeout, resetting...`：
   - **不出现** → 问题解决
   - **偶尔出现** → 正常，复位机制生效，不影响功能
   - **频繁出现** → 硬件问题，需检查 HX711 接线（SCK/DT 走线长度、是否靠近电机/舵机干扰源）
