#include "camera_handler.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "CAM_HANDLER";

#define PART_BOUNDARY "123456789000000000000987654321"
static const char* _STREAM_CONTENT_TYPE = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char* _STREAM_BOUNDARY = "\r\n--" PART_BOUNDARY "\r\n";
static const char* _STREAM_PART = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

esp_err_t init_camera() {
    camera_config_t config = {
        .ledc_channel = LEDC_CHANNEL_0,
        .ledc_timer = LEDC_TIMER_0,
        
        // Пины данных (обычно фиксированы на S3-CAM)
        .pin_d0 = 11, .pin_d1 = 9, .pin_d2 = 8, .pin_d3 = 10,
        .pin_d4 = 12, .pin_d5 = 18, .pin_d6 = 17, .pin_d7 = 16,
        
        // Управляющие пины (жестко прописаны числами)
        .pin_xclk = 15,
        .pin_pclk = 13,
        .pin_vsync = 6,
        .pin_href = 7,
        .pin_sccb_sda = 4,
        .pin_sccb_scl = 5,
        
        .pin_pwdn = -1, 
        .pin_reset = -1,
        
        .xclk_freq_hz = 20000000,
        .pixel_format = PIXFORMAT_JPEG,
        .frame_size = FRAMESIZE_VGA,     // 640x480
        .jpeg_quality = 12,               // 0-63 (меньше - лучше качество)
        .fb_count = 2,                    // Двойной буфер для плавности
        .fb_location = CAMERA_FB_IN_PSRAM, // Магия N16R8
        .grab_mode = CAMERA_GRAB_LATEST
    };

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Camera init failed with error 0x%x", err);
        return err;
    }
    
    // Настройки сенсора
    sensor_t * s = esp_camera_sensor_get();
    if (s) {
        s->set_vflip(s, 1);   // Переворот по вертикали
        s->set_hmirror(s, 0); // Зеркалирование
    }
    
    ESP_LOGI(TAG, "Camera Initialized successfully");
    return ESP_OK;
}

esp_err_t stream_handler(httpd_req_t *req) {
    camera_fb_t * fb = NULL;
    esp_err_t res = ESP_OK;
    char part_buf[64];

    res = httpd_resp_set_type(req, _STREAM_CONTENT_TYPE);
    if(res != ESP_OK) return res;

    while(true) {
        fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGE(TAG, "Camera capture failed");
            res = ESP_FAIL;
        } else {
            // Отправляем границу кадра
            res = httpd_resp_send_chunk(req, _STREAM_BOUNDARY, strlen(_STREAM_BOUNDARY));
            
            if(res == ESP_OK) {
                // Формируем заголовок части (типа JPEG и длина)
                size_t hlen = snprintf(part_buf, 64, _STREAM_PART, fb->len);
                res = httpd_resp_send_chunk(req, part_buf, hlen);
            }
            
            if(res == ESP_OK) {
                // Отправляем само изображение
                res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
            }
            
            esp_camera_fb_return(fb);
            fb = NULL;
        }

        if(res != ESP_OK) break;
    }
    return res;
}
