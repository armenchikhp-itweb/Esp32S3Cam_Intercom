#ifndef CAMERA_HANDLER_H
#define CAMERA_HANDLER_H

#include "esp_camera.h"
#include "esp_http_server.h"

// Инициализация
esp_err_t init_camera();

// Обработчик HTTP запроса для видео-стрима
esp_err_t stream_handler(httpd_req_t *req);

#endif
