idf_component_register(SRCS "main.c" "wifi.c" "wake_word.c" "stt.c" "llm.c"
                            "phrase_buffer.c" "tts.c" "audio_playback.c"
                    INCLUDE_DIRS "."
                    REQUIRES "esp-sr"
                    PRIV_REQUIRES "esp_wifi" "nvs_flash")