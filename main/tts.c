#include "tts.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio_playback.h"
#include "events.h"
#include "secrets.h"

static const char *TAG = "TTS";

#ifndef OPENAI_TTS_MODEL
#define OPENAI_TTS_MODEL "gpt-4o-mini-tts"
#endif

#ifndef OPENAI_TTS_VOICE
#define OPENAI_TTS_VOICE "marin"
#endif

#ifndef OPENAI_TTS_INSTRUCTIONS
#define OPENAI_TTS_INSTRUCTIONS "Speak clearly and warmly."
#endif

typedef struct {
    uint8_t *data;
    size_t len;
    size_t cap;
} http_bin_buf_t;

static void http_bin_buf_free(http_bin_buf_t *buf)
{
    if (!buf) {
        return;
    }

    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

static bool http_bin_buf_append(http_bin_buf_t *buf, const uint8_t *data, size_t len)
{
    if (!buf || !data || len == 0) {
        return true;
    }

    size_t need = buf->len + len;
    if (need > buf->cap) {
        size_t new_cap = buf->cap ? buf->cap * 2 : 4096;
        while (new_cap < need) {
            new_cap *= 2;
        }

        uint8_t *tmp = (uint8_t *)realloc(buf->data, new_cap);
        if (!tmp) {
            return false;
        }

        buf->data = tmp;
        buf->cap = new_cap;
    }

    memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    return true;
}

static esp_err_t tts_event_handler(esp_http_client_event_t *evt)
{
    http_bin_buf_t *buf = (http_bin_buf_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && buf && evt->data && evt->data_len > 0) {
        if (!http_bin_buf_append(buf, (const uint8_t *)evt->data, (size_t)evt->data_len)) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

static char *json_escape(const char *src)
{
    if (!src) {
        return NULL;
    }

    size_t len = 1;
    for (const char *p = src; *p; ++p) {
        switch (*p) {
            case '"':
            case '\\':
            case '\b':
            case '\f':
            case '\n':
            case '\r':
            case '\t':
                len += 2;
                break;
            default:
                len += 1;
                break;
        }
    }

    char *out = (char *)malloc(len);
    if (!out) {
        return NULL;
    }

    char *d = out;
    for (const char *p = src; *p; ++p) {
        switch (*p) {
            case '"': *d++ = '\\'; *d++ = '"'; break;
            case '\\': *d++ = '\\'; *d++ = '\\'; break;
            case '\b': *d++ = '\\'; *d++ = 'b'; break;
            case '\f': *d++ = '\\'; *d++ = 'f'; break;
            case '\n': *d++ = '\\'; *d++ = 'n'; break;
            case '\r': *d++ = '\\'; *d++ = 'r'; break;
            case '\t': *d++ = '\\'; *d++ = 't'; break;
            default: *d++ = *p; break;
        }
    }

    *d = '\0';
    return out;
}

static bool extract_wav_payload(const uint8_t *data, size_t len, const uint8_t **pcm, size_t *pcm_len)
{
    if (!data || !pcm || !pcm_len || len < 44) {
        return false;
    }

    if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        *pcm = data;
        *pcm_len = len;
        return true;
    }

    size_t pos = 12;
    while (pos + 8 <= len) {
        const uint8_t *chunk = data + pos;
        uint32_t chunk_size = (uint32_t)chunk[4] | ((uint32_t)chunk[5] << 8) | ((uint32_t)chunk[6] << 16) | ((uint32_t)chunk[7] << 24);
        if (memcmp(chunk, "data", 4) == 0) {
            size_t start = pos + 8;
            if (start > len) {
                return false;
            }
            if (start + chunk_size > len) {
                chunk_size = (uint32_t)(len - start);
            }
            *pcm = data + start;
            *pcm_len = chunk_size;
            return true;
        }
        pos += 8 + chunk_size;
    }

    return false;
}

void tts_speak_text(const char *text)
{
    if (!text || !*text) {
        return;
    }

    char *escaped = json_escape(text);
    if (!escaped) {
        ESP_LOGE(TAG, "Unable to escape TTS text");
        return;
    }

    char body[2048];
    snprintf(body, sizeof(body),
             "{\"model\":\"%s\",\"voice\":\"%s\",\"input\":\"%s\",\"instructions\":\"%s\",\"response_format\":\"wav\"}",
             OPENAI_TTS_MODEL, OPENAI_TTS_VOICE, escaped, OPENAI_TTS_INSTRUCTIONS);
    free(escaped);

    http_bin_buf_t audio = {0};
    esp_http_client_config_t cfg = {
        .url = "https://api.openai.com/v1/audio/speech",
        .method = HTTP_METHOD_POST,
        .event_handler = tts_event_handler,
        .user_data = &audio,
        .timeout_ms = 30000,
        .buffer_size = 2048,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGE(TAG, "Failed to init TTS HTTP client");
        return;
    }

    char auth_header[256];
    snprintf(auth_header, sizeof(auth_header), "Bearer %s", OPENAI_API_KEY);
    esp_http_client_set_header(client, "Authorization", auth_header);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, (int)strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK && audio.data && audio.len > 0) {
        const uint8_t *pcm = NULL;
        size_t pcm_len = 0;
        if (extract_wav_payload(audio.data, audio.len, &pcm, &pcm_len)) {
            audio_playback_enqueue(pcm, pcm_len);
        } else {
            ESP_LOGW(TAG, "TTS response was not a recognizable WAV payload");
        }
    } else {
        ESP_LOGE(TAG, "TTS request failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    http_bin_buf_free(&audio);
}

void tts_task(void *arg)
{
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
