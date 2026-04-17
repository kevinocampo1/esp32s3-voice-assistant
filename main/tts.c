#include "tts.h"
#include "phrase_buffer.h"
#include "audio_playback.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char* TAG = "TTS";

void tts_task(void* arg)
{
    phrase_t phrase;
    while(1) {
        if(phrase_buffer_pop(&phrase)) {
            // Stream phrase text to TTS
            uint8_t* audio_data = NULL;
            size_t audio_len = 0;
            tts_api_stream(phrase.text, &audio_data, &audio_len, NULL);
            audio_playback_enqueue(audio_data, audio_len);
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void tts_api_stream(const char* text, uint8_t** audio_data, size_t* audio_len, void* prosody)
{
    // Implement your TTS streaming here (e.g., Coqui TTS)
    *audio_data = NULL;
    *audio_len = 0;
}