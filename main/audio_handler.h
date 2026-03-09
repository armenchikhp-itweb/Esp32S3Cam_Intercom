#ifndef AUDIO_HANDLER_H
#define AUDIO_HANDLER_H

#include "esp_http_server.h"
#include "esp_err.h"

// Функции, которые вызываются из main.c
esp_err_t init_audio(void);
void mic_task(void *p);
esp_err_t ws_handler(httpd_req_t *req);

#endif
