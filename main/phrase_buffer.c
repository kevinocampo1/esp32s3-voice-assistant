#include "phrase_buffer.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define BUFFER_SIZE 16

static phrase_t s_buffer[BUFFER_SIZE];
static int s_head = 0;
static int s_tail = 0;
static SemaphoreHandle_t s_mutex = NULL;

static void buffer_lock(void)
{
    if (s_mutex) {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
}

static void buffer_unlock(void)
{
    if (s_mutex) {
        xSemaphoreGive(s_mutex);
    }
}

void phrase_buffer_init(void)
{
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
    }

    buffer_lock();
    memset(s_buffer, 0, sizeof(s_buffer));
    s_head = 0;
    s_tail = 0;
    buffer_unlock();
}

bool phrase_buffer_is_empty(void)
{
    bool empty;
    buffer_lock();
    empty = (s_head == s_tail);
    buffer_unlock();
    return empty;
}

bool phrase_buffer_push(const char *text)
{
    if (!text) {
        return false;
    }

    buffer_lock();

    int next = (s_head + 1) % BUFFER_SIZE;
    if (next == s_tail) {
        buffer_unlock();
        return false;
    }

    strncpy(s_buffer[s_head].text, text, sizeof(s_buffer[s_head].text) - 1);
    s_buffer[s_head].text[sizeof(s_buffer[s_head].text) - 1] = '\0';
    s_head = next;

    buffer_unlock();
    return true;
}

bool phrase_buffer_pop(phrase_t *out)
{
    if (!out) {
        return false;
    }

    buffer_lock();

    if (s_head == s_tail) {
        buffer_unlock();
        return false;
    }

    *out = s_buffer[s_tail];
    s_tail = (s_tail + 1) % BUFFER_SIZE;

    buffer_unlock();
    return true;
}
