#pragma once
#include <stdint.h>

#define FB_H 240
#define FB_W_BYTES 160 // 320 pixels / 2 (4bpp packed: hi/lo nibble)
#define FB_W_PIXELS (FB_W_BYTES * 2)
#define CHAR_W 5
#define CHAR_H 7
#define CHAR_SPACING 1

// Expose the font table (read-only) in case you want to tweak/inspect it.
extern const uint8_t font5x7[][CHAR_H];

// Draw a single black character at (x,y). Transparent background.
void fb_draw_char(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, char c);

// Draw a C string starting at (x,y). Newline (\n) moves to next row.
// Returns the pen x position after the last char.
int fb_draw_text(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s);

int fb_draw_text_scaled(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s, int scale);

// Draw a character scaled and colored (level 0..15), transparent background.
void fb_draw_char_scaled_color(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, char c, int scale, uint8_t level);

// Draw text scaled and colored (level 0..15). Returns pen x after last char.
int fb_draw_text_scaled_color(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s, int scale, uint8_t level);

// Blit a 4bpp packed image into the framebuffer at (dst_x,dst_y).
// - src points to rows of packed bytes (two pixels per byte, high nibble = left pixel)
// - src_w_pixels is the image width in pixels (can be odd; last nibble ignored if odd)
// - src_h is image height in rows
// - src_stride_bytes is bytes per row in the source buffer (usually src_w_pixels/2, rounded up)
// Clipping is applied to the framebuffer bounds (0..319, 0..239).
// Transparency: nibble value 0 is treated as transparent and will not overwrite destination pixels.
void fb_blit_4bpp(uint8_t fb[FB_H][FB_W_BYTES],
                  int dst_x, int dst_y,
                  const uint8_t *src,
                  int src_w_pixels,
                  int src_h,
                  int src_stride_bytes);

// Convenience wrapper when you have width in bytes instead of pixels.
static inline void fb_blit_4bpp_bytes(uint8_t fb[FB_H][FB_W_BYTES],
                                      int dst_x, int dst_y,
                                      const uint8_t *src,
                                      int src_w_bytes,
                                      int src_h)
{
    fb_blit_4bpp(fb, dst_x, dst_y, src, src_w_bytes * 2, src_h, src_w_bytes);
}
