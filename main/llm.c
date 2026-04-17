#include "llm.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "events.h"
#include "phrase_buffer.h"
#include "secrets.h"
#include "tts.h"

static const char *TAG = "LLM";

#ifndef OPENAI_LLM_MODEL
#define OPENAI_LLM_MODEL "gpt-4.1-mini"
#endif

#ifndef OPENAI_ASSISTANT_INSTRUCTIONS
#define OPENAI_ASSISTANT_INSTRUCTIONS "You are a concise, upbeat home voice assistant. Keep replies short and natural for speech."
#endif

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} http_text_buf_t;

static void http_text_buf_free(http_text_buf_t *buf)
{
    if (!buf) {
        return;
    }

    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

static bool http_text_buf_append(http_text_buf_t *buf, const char *data, size_t len)
{
    if (!buf || !data || len == 0) {
        return true;
    }

    size_t need = buf->len + len + 1;
    if (need > buf->cap) {
        size_t new_cap = buf->cap ? buf->cap * 2 : 1024;
        while (new_cap < need) {
            new_cap *= 2;
        }

        char *tmp = (char *)realloc(buf->data, new_cap);
        if (!tmp) {
            return false;
        }

        buf->data = tmp;
        buf->cap = new_cap;
    }

    memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    buf->data[buf->len] = '\0';
    return true;
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_text_buf_t *buf = (http_text_buf_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && buf && evt->data && evt->data_len > 0) {
        if (!http_text_buf_append(buf, (const char *)evt->data, (size_t)evt->data_len)) {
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

static bool extract_output_text(const char *json, char *out, size_t out_sz)
{
    if (!json || !out || out_sz == 0) {
        return false;
    }

    const char *needle = "\"output_text\":\"";
    const char *start = strstr(json, needle);
    if (!start) {
        needle = "\"text\":\"";
        start = strstr(json, needle);
        if (!start) {
            return false;
        }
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

static esp_err_t openai_generate_response(const char *prompt, char *out, size_t out_sz)
{
    char *escaped_prompt = json_escape(prompt);
    char *escaped_instr = json_escape(OPENAI_ASSISTANT_INSTRUCTIONS);
    if (!escaped_prompt || !escaped_instr) {
        free(escaped_prompt);
        free(escaped_instr);
        return ESP_ERR_NO_MEM;
    }

    char body[1536];
    snprintf(body, sizeof(body),
             "{\"model\":\"%s\",\"instructions\":\"%s\",\"input\":\"%s\",\"stream\":false}",
             OPENAI_LLM_MODEL, escaped_instr, escaped_prompt);

    free(escaped_prompt);
    free(escaped_instr);

    http_text_buf_t response = {0};
    esp_http_client_config_t cfg = {
        .url = "https://api.openai.com/v1/responses",
        .method = HTTP_METHOD_POST,
        .event_handler = http_event_handler,
        .user_data = &response,
        .timeout_ms = 30000,
        .buffer_size = 2048,
    };

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        return ESP_FAIL;
    }

    char auth_header[256];
    snprintf(auth_header, sizeof(auth_header), "Bearer %s", OPENAI_API_KEY);
    esp_http_client_set_header(client, "Authorization", auth_header);
    esp_http_client_set_header(client, "Content-Type", "application/json");

    esp_http_client_set_post_field(client, body, (int)strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        if (!extract_output_text(response.data ? response.data : "", out, out_sz)) {
            err = ESP_FAIL;
        }
    }

    esp_http_client_cleanup(client);
    http_text_buf_free(&response);
    return err;
}

void llm_task(void *arg)
{
    (void)arg;

    phrase_t phrase;
    char assistant_reply[PHRASE_MAX_LEN] = {0};

    while (1) {
        if (!phrase_buffer_pop(&phrase)) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        ESP_LOGI(TAG, "User said: %s", phrase.text);
        event_set(EVT_ASSISTANT_BUSY);

        if (openai_generate_response(phrase.text, assistant_reply, sizeof(assistant_reply)) == ESP_OK && assistant_reply[0] != '\0') {
            ESP_LOGI(TAG, "Assistant reply: %s", assistant_reply);
            tts_speak_text(assistant_reply);
        } else {
            ESP_LOGW(TAG, "OpenAI response failed");
        }

        event_clear(EVT_ASSISTANT_BUSY);
        assistant_reply[0] = '\0';
    }
}
