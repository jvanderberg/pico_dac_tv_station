#include "fonts.h"

// Forward declaration: 4bpp pixel setter used by colored text routines.
static inline void fb_set_px4(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, uint8_t level);

// Set a single pixel to BLACK (nibble=0) without touching its neighbor nibble.
static inline void fb_set_black(uint8_t fb[FB_H][FB_W_BYTES], int x, int y)
{
    if ((unsigned)x >= FB_W_PIXELS || (unsigned)y >= FB_H)
        return;
    uint8_t *p = &fb[y][x >> 1];
    if (x & 1)
        *p = (*p & 0xF0); // low nibble
    else
        *p = (*p & 0x0F); // high nibble
}

// 5×7 font (LSB 5 bits per row). Order: '0'..'9','A'..'Z',' ',':','.','-'
const uint8_t font5x7[][CHAR_H] = {
    /* '0' */ {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    /* '1' */ {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    /* '2' */ {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    /* '3' */ {0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E},
    /* '4' */ {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    /* '5' */ {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    /* '6' */ {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    /* '7' */ {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    /* '8' */ {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    /* '9' */ {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},

    /* 'A' */ {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    /* 'B' */ {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    /* 'C' */ {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    /* 'D' */ {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},
    /* 'E' */ {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    /* 'F' */ {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    /* 'G' */ {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E},
    /* 'H' */ {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    /* 'I' */ {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    /* 'J' */ {0x01, 0x01, 0x01, 0x01, 0x11, 0x11, 0x0E},
    /* 'K' */ {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    /* 'L' */ {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    /* 'M' */ {0x11, 0x1B, 0x15, 0x15, 0x15, 0x11, 0x11},
    /* 'N' */ {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    /* 'O' */ {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    /* 'P' */ {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    /* 'Q' */ {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    /* 'R' */ {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    /* 'S' */ {0x0E, 0x11, 0x10, 0x0E, 0x01, 0x11, 0x0E},
    /* 'T' */ {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    /* 'U' */ {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    /* 'V' */ {0x11, 0x11, 0x11, 0x0A, 0x0A, 0x04, 0x04},
    /* 'W' */ {0x11, 0x11, 0x15, 0x15, 0x15, 0x1B, 0x11},
    /* 'X' */ {0x11, 0x0A, 0x04, 0x04, 0x0A, 0x11, 0x11},
    /* 'Y' */ {0x11, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x04},
    /* 'Z' */ {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},

    /* ' ' */ {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    /* ':' */ {0x00, 0x04, 0x00, 0x00, 0x04, 0x00, 0x00},
    /* '.' */ {0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x06},
    /* '-' */ {0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00},
};

static inline int glyph_index(char c)
{
    if (c >= '0' && c <= '9')
        return (c - '0'); // 0..9
    if (c >= 'A' && c <= 'Z')
        return 10 + (c - 'A'); // 10..35
    if (c >= 'a' && c <= 'z')
        return 10 + (c - 'a'); // 10..35
    if (c == ' ')
        return 36;
    if (c == ':')
        return 37;
    if (c == '.')
        return 38;
    if (c == '-')
        return 39;
    return 36; // space
}

void fb_draw_char(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, char c)
{
    const uint8_t *g = font5x7[glyph_index(c)];
    for (int row = 0; row < CHAR_H; row++)
    {
        int yy = y + row;
        if ((unsigned)yy >= FB_H)
            continue;
        uint8_t bits = g[row]; // 5-bit row
        for (int col = 0; col < CHAR_W; col++)
        {
            if (bits & (1u << (CHAR_W - 1 - col)))
            {
                int xx = x + col;
                if ((unsigned)xx < FB_W_PIXELS)
                    fb_set_black(fb, xx, yy);
            }
        }
    }
}

int fb_draw_text(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s)
{
    int pen_x = x, pen_y = y;
    for (const char *p = s; *p; ++p)
    {
        if (*p == '\n')
        {
            pen_x = x;
            pen_y += (CHAR_H + 1);
            continue;
        }
        fb_draw_char(fb, pen_x, pen_y, *p);
        pen_x += (CHAR_W + CHAR_SPACING);
        if (pen_x >= FB_W_PIXELS)
        {
            pen_x = x;
            pen_y += (CHAR_H + 1);
        }
        if (pen_y >= FB_H)
            break;
    }
    return pen_x;
}

// Draw one character scaled by `scale` (e.g., 2 for 2x) in BLACK.
// Transparent background: only set pixels where the glyph has bits.
void fb_draw_char_scaled(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, char c, int scale)
{
    if (scale < 1)
        return;
    const uint8_t *g = font5x7[glyph_index(c)];

    for (int row = 0; row < CHAR_H; row++)
    {
        uint8_t bits = g[row]; // 5-bit row
        int yy0 = y + row * scale;
        for (int col = 0; col < CHAR_W; col++)
        {
            if (bits & (1u << (CHAR_W - 1 - col)))
            {
                int xx0 = x + col * scale;
                // paint a scale×scale block in black
                for (int dy = 0; dy < scale; dy++)
                {
                    int yy = yy0 + dy;
                    if ((unsigned)yy >= FB_H)
                        continue;
                    for (int dx = 0; dx < scale; dx++)
                    {
                        int xx = xx0 + dx;
                        if ((unsigned)xx < FB_W_PIXELS)
                            fb_set_black(fb, xx, yy);
                    }
                }
            }
        }
    }
}

// Draw text scaled by `scale`. Newline moves to next row.
int fb_draw_text_scaled(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s, int scale)
{
    int pen_x = x, pen_y = y;
    const int x_advance = (CHAR_W + CHAR_SPACING) * scale;
    const int y_advance = (CHAR_H + 1) * scale;

    for (const char *p = s; *p; ++p)
    {
        if (*p == '\n')
        {
            pen_x = x;
            pen_y += y_advance;
            continue;
        }
        fb_draw_char_scaled(fb, pen_x, pen_y, *p, scale);
        pen_x += x_advance;
        if (pen_x >= FB_W_PIXELS)
        {
            pen_x = x;
            pen_y += y_advance;
        }
        if (pen_y >= FB_H)
            break;
    }
    return pen_x;
}

// Draw one character scaled in an arbitrary 4bpp level (0..15), transparent background.
void fb_draw_char_scaled_color(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, char c, int scale, uint8_t level)
{
    if (scale < 1)
        return;
    const uint8_t *g = font5x7[glyph_index(c)];
    level &= 0x0F;
    for (int row = 0; row < CHAR_H; row++)
    {
        uint8_t bits = g[row]; // 5-bit row
        int yy0 = y + row * scale;
        for (int col = 0; col < CHAR_W; col++)
        {
            if (bits & (1u << (CHAR_W - 1 - col)))
            {
                int xx0 = x + col * scale;
                // paint a scale×scale block in selected level
                for (int dy = 0; dy < scale; dy++)
                {
                    int yy = yy0 + dy;
                    if ((unsigned)yy >= FB_H)
                        continue;
                    for (int dx = 0; dx < scale; dx++)
                    {
                        int xx = xx0 + dx;
                        if ((unsigned)xx < FB_W_PIXELS)
                            fb_set_px4(fb, xx, yy, level);
                    }
                }
            }
        }
    }
}

// Draw text scaled in an arbitrary 4bpp level (0..15). Newline moves to next row.
int fb_draw_text_scaled_color(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, const char *s, int scale, uint8_t level)
{
    int pen_x = x, pen_y = y;
    const int x_advance = (CHAR_W + CHAR_SPACING) * scale;
    const int y_advance = (CHAR_H + 1) * scale;

    for (const char *p = s; *p; ++p)
    {
        if (*p == '\n')
        {
            pen_x = x;
            pen_y += y_advance;
            continue;
        }
        fb_draw_char_scaled_color(fb, pen_x, pen_y, *p, scale, level);
        pen_x += x_advance;
        if (pen_x >= FB_W_PIXELS)
        {
            pen_x = x;
            pen_y += y_advance;
        }
        if (pen_y >= FB_H)
            break;
    }
    return pen_x;
}

// Set a single 4bpp pixel to level 0..15 (nibble), clipping to bounds.
static inline void fb_set_px4(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, uint8_t level)
{
    if ((unsigned)y >= FB_H || (unsigned)x >= FB_W_PIXELS) return;
    uint8_t *p = &fb[y][x >> 1];
    if (x & 1) {
        // low nibble
        *p = (uint8_t)((*p & 0xF0) | (level & 0x0F));
    } else {
        // high nibble
        *p = (uint8_t)((*p & 0x0F) | ((level & 0x0F) << 4));
    }
}

void fb_blit_4bpp(uint8_t fb[FB_H][FB_W_BYTES],
                  int dst_x, int dst_y,
                  const uint8_t *src,
                  int src_w_pixels,
                  int src_h,
                  int src_stride_bytes)
{
    if (!src || src_w_pixels <= 0 || src_h <= 0) return;

    // Compute clipped dest rectangle
    int x0 = dst_x < 0 ? 0 : dst_x;
    int y0 = dst_y < 0 ? 0 : dst_y;
    int x1 = dst_x + src_w_pixels; if (x1 > FB_W_PIXELS) x1 = FB_W_PIXELS;
    int y1 = dst_y + src_h;        if (y1 > FB_H) y1 = FB_H;

    if (x0 >= x1 || y0 >= y1) return; // fully clipped

    for (int dy = y0; dy < y1; ++dy) {
        int sy = dy - dst_y; // source row index
        const uint8_t *src_row = src + sy * src_stride_bytes;
        for (int dx = x0; dx < x1; ++dx) {
            int sx = dx - dst_x; // source x in pixels
            const uint8_t sb = src_row[sx >> 1];
            uint8_t level = (sx & 1) ? (sb & 0x0F) : (uint8_t)(sb >> 4);
            // Treat level 0 as transparent: skip writing.
            if (level != 0) {
                fb_set_px4(fb, dx, dy, level);
            }
        }
    }
}
