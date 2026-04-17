#include "events.h"

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_log.h"

static const char *TAG = "EVENTS";
static EventGroupHandle_t s_event_group = NULL;

void event_init(void)
{
    if (s_event_group) {
        return;
    }

    s_event_group = xEventGroupCreate();
    if (!s_event_group) {
        ESP_LOGE(TAG, "Failed to create event group");
    }
}

void event_set(uint32_t bits)
{
    if (s_event_group) {
        xEventGroupSetBits(s_event_group, bits);
    }
}

void event_clear(uint32_t bits)
{
    if (s_event_group) {
        xEventGroupClearBits(s_event_group, bits);
    }
}

uint32_t event_get(void)
{
    if (!s_event_group) {
        return 0;
    }
    return xEventGroupGetBits(s_event_group);
}

bool event_check(uint32_t bits)
{
    return (event_get() & bits) == bits;
}

bool event_wait(uint32_t bits, uint32_t ticks_to_wait)
{
    if (!s_event_group) {
        return false;
    }

    EventBits_t got = xEventGroupWaitBits(
        s_event_group,
        bits,
        pdFALSE,
        pdFALSE,
        ticks_to_wait);

    return (got & bits) == bits;
}
