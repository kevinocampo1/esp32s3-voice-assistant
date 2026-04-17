#pragma once

#include <stddef.h>
#include <stdint.h>

void tts_task(void* arg);
void tts_api_stream(const char* text, uint8_t** audio_data, size_t* audio_len, void* prosody);