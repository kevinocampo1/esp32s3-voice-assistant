#pragma once

#include <stdbool.h>

#define PHRASE_MAX_LEN 512

typedef struct {
    char text[PHRASE_MAX_LEN];
} phrase_t;

void phrase_buffer_init(void);
bool phrase_buffer_push(const char *text);
bool phrase_buffer_pop(phrase_t *out);
bool phrase_buffer_is_empty(void);
