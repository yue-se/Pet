#include "camera_driver.h"
#include "esp_log.h"
#include <string.h>

#define MJPEG_BOUND "frame"
#define FRAME_DELAY_MS 100
static const char* TAG = "CAM";

esp_err_t camera_init(void)
{
    camera_config_t cam_cfg = {
        .pin_pwdn=PWDN_GPIO_NUM,
        .pin_reset=RESET_GPIO_NUM,
        .pin_xclk=XCLK_GPIO_NUM,
        .pin_sscb_sda=SIOD_GPIO_NUM,
        .pin_sscb_scl=SIOC_GPIO_NUM,
        .pin_d7=Y9_GPIO_NUM,
        .pin_d6=Y8_GPIO_NUM,
        .pin_d5=Y7_GPIO_NUM,
        .pin_d4=Y6_GPIO_NUM,
        .pin_d3=Y5_GPIO_NUM,
        .pin_d2=Y4_GPIO_NUM,
        .pin_d1=Y3_GPIO_NUM,
        .pin_d0=Y2_GPIO_NUM,
        .pin_vsync=VSYNC_GPIO_NUM,
        .pin_href=HREF_GPIO_NUM,
        .pin_pclk=PCLK_GPIO_NUM,

        .xclk_freq_hz = 10000000,
        .fb_location = CAMERA_FB_IN_DRAM,
        .pixel_format = PIXFORMAT_JPEG,
        .frame_size = FRAMESIZE_QVGA,
        .jpeg_quality = 20,
        .fb_count = 1,
        .grab_mode = CAMERA_GRAB_WHEN_EMPTY,
    };

    esp_err_t ret = esp_camera_init(&cam_cfg);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "Camera init OK");
    }else{
        ESP_LOGE(TAG,"摄像头初始化失败:%s",esp_err_to_name(ret));
    }
    return ret;
}

esp_err_t http_index_handler(httpd_req_t *req)
{
    const char html[] = "<html><body><img src=\"/stream\" width=\"320\"></body></html>";
    httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

//修复流式传输：不在handler内部永久while，改用httpd长连接机制
esp_err_t http_stream_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
    esp_err_t ret = ESP_OK;

    // 无限循环推流，发送失败自动退出（客户端断开）
    while(1)
    {
        // 获取一帧摄像头数据
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        // 拼接MJPEG流头部
        char part_buf[128];
        snprintf(part_buf, sizeof(part_buf),
                "\r\n--frame\r\n"
                "Content-Type: image/jpeg\r\n"
                "Content-Length: %u\r\n\r\n",
                (unsigned int)fb->len);

        // 发送头部，失败则退出
        ret = httpd_resp_send_chunk(req, part_buf, strlen(part_buf));
        if(ret != ESP_OK){
            esp_camera_fb_return(fb);
            break;
        }

        // 发送图片数据，失败则退出
        ret = httpd_resp_send_chunk(req, (char*)fb->buf, fb->len);
        esp_camera_fb_return(fb);
        if(ret != ESP_OK) break;

        // 控制帧率
        vTaskDelay(pdMS_TO_TICKS(FRAME_DELAY_MS));
    }

    // 结束分片传输
    httpd_resp_send_chunk(req, NULL, 0);
    return ret;
}

void set_camera_power(bool on) {
    static bool camera_on = true;
    if (on == camera_on) return;
    if (on) {
        esp_err_t ret = camera_init();
        if (ret == ESP_OK) camera_on = true;
    } else {
        esp_camera_deinit();
        camera_on = false;
    }
}
