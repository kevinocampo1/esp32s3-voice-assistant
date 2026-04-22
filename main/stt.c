#include "stt.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "events.h"
#include "phrase_buffer.h"
#include "secrets.h"
#include "wake_word.h"

static const char *TAG = "STT";
static esp_websocket_client_handle_t s_client = NULL;

typedef struct {
    bool connected;
    bool got_final;
    char final_text[PHRASE_MAX_LEN];
} stt_session_t;

static bool json_is_final(const char *json)
{
    return json && (strstr(json, "\"is_final\":true") || strstr(json, "\"speech_final\":true"));
}

static bool json_extract_string(const char *json, const char *needle, char *out, size_t out_sz)
{
    if (!json || !needle || !out || out_sz == 0) {
        return false;
    }

    const char *start = strstr(json, needle);
    if (!start) {
        return false;
    }

    start += strlen(needle);
    size_t i = 0;
    while (*start && *start != '"' && i + 1 < out_sz) {
        if (*start == '\\' && start[1] != '\0') {
            start++;
            switch (*start) {
                case 'n': out[i++] = '\n'; break;
                case 'r': out[i++] = '\r'; break;
                case 't': out[i++] = '\t'; break;
                case '"': out[i++] = '"'; break;
                case '\\': out[i++] = '\\'; break;
                default: out[i++] = *start; break;
            }
            start++;
            continue;
        }

        out[i++] = *start++;
    }

    out[i] = '\0';
    return i > 0;
}

static bool json_extract_transcript(const char *json, char *out, size_t out_sz)
{
    if (!json_is_final(json)) {
        return false;
    }

    if (json_extract_string(json, "\"transcript\":\"", out, out_sz)) {
        return true;
    }

    return json_extract_string(json, "\"text\":\"", out, out_sz);
}

static void websocket_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)base;
    stt_session_t *session = (stt_session_t *)handler_args;

    switch (event_id) {
        case WEBSOCKET_EVENT_CONNECTED:
            ESP_LOGI(TAG, "STT websocket connected");
            if (session) {
                session->connected = true;
            }
            break;

        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGI(TAG, "STT websocket disconnected");
            if (session) {
                session->connected = false;
            }
            break;

        case WEBSOCKET_EVENT_DATA: {
            esp_websocket_event_data_t *data = (esp_websocket_event_data_t *)event_data;
            if (!session || !data || !data->data_ptr || data->data_len <= 0) {
                break;
            }

            size_t copy_len = (size_t)data->data_len;
            if (copy_len >= 768) {
                copy_len = 767;
            }

            char msg[768];
            memcpy(msg, data->data_ptr, copy_len);
            msg[copy_len] = '\0';

            char transcript[PHRASE_MAX_LEN] = {0};
            if (json_extract_transcript(msg, transcript, sizeof(transcript))) {
                ESP_LOGI(TAG, "Final transcript: %s", transcript);
                strncpy(session->final_text, transcript, sizeof(session->final_text) - 1);
                session->final_text[sizeof(session->final_text) - 1] = '\0';
                session->got_final = true;
            }
            break;
        }

        case WEBSOCKET_EVENT_ERROR:
            ESP_LOGW(TAG, "STT websocket error");
            break;

        default:
            break;
    }
}

static esp_err_t stt_open_websocket(stt_session_t *session)
{
    char auth_header[256];
    snprintf(auth_header, sizeof(auth_header), "Authorization: Token %s", DEEPGRAM_API_KEY);

    static char headers[384];
    snprintf(headers, sizeof(headers),
             "%s\r\nContent-Type: audio/linear16",
             auth_header);

    esp_websocket_client_config_t cfg = {
        .uri = "wss://api.deepgram.com/v1/listen?encoding=linear16&sample_rate=16000&channels=1&interim_results=true&smart_format=true&punctuate=true",
        .headers = headers,
        .buffer_size = 2048,
        .user_context = session,
        .disable_auto_reconnect = true,
    };

    s_client = esp_websocket_client_init(&cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "Failed to init websocket client");
        return ESP_FAIL;
    }

    // ✅ Correct function for ESP-IDF 5.5.3
    esp_websocket_register_events(
        s_client,
        WEBSOCKET_EVENT_ANY,
        websocket_event_handler,
        session
    );

    return esp_websocket_client_start(s_client);
}

static void stt_close_websocket(void)
{
    if (!s_client) {
        return;
    }

    esp_websocket_client_stop(s_client);
    esp_websocket_client_destroy(s_client);
    s_client = NULL;
}

void stt_start_stream(void)
{
    event_set(EVT_USER_SPEAKING);
}

static void send_audio_loop(void)
{
    uint8_t pcm[1024];

    while (wake_word_session_active() && !event_check(EVT_ASSISTANT_BUSY)) {
        size_t got = wake_word_read_pcm(pcm, sizeof(pcm), pdMS_TO_TICKS(20));
        if (got > 0 && s_client && esp_websocket_client_is_connected(s_client)) {
            int written = esp_websocket_client_send_bin(s_client, (const char *)pcm, (int)got, portMAX_DELAY);
            if (written < 0) {
                ESP_LOGW(TAG, "Failed to send PCM chunk");
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void stt_task(void *arg)
{
    (void)arg;

    while (1) {
        if (!event_check(EVT_WIFI_CONNECTED) || !wake_word_session_active()) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        stt_session_t session = {0};
        esp_err_t err = stt_open_websocket(&session);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Unable to start STT websocket: %s", esp_err_to_name(err));
            stt_close_websocket();
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }

        for (int i = 0; i < 100 && !session.connected; ++i) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }

        if (!session.connected) {
            ESP_LOGW(TAG, "STT websocket did not connect");
            stt_close_websocket();
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        send_audio_loop();

        if (session.got_final && session.final_text[0] != '\0') {
            if (!phrase_buffer_push(session.final_text)) {
                ESP_LOGW(TAG, "Phrase buffer full, dropping transcript");
            }
        }

        stt_close_websocket();
        event_clear(EVT_USER_SPEAKING);
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}