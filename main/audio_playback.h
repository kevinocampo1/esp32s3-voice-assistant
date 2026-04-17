#pragma once

#include <stddef.h>
#include <stdint.h>

void audio_playback_init(void);
void audio_playback_enqueue(const uint8_t *data, size_t len);
void audio_playback_stop(void);
