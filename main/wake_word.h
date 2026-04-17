#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"

void wake_word_init(void);
bool wake_word_detected(void);
void wake_word_start_session(void);
void wake_word_stop_session(void);
size_t wake_word_read_pcm(uint8_t *dst, size_t max_bytes, TickType_t ticks_to_wait);
bool wake_word_session_active(void);
