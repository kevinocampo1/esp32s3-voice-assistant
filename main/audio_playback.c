#include "audio_playback.h"
#include "events.h"
#include "esp_log.h"

static const char* TAG = "AUDIO";

void audio_playback_init(void)
{
    ESP_LOGI(TAG, "I2S audio initialized (full-duplex)");
}

void audio_playback_enqueue(uint8_t* data, size_t len)
{
    if(event_check(EVT_USER_SPEAKING)) audio_playback_stop();
    ESP_LOGI(TAG, "Audio enqueued %d bytes", (int)len);
}

void audio_playback_stop(void)
{
    ESP_LOGI(TAG, "Audio stopped");
}