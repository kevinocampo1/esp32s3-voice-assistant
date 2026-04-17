#include "llm.h"
#include "phrase_buffer.h"
#include "events.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "secrets.h"

static const char* TAG = "LLM";
static esp_websocket_client_handle_t client = NULL;

void llm_task(void* arg)
{
    phrase_t phrase;
    while(1) {
        if(phrase_buffer_pop(&phrase)) {
            ESP_LOGI(TAG, "Connecting to OpenAI Chat WebSocket...");

            static char auth_header[256];
            
            snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", OPENAI_API_KEY);            // Replace YOUR_OPENAI_KEY with your key
            esp_websocket_client_config_t cfg = {
                .uri = "wss://api.openai.com/v1/chat/completions/stream",
                .headers = auth_header,
            };
            client = esp_websocket_client_init(&cfg);
            
            esp_websocket_client_start(client);

            // Stream phrase to LLM
            char json_req[512];
            snprintf(json_req, sizeof(json_req),
                     "{\"model\": \"gpt-4o-mini\", \"stream\": true, \"messages\": [{\"role\": \"user\", \"content\": \"%s\"}]}",
                     phrase.text);
            esp_websocket_client_send_text(client, json_req, strlen(json_req), portMAX_DELAY);

            // Receive incremental tokens
            char msg[512];
            while(1) {
                int r = esp_websocket_client_receive(client, (uint8_t*)msg, sizeof(msg)-1, 50 / portTICK_PERIOD_MS);
                if(r > 0) {
                    msg[r] = 0;
                    phrase_buffer_push(msg); // push LLM output incrementally to phrase buffer for TTS
                } else {
                    break; // exit after stream ends
                }
            }

            esp_websocket_client_close(client, portMAX_DELAY);
            esp_websocket_client_destroy(client);
            client = NULL;
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}