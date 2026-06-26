#ifndef WEBSOCKET_VIDEO_H
#define WEBSOCKET_VIDEO_H

#include "esp_err.h"
#include "stdbool.h"

esp_err_t websocket_video_start(void);
void websocket_video_send_frame(const uint8_t *data, size_t len);
bool websocket_video_is_connected(void);

#endif