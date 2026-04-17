// wake_word.c
#include "wake_word.h"
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "driver/i2s_std.h"

#include "esp_afe_sr_iface.h"
#include "esp_sr_models.h"

// 🔗 connect to your STT system
#include "stt.h"

static const char *TAG = "WAKE_WORD";

// I2S config (adjust pins if needed)
#define I2S_SAMPLE_RATE     16000
#define I2S_BCLK            4
#define I2S_WS              5
#define I2S_DIN             6

static i2s_chan_handle_t rx_handle = NULL;

// AFE
static esp_afe_sr_iface_t *afe_handle = NULL;
static esp_afe_sr_data_t *afe_data = NULL;

static bool wake_detected_flag = false;

static void i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    i2s_new_channel(&chan_cfg, NULL, &rx_handle);

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(I2S_SAMPLE_RATE),
        .slot_cfg = I2S_STD_MSB_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = I2S_BCLK,
            .ws   = I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = I2S_DIN,
        },
    };

    i2s_channel_init_std_mode(rx_handle, &std_cfg);
    i2s_channel_enable(rx_handle);
}

static void afe_task(void *arg)
{
    int16_t audio_buffer[160]; // 10ms @ 16kHz
    size_t bytes_read = 0;

    while (1) {
        i2s_channel_read(rx_handle, audio_buffer, sizeof(audio_buffer), &bytes_read, portMAX_DELAY);

        afe_handle->feed(afe_data, audio_buffer);

        afe_fetch_result_t *res = afe_handle->fetch(afe_data);

        if (res && res->ret_value == ESP_OK) {
            if (res->wakeup_state == WAKENET_DETECTED) {
                ESP_LOGI(TAG, "Wake word detected!");
                wake_detected_flag = true;

                // 🔥 trigger STT pipeline immediately
                stt_start_stream();
            }
        }
    }
}

void wake_word_init(void)
{
    ESP_LOGI(TAG, "Initializing I2S + AFE");

    i2s_init();

    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) {
        ESP_LOGE(TAG, "Model load failed");
        return;
    }

    afe_config_t *afe_config = afe_config_init("MMNR", models, SR_MODE_LOW_COST);

    afe_handle = esp_afe_handle_from_config(afe_config);
    afe_data = afe_handle->create_from_config(afe_config);

    if (!afe_data) {
        ESP_LOGE(TAG, "AFE init failed");
        return;
    }

    xTaskCreate(afe_task, "afe_task", 4096, NULL, 5, NULL);
}

bool wake_word_detected(void)
{
    if (wake_detected_flag) {
        wake_detected_flag = false;
        return true;
    }
    return false;
}