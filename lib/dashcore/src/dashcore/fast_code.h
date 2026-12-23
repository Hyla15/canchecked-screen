#pragma once

// Include this last, in a file with loops that run for every pixel of the screen, up to 30
// times a second: they are worth more than the firmware's default, which is to keep the code
// small (-Os).
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

// Before a function (or after the parameters of a lambda) with such a loop: it runs from internal RAM.
// Code is read from flash through a small cache, over the same lines as the pixels in PSRAM, so a loop that
// moves pixels takes up to a third longer from there. Internal RAM is scarce: only for what the screen
// takes most of its time for.
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define DASH_IN_RAM IRAM_ATTR
#else
#define DASH_IN_RAM
#endif
