#pragma once
#include <stdint.h>

// 4bpp packed doom image
extern const uint8_t doom[200][134];

#define DOOM_HEIGHT 200
#define DOOM_WIDTH_BYTES 134
#define DOOM_WIDTH_PIXELS (DOOM_WIDTH_BYTES * 2)

