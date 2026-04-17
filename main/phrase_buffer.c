// phrase_buffer.c
#include "phrase_buffer.h"
#include <string.h>

#define BUFFER_SIZE 16

static phrase_t buffer[BUFFER_SIZE];
static int head = 0, tail = 0;

void phrase_buffer_init(void) {
    memset(buffer, 0, sizeof(buffer));
}

bool phrase_buffer_push(const char* text) {
    if((head + 1) % BUFFER_SIZE == tail) return false;
    strncpy(buffer[head].text, text, sizeof(buffer[head].text)-1);
    head = (head + 1) % BUFFER_SIZE;
    return true;
}

bool phrase_buffer_pop(phrase_t* out) {
    if(head == tail) return false;
    *out = buffer[tail];
    tail = (tail + 1) % BUFFER_SIZE;
    return true;
}