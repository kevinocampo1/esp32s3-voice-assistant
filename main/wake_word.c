#include "wake_word.h"

#include <stdlib.h>
#include <string.h>

#include "driver/i2s_std.h"
#include "esp_afe_sr_iface.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "model_path.h"

#include "events.h"
#include "stt.h"

extern const esp_afe_sr_iface_t *esp_afe_handle_from_config(afe_config_t *afe_config);

static const char *TAG = "WAKE_WORD";

// Adjust these pins to match your board / codec wiring.
#ifndef VOICE_I2S_BCLK_GPIO
#define VOICE_I2S_BCLK_GPIO 4
#endif
#ifndef VOICE_I2S_WS_GPIO
#define VOICE_I2S_WS_GPIO 5
#endif
#ifndef VOICE_I2S_DIN_GPIO
#define VOICE_I2S_DIN_GPIO 6
#endif

#define WAKE_SESSION_TIMEOUT_US (8LL * 1000LL * 1000LL)
#define PCM_STREAM_SIZE (32 * 1024)

static i2s_chan_handle_t s_rx_chan = NULL;
static esp_afe_sr_iface_t *s_afe_handle = NULL;
static esp_afe_sr_data_t *s_afe_data = NULL;
static StreamBufferHandle_t s_pcm_stream = NULL;
static volatile bool s_session_active = false;
static volatile int64_t s_session_deadline_us = 0;

static void i2s_mic_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &s_rx_chan));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = VOICE_I2S_BCLK_GPIO,
            .ws = VOICE_I2S_WS_GPIO,
            .dout = I2S_GPIO_UNUSED,
            .din = VOICE_I2S_DIN_GPIO,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx_chan, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_rx_chan));
}

static void wake_session_begin(void)
{
    s_session_active = true;
    s_session_deadline_us = esp_timer_get_time() + WAKE_SESSION_TIMEOUT_US;
    if (s_pcm_stream) {
        xStreamBufferReset(s_pcm_stream);
    }
    event_set(EVT_USER_SPEAKING | EVT_WAKE_DETECTED);
    stt_start_stream();
    ESP_LOGI(TAG, "Wake session started");
}

void wake_word_start_session(void)
{
    wake_session_begin();
}

void wake_word_stop_session(void)
{
    s_session_active = false;
    s_session_deadline_us = 0;
    event_clear(EVT_USER_SPEAKING | EVT_WAKE_DETECTED);
    ESP_LOGI(TAG, "Wake session stopped");
}

bool wake_word_session_active(void)
{
    return s_session_active;
}

size_t wake_word_read_pcm(uint8_t *dst, size_t max_bytes, TickType_t ticks_to_wait)
{
    if (!s_pcm_stream || !dst || max_bytes == 0) {
        return 0;
    }
    return xStreamBufferReceive(s_pcm_stream, dst, max_bytes, ticks_to_wait);
}

static void wake_task(void *arg)
{
    const int feed_samples = s_afe_handle->get_feed_chunksize(s_afe_data);
    const int feed_channels = s_afe_handle->get_feed_channel_num(s_afe_data);
    const size_t frame_samples = (size_t)feed_samples * (size_t)feed_channels;
    const size_t frame_bytes = frame_samples * sizeof(int16_t);

    int16_t *frame = (int16_t *)calloc(frame_samples, sizeof(int16_t));
    if (!frame) {
        ESP_LOGE(TAG, "Unable to allocate mic frame buffer");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "AFE ready: feed_samples=%d feed_channels=%d", feed_samples, feed_channels);
    s_afe_handle->print_pipeline(s_afe_data);

    while (1) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(s_rx_chan, frame, frame_bytes, &bytes_read, portMAX_DELAY);
        if (err != ESP_OK || bytes_read == 0) {
            continue;
        }

        s_afe_handle->feed(s_afe_data, frame);
        afe_fetch_result_t *res = s_afe_handle->fetch_with_delay(s_afe_data, 0);
        if (!res || res->ret_value != ESP_OK) {
            continue;
        }

        if (res->wakeup_state == WAKENET_DETECTED || res->wakeup_state == WAKENET_CHANNEL_VERIFIED) {
            if (!s_session_active) {
                ESP_LOGI(TAG, "Wake word detected (model=%d, word=%d)", res->wakenet_model_index, res->wake_word_index);
                wake_session_begin();
            }
        }

        if (s_session_active) {
            int64_t now_us = esp_timer_get_time();
            if (now_us > s_session_deadline_us) {
                wake_word_stop_session();
                continue;
            }

            size_t pushed = xStreamBufferSend(s_pcm_stream, (const void *)frame, bytes_read, 0);
            if (pushed < bytes_read) {
                ESP_LOGW(TAG, "PCM stream overflow (%u/%u bytes)", (unsigned)pushed, (unsigned)bytes_read);
            }
        }
    }
}

void wake_word_init(void)
{
    ESP_LOGI(TAG, "Initializing mic + AFE");

    if (!s_pcm_stream) {
        s_pcm_stream = xStreamBufferCreate(PCM_STREAM_SIZE, 1);
    }
    if (!s_pcm_stream) {
        ESP_LOGE(TAG, "Failed to allocate PCM stream buffer");
        return;
    }

    i2s_mic_init();

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) {
        ESP_LOGE(TAG, "Failed to load speech models from partition 'model'");
        return;
    }

    afe_config_t *afe_config = afe_config_init("MMNR", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
    if (!afe_config) {
        ESP_LOGE(TAG, "AFE config init failed");
        esp_srmodel_deinit(models);
        return;
    }

    afe_config->afe_ringbuf_size = 8;
    afe_config->memory_alloc_mode = AFE_MEMORY_ALLOC_INTERNAL_PSRAM_BALANCE;
    afe_config->fixed_output_channel = true;
    afe_config->fixed_first_channel = true;
    afe_config->output_playback_channel = false;

    s_afe_handle = esp_afe_handle_from_config(afe_config);
    if (!s_afe_handle) {
        ESP_LOGE(TAG, "Failed to get AFE handle");
        afe_config_free(afe_config);
        esp_srmodel_deinit(models);
        return;
    }

    s_afe_data = s_afe_handle->create_from_config(afe_config);
    afe_config_free(afe_config);
    esp_srmodel_deinit(models);

    if (!s_afe_data) {
        ESP_LOGE(TAG, "Failed to create AFE instance");
        return;
    }

    xTaskCreate(wake_task, "wake_task", 6144, NULL, 6, NULL);
}

bool wake_word_detected(void)
{
    return event_check(EVT_WAKE_DETECTED);
}
