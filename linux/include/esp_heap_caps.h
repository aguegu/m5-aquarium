// Linux stand-in: no ESP32 heap regions; the stats line prints 0 for them.
#pragma once
#include <stddef.h>
#define MALLOC_CAP_INTERNAL 0
inline size_t heap_caps_get_free_size(int) { return 0; }
inline size_t heap_caps_get_minimum_free_size(int) { return 0; }
inline size_t heap_caps_get_largest_free_block(int) { return 0; }
