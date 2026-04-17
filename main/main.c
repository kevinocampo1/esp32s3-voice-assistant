#include "wifi.h"
#include "wake_word.h"
#include "stt.h"
#include "llm.h"
#include "tts.h"
#include "phrase_buffer.h"
#include "audio_playback.h"
#include "events.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "MAIN";

void app_main(void)
{
    ESP_LOGI(TAG, "Starting Voice Assistant");

    event_init();
    wifi_init();
    audio_playback_init();
    phrase_buffer_init();
    wake_word_init();

    xTaskCreate(stt_task, "stt_task", 8192, NULL, 5, NULL);
    xTaskCreate(llm_task, "llm_task", 8192, NULL, 5, NULL);
    xTaskCreate(tts_task, "tts_task", 2048, NULL, 1, NULL);

    ESP_LOGI(TAG, "Jarvis mode online: wake word -> STT -> LLM -> TTS");
}
