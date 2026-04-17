#include "wifi.h"
#include "wake_word.h"
#include "stt.h"
#include "llm.h"
#include "tts.h"
#include "phrase_buffer.h"
#include "events.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "MAIN";

void app_main(void)
{
    ESP_LOGI(TAG, "Starting Voice Assistant");

    wifi_init();           // connect to Wi-Fi
    wake_word_init();      // ESP-SR wake word
    phrase_buffer_init();  // init incremental phrase buffer

    xTaskCreate(stt_task, "stt_task", 4096, NULL, 5, NULL);
    xTaskCreate(llm_task, "llm_task", 8192, NULL, 5, NULL);
    xTaskCreate(tts_task, "tts_task", 8192, NULL, 5, NULL);

    while(1) {
        if(wake_word_detected()) {
            ESP_LOGI(TAG, "Wake word detected!");
            stt_start_stream();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}