// wake_word.c
#include "wake_word.h"
#include "esp_log.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"

static bool detected = false;

void wake_word_init(void) {
    esp_sr_init(); // ESP-SR initialization
    esp
}

bool wake_word_detected(void) {
    detected = esp_sr_detected(); // returns true if wake word triggered
    return detected;
}