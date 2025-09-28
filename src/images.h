#pragma once
#include <stdint.h>

// tiny_sd: 4bpp packed image data. High nibble = left pixel, low nibble = right pixel.
#define TINY_SD_HEIGHT 92
#define TINY_SD_WIDTH_BYTES 38
#define TINY_SD_WIDTH_PIXELS (TINY_SD_WIDTH_BYTES * 2)

extern const uint8_t tiny_sd[TINY_SD_HEIGHT][TINY_SD_WIDTH_BYTES];

