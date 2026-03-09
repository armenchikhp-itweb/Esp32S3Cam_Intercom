#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_http_server.h"
#include "audio_handler.h"

static const char *TAG = "AUDIO_HARD";

// Твои проверенные пины
#define MIC_WS    1
#define MIC_SCK   2
#define MIC_DIN   42
#define SPK_DOUT  39
#define SPK_BCLK  40
#define SPK_LRCK  41
#define SAMPLE_RATE 16000

static i2s_chan_handle_t tx_handle = NULL;
static i2s_chan_handle_t rx_handle = NULL;

extern int ws_fd;
extern httpd_handle_t server;

esp_err_t init_audio() {
    // 1. МИКРОФОН (I2S_NUM_0) - Оставляем как есть (он работал хорошо)
    i2s_chan_config_t m_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    i2s_new_channel(&m_chan_cfg, NULL, &rx_handle);
    i2s_std_config_t m_std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .bclk = MIC_SCK, .ws = MIC_WS, .din = MIC_DIN, .mclk = -1 }
    };
    m_std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    i2s_channel_init_std_mode(rx_handle, &m_std_cfg);

    // 2. ДИНАМИК (I2S_NUM_1) - ВОЗВРАЩАЕМ ГРОМКИЙ РЕЖИМ
    i2s_chan_config_t s_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    i2s_new_channel(&s_chan_cfg, &tx_handle, NULL);

	// В init_audio для динамика (I2S_NUM_1)
	i2s_std_config_t s_std = { 
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
		// Именно Philips 16-bit Mono чаще всего заводился у тебя громко
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
		.gpio_cfg = { .bclk = 40, .ws = 41, .dout = 39, .mclk = -1 } 
	};
	s_std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT; // Попробуй LEFT, если будет тишина - поменяй на BOTH
	i2s_channel_init_std_mode(tx_handle, &s_std);

    // 3. ВКЛЮЧАЕМ КАНАЛЫ
    i2s_channel_enable(rx_handle);
    i2s_channel_enable(tx_handle);

    ESP_LOGI(TAG, "Audio HARDWARE OK (Mic: Mono, Spk: Stereo)");
    return ESP_OK;
}


// Обработчик WebSocket (Браузер -> ESP32)
esp_err_t ws_handler(httpd_req_t *req) {
	if (req->method == HTTP_GET) {
			// ПЕРЕД ТЕМ КАК ЗАПИСАТЬ НОВЫЙ, МОЖНО ВЫВЕСТИ СТАРЫЙ ДЛЯ ТЕСТА
			ESP_LOGI(TAG, "Старый сокет был: %d, Новый будет: %d", ws_fd, httpd_req_to_sockfd(req));
			
			ws_fd = httpd_req_to_sockfd(req); // Теперь mic_task шлет только в новый
			return ESP_OK;
	}

    httpd_ws_frame_t ws_pkt;
    uint8_t *buf = NULL;
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));

    // 1. Сначала узнаем длину пакета
    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 0);
    if (ret != ESP_OK) return ret;

    if (ws_pkt.len > 0) {
        buf = calloc(1, ws_pkt.len + 1);
        if (!buf) return ESP_ERR_NO_MEM;
        ws_pkt.payload = buf;

        // 2. Читаем данные (драйвер сам снимет маску!)
        ret = httpd_ws_recv_frame(req, &ws_pkt, ws_pkt.len);
			if (ret == ESP_OK && ws_pkt.type == HTTPD_WS_TYPE_BINARY) {
				int16_t *samples = (int16_t *)ws_pkt.payload;
				
				// НИКАКИХ СДВИГОВ (>> 2), шлем как есть 100% громкости
				
				size_t bw = 0;
				esp_err_t write_res = i2s_channel_write(tx_handle, samples, ws_pkt.len, &bw, 100);

				// Лог для проверки
				static int dbg_cnt = 0;
				if (dbg_cnt++ % 20 == 0) {
					printf("I2S Out: %d bytes, Status: %d\n", (int)bw, (int)write_res);
				}
			}

        free(buf);
    }
    return ret;
}

// Задача микрофона (ESP32 -> Браузер)
void mic_task(void *pvParameters) {
    // 1. Объявляем переменные (то, чего не хватало!)
    const size_t BUF_S = 512;
    int32_t *raw = malloc(BUF_S * 4);
    int16_t *out = malloc(BUF_S * 2);
    size_t br;

    // Проверка памяти
    if (raw == NULL || out == NULL) {
        ESP_LOGE("AUDIO", "Не удалось выделить память в PSRAM!");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI("AUDIO", "Задача микрофона запущена");

    while (1) {
        // Читаем звук (без лишних задержек!)
        if (i2s_channel_read(rx_handle, raw, BUF_S * 4, &br, portMAX_DELAY) == ESP_OK) {
            
            if (ws_fd != -1 && server != NULL) {
                int count = br / 4;
                for (int i = 0; i < count; i++) {
                    // Твой проверенный сдвиг битов
                    out[i] = (int16_t)(raw[i] >> 14);
                }

                // Готовим пакет для WebSocket
                httpd_ws_frame_t ws_pkt = {
                    .payload = (uint8_t*)out,
                    .len = count * 2,
                    .type = HTTPD_WS_TYPE_BINARY
                };
                
                // Шлем в браузер асинхронно
                if (httpd_ws_send_frame_async(server, ws_fd, &ws_pkt) != ESP_OK) {
                    // Если не ушло (браузер закрыл вкладку), обнуляем сокет
                    ws_fd = -1; 
                }
            }
        }
        // ВАЖНО: Никаких vTaskDelay здесь не нужно, i2s_channel_read сам ждет данные
    }
}


