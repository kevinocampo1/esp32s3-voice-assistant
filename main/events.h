#pragma once

#include <stdbool.h>
#include <stdint.h>

#define EVT_WIFI_CONNECTED   (1u << 0)
#define EVT_USER_SPEAKING    (1u << 1)
#define EVT_ASSISTANT_BUSY    (1u << 2)
#define EVT_PLAYBACK_BUSY     (1u << 3)
#define EVT_WAKE_DETECTED     (1u << 4)

void event_init(void);
void event_set(uint32_t bits);
void event_clear(uint32_t bits);
uint32_t event_get(void);
bool event_check(uint32_t bits);
bool event_wait(uint32_t bits, uint32_t ticks_to_wait);
