#include "stt.h"
#include "phrase_buffer.h"
#include "events.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "secrets.h"

static const char* TAG = "STT";
static esp_websocket_client_handle_t client = NULL;

void stt_task(void* arg)
{
    while(1) {
        if(event_check(EVT_USER_SPEAKING)) {
            ESP_LOGI(TAG, "Connecting to Deepgram STT WebSocket...");

            static char auth_header[256];

            snprintf(auth_header, sizeof(auth_header), "Authorization: Token %s", DEEPGRAM_API_KEY);
            esp_websocket_client_config_t cfg = {
                .uri = "wss://api.deepgram.com/v1/listen?encoding=linear16&sample_rate=16000",
                .headers = auth_header,
            };
            client = esp_websocket_client_init(&cfg);
            
            esp_websocket_client_start(client);

            while(event_check(EVT_USER_SPEAKING)) {
                // Capture microphone PCM
                int16_t pcm[1600]; // 100ms @16kHz
                size_t len = audio_capture(pcm, 1600); // implement audio_capture
                if(len > 0)
                    esp_websocket_client_send_bin(client, (char*)pcm, len*2, portMAX_DELAY);

                // Check for Deepgram messages
                char msg[512];
                int r = esp_websocket_client_receive(client, (uint8_t*)msg, sizeof(msg)-1, 50 / portTICK_PERIOD_MS);
                if(r > 0) {
                    msg[r] = 0;
                    phrase_buffer_push(msg); // push incremental transcript
                }
            }

            esp_websocket_client_close(client, portMAX_DELAY);
            esp_websocket_client_destroy(client);
            client = NULL;
            event_clear(EVT_USER_SPEAKING);
            ESP_LOGI(TAG, "STT streaming finished");
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void stt_start_stream(void)
{
    printf("STT stream started (triggered by wake word)\n");
    event_set(EVT_USER_SPEAKING);
    ESP_LOGI(TAG, "STT stream started");
}