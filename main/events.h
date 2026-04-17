#pragma once
#include <stdbool.h>

#define EVT_USER_SPEAKING  (1 << 0)

static inline void event_set(int evt)   { /* implement flag */ }
static inline void event_clear(int evt) { /* implement flag */ }
static inline bool event_check(int evt) { return false; }