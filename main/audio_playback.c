#include "audio_playback.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "events.h"

static const char *TAG = "AUDIO";

// Adjust these pins to match your board / codec wiring.
#ifndef VOICE_I2S_BCLK_GPIO
#define VOICE_I2S_BCLK_GPIO 4
#endif
#ifndef VOICE_I2S_WS_GPIO
#define VOICE_I2S_WS_GPIO 5
#endif
#ifndef VOICE_I2S_DOUT_GPIO
#define VOICE_I2S_DOUT_GPIO 7
#endif

#define PLAYBACK_SAMPLE_RATE 16000

static i2s_chan_handle_t s_tx_chan = NULL;
static bool s_initialized = false;

static void audio_i2s_init(void)
{
    if (s_initialized) {
        return;
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx_chan, NULL));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PLAYBACK_SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = VOICE_I2S_BCLK_GPIO,
            .ws = VOICE_I2S_WS_GPIO,
            .dout = VOICE_I2S_DOUT_GPIO,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
    s_initialized = true;
}

static const uint8_t *wav_find_pcm_payload(const uint8_t *data, size_t len, size_t *pcm_len)
{
    if (!data || len < 44) {
        return NULL;
    }

    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        *pcm_len = len;
        return data;
    }

    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint8_t *chunk = data + pos;
        uint32_t chunk_size = (uint32_t)chunk[4] | ((uint32_t)chunk[5] << 8) | ((uint32_t)chunk[6] << 16) | ((uint32_t)chunk[7] << 24);
        if (memcmp(chunk, "data", 4) == 0) {
            size_t start = pos + 8;
            if (start > len) {
                return NULL;
            }
            if (start + chunk_size > len) {
                chunk_size = (uint32_t)(len - start);
            }
            *pcm_len = chunk_size;
            return data + start;
        }
        pos += 8 + chunk_size;
    }

    return NULL;
}

void audio_playback_init(void)
{
    audio_i2s_init();
    ESP_LOGI(TAG, "I2S playback ready");
}

void audio_playback_enqueue(const uint8_t *data, size_t len)
{
    if (!data || len == 0) {
        return;
    }

    if (event_check(EVT_USER_SPEAKING)) {
        audio_playback_stop();
        return;
    }

    if (!s_initialized) {
        audio_i2s_init();
    }

    size_t pcm_len = 0;
    const uint8_t *pcm = wav_find_pcm_payload(data, len, &pcm_len);
    if (!pcm || pcm_len == 0) {
        ESP_LOGW(TAG, "Playback payload not recognized as WAV/PCM");
        return;
    }

    event_set(EVT_PLAYBACK_BUSY);

    size_t written = 0;
    while (written < pcm_len) {
        size_t chunk = pcm_len - written;
        if (chunk > 1024) {
            chunk = 1024;
        }

        size_t out = 0;
        ESP_ERROR_CHECK(i2s_channel_write(s_tx_chan, pcm + written, chunk, &out, portMAX_DELAY));
        written += out;
    }

    event_clear(EVT_PLAYBACK_BUSY);
    ESP_LOGI(TAG, "Played %u bytes of audio", (unsigned)pcm_len);
}

void audio_playback_stop(void)
{
    if (!s_initialized || !s_tx_chan) {
        return;
    }

    ESP_LOGI(TAG, "Audio playback interrupted");
    ESP_ERROR_CHECK(i2s_channel_disable(s_tx_chan));
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_chan));
    event_clear(EVT_PLAYBACK_BUSY);
}
