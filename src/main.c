#include "pico/stdlib.h"
#include "pico/platform.h"
#include <stdio.h>
#include <math.h>
#include "hardware/pwm.h"
#include "hardware/adc.h"
#include "fonts.h"
#include "images.h"
#include <stdint.h>
#include <math.h>
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "pico/multicore.h"
#include "dac_high.pio.h"
#include "doom.h"

// Display mode selector
// Define exactly one of: MODE_PONG, MODE_BOUNCE, MODE_DOOM
//  - MODE_PONG: simple self-playing pong demo
//  - MODE_BOUNCE: original bouncing logo demo
//  - MODE_DOOM: display a static DOOM image
// If neither is defined, a static test pattern is shown.
#define MODE_BOUNCE
// Pong control mode: set number of human players controlled via potentiometers.
// 1 = left paddle via ADC0 (GPIO26), right paddle AI
// 2 = left via ADC0 (GPIO26) and right via ADC1 (GPIO27)
#ifndef PONG_PLAYERS
#define PONG_PLAYERS 1
#endif

// ADC configuration: explicit pins and channels; no auto-mapping
#ifndef PONG_ADC0_GPIO
#define PONG_ADC0_GPIO 40 // User default: GPIO40 is ADC0 on RP2350
#endif
#ifndef PONG_ADC1_GPIO
#define PONG_ADC1_GPIO 41 // User default: GPIO41 is ADC1 on RP2350
#endif
#ifndef PONG_ADC0_INPUT
#define PONG_ADC0_INPUT 0 // ADC0
#endif
#ifndef PONG_ADC1_INPUT
#define PONG_ADC1_INPUT 1 // ADC1
#endif

// Simple fixed-point low-pass filter shift (larger = smoother, slower)
#ifndef PONG_FILTER_SHIFT
#define PONG_FILTER_SHIFT 4 // 1/16 smoothing
#endif

// Dead-zone percentage at both ends of ADC range that clamp to top/bottom
#ifndef PONG_ADC_DEADZONE_PCT
#define PONG_ADC_DEADZONE_PCT 10
#endif

// Forward decls
static inline uint16_t adc_read_u12(uint input);
static void pong_adc_init(void);
static inline int map_adc_to_pos(int32_t v_0_4095, int top, int bottom, int paddle_h);

// Viewframe for bounce mode: width/height of the usable viewport.
// A 2px dark border is drawn around this rectangle.
// Adjust VIEW_W/VIEW_H and optional VIEW_X/VIEW_Y to match the visible area on your TV.
#ifndef VIEW_W
#define VIEW_W 300
#endif
#ifndef VIEW_H
#define VIEW_H 210
#endif
#ifndef VIEW_X
#define VIEW_X 0
#endif
#ifndef VIEW_Y
#define VIEW_Y 10
#endif

static inline uint32_t make_word(const uint8_t *carrier_table, int table_len, uint8_t level_scale);
static void core1_entry(void);
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#define SYNC_WORDS 261
#define BACK_WORDS 247
#define ACTIVE_WORDS 2938
#define FRONT_WORDS 82
#define LINE_WORDS (SYNC_WORDS + BACK_WORDS + ACTIVE_WORDS + FRONT_WORDS)

#define SYS_CLK 222000000
#define WAVE_BUFFER_SIZE 3528 // Size of the waveform buffer
static uint32_t double_buffer[2][WAVE_BUFFER_SIZE];
static uint8_t current_buffer = 0; // Index of the current buffer being filled
static uint8_t current_line = 0;

static uint32_t blank[WAVE_BUFFER_SIZE];
static uint32_t equalizing[WAVE_BUFFER_SIZE];
static uint32_t broad[WAVE_BUFFER_SIZE];

#define MAX_TABLE_LEN 4           // Maximum length of the waveform lookup table
uint8_t wav_table[MAX_TABLE_LEN]; // Waveform lookup table

uint32_t table_len = MAX_TABLE_LEN; // Actual length of the waveform lookup table

// PIO variables
static PIO pio;
static uint sm;
static uint offset;
// Framebuffers: front is scanned out; back is drawn on core1.
static uint8_t fb0[FB_H][FB_W_BYTES];
static uint8_t fb1[FB_H][FB_W_BYTES];
static volatile uint8_t (*front_fb)[FB_W_BYTES] = fb0;
static volatile uint8_t (*back_fb)[FB_W_BYTES] = fb1;
static volatile bool fb_swap_pending = false; // set by core1 when a new frame is ready
#define LEVELS 256

uint32_t word_lut[LEVELS]; // TABLE_LEN = carrier table length

#define BASE_PIN 1 // first GPIO of your 8-bit R-2R DAC
static pio_sm_config c;
// Initialize PIO
void pio_init()
{

    bool success = pio_claim_free_sm_and_add_program_for_gpio_range(&dac_high_program, &pio, &sm, &offset, BASE_PIN, 8, false);

    hard_assert(success);
    printf("PIO Success: %d\n", success);
    for (int i = 0; i < 8; i++)
    {
        pio_gpio_init(pio, BASE_PIN + i);
    }

    // Load default config for our program
    c = dac_high_program_get_default_config(offset);

    // Map 8 pins for DAC output
    sm_config_set_out_pins(&c, BASE_PIN, 8);
    int result = pio_sm_set_consecutive_pindirs(pio, sm, BASE_PIN, 8, true);

    // Configure shift: autopull, shift right, 32 bits at a time
    sm_config_set_out_shift(&c, true, true, 32);

    sm_config_set_clkdiv(&c, 1);

    // Initialize and enable state machine
    pio_sm_init(pio, sm, offset, &c);
    pio_sm_set_enabled(pio, sm, true);
}

uint8_t lut_high[256]; // maps a byte’s high nibble to grayscale (0..255)
uint8_t lut_low[256];  // maps a byte’s low nibble to grayscale (0..255)

// Composite-like level targets (0..255 scale used by make_word)
// Note: make_word uses inv_scale = 255 - level, so lower 'level' => higher output amplitude.
// Keep names explicit and reuse everywhere to avoid magic numbers drift.
#define LEVEL_SYNC_TIP 77 // deepest below blanking (sync)
#define LEVEL_BLANK 128   // blanking pedestal
#define LEVEL_BLACK 128   // pixel black maps to blank
#define LEVEL_WHITE 255   // pixel white at max range

void init_luts(void)
{
    // Linear mapping from 4bpp nibble (0..15) to luma spanning [BLACK..WHITE].
    // Note: make_word uses inv_scale = 255 - level, so lower numeric level => higher output.
    for (int hi = 0; hi < 16; hi++)
    {
        for (int low = 0; low < 16; low++)
        {
            int combined = (hi << 4) | low;
            uint8_t ghi = (uint8_t)(LEVEL_BLACK + ((int)(LEVEL_WHITE - LEVEL_BLACK) * hi + 7) / 15);
            uint8_t glo = (uint8_t)(LEVEL_BLACK + ((int)(LEVEL_WHITE - LEVEL_BLACK) * low + 7) / 15);
            lut_high[combined] = ghi;
            lut_low[combined] = glo;
        }
    }
}

// ----------------------------------------------------------------------------
// Simple drawing helpers for test grid (4bpp framebuffer)
// ----------------------------------------------------------------------------
static inline void fb_set_px4_inline(uint8_t fb[FB_H][FB_W_BYTES], int x, int y, uint8_t level)
{
    if ((unsigned)y >= FB_H || (unsigned)x >= FB_W_PIXELS)
        return;
    uint8_t *p = &fb[y][x >> 1];
    if (x & 1)
        *p = (uint8_t)((*p & 0xF0) | (level & 0x0F));
    else
        *p = (uint8_t)((*p & 0x0F) | ((level & 0x0F) << 4));
}

static inline void fb_hline(uint8_t fb[FB_H][FB_W_BYTES], int x0, int x1, int y, uint8_t level)
{
    if ((unsigned)y >= FB_H)
        return;
    if (x0 > x1)
    {
        int t = x0;
        x0 = x1;
        x1 = t;
    }
    if (x0 < 0)
        x0 = 0;
    if (x1 >= FB_W_PIXELS)
        x1 = FB_W_PIXELS - 1;
    for (int x = x0; x <= x1; ++x)
        fb_set_px4_inline(fb, x, y, level);
}

static inline void fb_vline(uint8_t fb[FB_H][FB_W_BYTES], int x, int y0, int y1, uint8_t level)
{
    if ((unsigned)x >= FB_W_PIXELS)
        return;
    if (y0 > y1)
    {
        int t = y0;
        y0 = y1;
        y1 = t;
    }
    if (y0 < 0)
        y0 = 0;
    if (y1 >= FB_H)
        y1 = FB_H - 1;
    for (int y = y0; y <= y1; ++y)
        fb_set_px4_inline(fb, x, y, level);
}

static inline void fb_rect(uint8_t fb[FB_H][FB_W_BYTES], int x0, int y0, int x1, int y1, uint8_t level)
{
    fb_hline(fb, x0, x1, y0, level);
    fb_hline(fb, x0, x1, y1, level);
    fb_vline(fb, x0, y0, y1, level);
    fb_vline(fb, x1, y0, y1, level);
}

// Fill a rectangle inclusive of (x0,y0)..(x1,y1) with a 4bpp level 0..15
static inline void fb_fill_rect(uint8_t fb[FB_H][FB_W_BYTES], int x0, int y0, int x1, int y1, uint8_t level)
{
    if (x0 > x1)
    {
        int t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1)
    {
        int t = y0;
        y0 = y1;
        y1 = t;
    }
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 >= FB_W_PIXELS)
        x1 = FB_W_PIXELS - 1;
    if (y1 >= FB_H)
        y1 = FB_H - 1;
    for (int y = y0; y <= y1; ++y)
        fb_hline(fb, x0, x1, y, level);
}

// Draw four quadrant boxes that meet at the exact center.
// Each box has a 3-pixel border; no text or extras.
static void draw_basic_boxes(uint8_t fb[FB_H][FB_W_BYTES])
{
    // Use bright lines for clear contrast on mid-gray background
    const uint8_t stroke = 0xF;
    const int midx = FB_W_PIXELS / 2; // 160
    const int midy = FB_H / 2;        // 120

    // Quadrant rectangles (inclusive coordinates)
    struct
    {
        int x0, y0, x1, y1;
    } rects[4] = {
        {0, 0, midx - 1, midy - 1},             // top-left
        {midx, 0, FB_W_PIXELS - 1, midy - 1},   // top-right
        {0, midy, midx - 1, FB_H - 1},          // bottom-left
        {midx, midy, FB_W_PIXELS - 1, FB_H - 1} // bottom-right
    };

    for (int i = 0; i < 4; ++i)
    {
        int x0 = rects[i].x0, y0 = rects[i].y0, x1 = rects[i].x1, y1 = rects[i].y1;
        // 4-pixel border thickness (multiple of expansion step)
        for (int t = 0; t < 4; ++t)
        {
            fb_hline(fb, x0, x1, y0 + t, stroke); // top
            fb_hline(fb, x0, x1, y1 - t, stroke); // bottom
            fb_vline(fb, x0 + t, y0, y1, stroke); // left
            fb_vline(fb, x1 - t, y0, y1, stroke); // right
        }
    }
}
void build_word_lut(const uint8_t *carrier_table, int table_len)
{
    for (int level = 0; level < LEVELS; level++)
    {
        uint32_t word = make_word(carrier_table, table_len, level);
        word_lut[level] = word;
    }
}
// Pack two 4bpp pixels into one byte
static inline uint8_t pack_px(uint8_t hi, uint8_t lo)
{
    return (hi << 4) | (lo & 0x0F);
}

void fb_fill_vertical_bars(uint8_t fb[FB_H][FB_W_BYTES])
{
    for (int y = 0; y < FB_H; y++)
    {
        for (int x = 0; x < FB_W_BYTES; x++)
        {
            int px0 = x * 2;
            int px1 = px0 + 1;

            // Which bar is this pixel in? (0..15)
            uint8_t bar0 = (px0 * 16) / FB_W_PIXELS;
            uint8_t bar1 = (px1 * 16) / FB_W_PIXELS;
            if (y == 0)
            {
                printf("bar0 : %d, bar1: %d", bar0, bar1);
            }
            // Directly use bar index as 4-bit level
            fb[y][x] = (bar0 << 4) | (bar1 & 0x0F);
        }
    }
}

void fb_solid(uint8_t fb[FB_H][FB_W_BYTES])
{
    for (int y = 0; y < FB_H; y++)
    {
        for (int x = 0; x < FB_W_BYTES; x++)
        {

            fb[y][x] = pack_px(255, 255);
        }
    }
}
// scale and emit 4 carrier samples packed into one 32-bit word
static inline uint32_t make_word(const uint8_t *carrier_table,
                                 int table_len,
                                 uint8_t level_scale)
{
    uint8_t inv_scale = 255 - level_scale;
    uint32_t word = 0;
    for (int j = 0; j < 4; j++)
    {
        // scale carrier sample
        uint8_t val = (carrier_table[(j) % table_len] * inv_scale) >> 8;
        word |= val << (j * 8);
    }
    return word;
}

// Pre-fill one line template with sync + porches
void init_line_template(uint32_t *buf,
                        const uint8_t *carrier_table,
                        int table_len)
{
    int idx = 0;
    int table_idx = 0;

    // --- Sync tip ---
    for (int n = 0; n < SYNC_WORDS; n++)
        buf[idx++] = make_word(carrier_table, table_len, LEVEL_SYNC_TIP);

    // --- Back porch ---
    for (int n = 0; n < BACK_WORDS; n++)
        buf[idx++] = make_word(carrier_table, table_len, LEVEL_BLANK);

    // --- Active video placeholder (black) ---
    for (int n = 0; n < ACTIVE_WORDS; n++)
        buf[idx++] = make_word(carrier_table, table_len, LEVEL_BLANK);

    // --- Front porch ---
    for (int n = 0; n < FRONT_WORDS; n++)
        buf[idx++] = make_word(carrier_table, table_len, LEVEL_BLANK);
}

int update_active_area(uint32_t *buf,
                       const uint8_t *carrier_table,
                       int table_len,
                       int y,
                       const uint8_t fb[FB_H][FB_W_BYTES])
{
    // Skip sync + back porch
    int idx = SYNC_WORDS + BACK_WORDS;
    int table_idx = 0; // not used with word_lut

    // Option B: Uniform 9 words per nibble (320*9=2880), then pad to ACTIVE_WORDS with blank.
    for (int x_byte = 0; x_byte < FB_W_BYTES; x_byte++)
    {
        uint8_t packed = fb[y][x_byte];
        uint8_t level0 = lut_high[packed]; // left pixel
        uint8_t level1 = lut_low[packed];  // right pixel

        for (int n = 0; n < 9; n++)
            buf[idx++] = word_lut[level0];
        for (int n = 0; n < 9; n++)
            buf[idx++] = word_lut[level1];
    }

    // Pad remainder of active area with blank to reach exact ACTIVE_WORDS
    int target_active_end = SYNC_WORDS + BACK_WORDS + ACTIVE_WORDS;
    while (idx < target_active_end)
        buf[idx++] = word_lut[LEVEL_BLANK];

    return idx + FRONT_WORDS; // front porch already in template
                              // front porch is already in place from init
}
// int fill_nbar_line(uint32_t *buf,
//                    const uint8_t *carrier_table,
//                    int table_len,
//                    int n_bars, int color1, int color2)
// {
//     int idx = 0;
//     int table_idx = 0;

//     const int sync_words = 261;
//     const int porch_words = 261;
//     const int active_words = 2920;
//     const int front_words = 83;

//     // === sync tip ===
//     for (int n = 0; n < sync_words; n++)
//         buf[idx++] = make_word(carrier_table, table_len, LEVEL_SYNC_TIP);

//     // === back porch ===
//     for (int n = 0; n < porch_words; n++)
//         buf[idx++] = make_word(carrier_table, table_len, LEVEL_BLANK);

//     // === active video divided into N bars ===
//     int words_per_bar = active_words / n_bars;
//     for (int bar = 0; bar < n_bars; bar++)
//     {
//         // alternate black/white (or choose other levels if desired)
//         uint8_t level = (bar % 2 == 0) ? color1 : color2;
//         for (int n = 0; n < words_per_bar; n++)
//             buf[idx++] = make_word(carrier_table, table_len, level);
//     }

//     // if rounding leaves a remainder, fill it with last bar level
//     while (idx < sync_words + porch_words + active_words)
//         buf[idx++] = make_word(carrier_table, table_len,
//                                (n_bars % 2 == 0) ? color1 : color2);

//     // === front porch ===
//     for (int n = 0; n < front_words; n++)
//         buf[idx++] = make_word(carrier_table, table_len, LEVEL_BLANK);

//     return idx; // should be ~3525
// }
int fill_blank(uint32_t *buf,
               const uint8_t *table, int table_len)
{
    int idx = 0;
    int table_idx = 0;

    const int sync_words = 261;
    const int porch_words = 261;
    const int active_words = 2920;
    const int front_words = 83;

    // sync
    for (int n = 0; n < sync_words; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_SYNC_TIP);

    // back porch
    for (int n = 0; n < porch_words; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK);

    // active region = black (same as blanking)
    for (int n = 0; n < active_words; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK);

    // front porch
    for (int n = 0; n < front_words; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK);

    return idx;
}

// int fill_all_sync_line(uint32_t *buf,
//                        const uint8_t *table, int table_len)
// {
//     int idx = 0, table_idx = 0;
//     for (int n = 0; n < 3525; n++)
//         buf[idx++] = make_word(table, table_len, LEVEL_SYNC_TIP); // sync tip level
//     return idx;
// }
int fill_equalizing_line(uint32_t *buf,
                         const uint8_t *table, int table_len)
{
    int idx = 0;
    int table_idx = 0;

    const int half_line1 = 1762;
    const int half_line2 = 1763;
    const int short_sync = 130;

    // --- First half-line ---
    for (int n = 0; n < short_sync; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_SYNC_TIP); // sync tip
    for (int n = short_sync; n < half_line1; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK); // blank

    // --- Second half-line ---
    for (int n = 0; n < short_sync; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_SYNC_TIP);
    for (int n = short_sync; n < half_line2; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK);

    return idx; // should be ≈3525
}

int fill_broad_sync_line(uint32_t *buf,
                         const uint8_t *table, int table_len)
{
    int idx = 0;
    int table_idx = 0;

    const int half_line1 = 1762;
    const int half_line2 = 1763;
    const int broad_sync = 1517;

    // --- First half-line ---
    for (int n = 0; n < broad_sync; n++)
        buf[idx++] = make_word(table, table_len, 50); // broad sync
    for (int n = broad_sync; n < half_line1; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK); // blank

    // --- Second half-line ---
    for (int n = 0; n < broad_sync; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_SYNC_TIP);
    for (int n = broad_sync; n < half_line2; n++)
        buf[idx++] = make_word(table, table_len, LEVEL_BLANK);

    return idx; // should be ≈3525
}

void generate_sine_table(uint8_t *table, int table_len)
{
    table[0] = 128;
    table[1] = 255;
    table[2] = 128;
    table[3] = 0;
}

int dma_chan_a, dma_chan_b;

uint line_count = 0;
// IMPORTANT: Keep per-line rendering here, inside the DMA IRQ, but keep this
// IRQ at a LOWER PRIORITY than USB. Moving the line building out of the IRQ
// caused visible animation stalls earlier; however, running this IRQ at a high
// priority can starve TinyUSB control transfers (e.g., reboot requests).
// We compromise by:
//  - Doing the minimal work needed to build the next active line here; and
//  - Lowering IRQ priority in start_dma() so USB can preempt when needed.
void dma_handler(void)
{
    dma_hw->ints0 = 1u << dma_chan_a; // clear interrupt

    line_count++;

    uint32_t *next_buf;

    if (line_count < FB_H)
    {
        next_buf = double_buffer[current_buffer];
    }
    else if (line_count < 248)
    { // 8 equalizing
        next_buf = equalizing;
    }
    else if (line_count < 256)
    { // 6 broad
        next_buf = broad;
    }
    else if (line_count < 263)
    { // 6 equalizing
        next_buf = equalizing;
    }
    else
    {
        line_count = 0; // restart field
        // Safe point to swap framebuffers at vblank
        if (fb_swap_pending)
        {
            uint8_t (*tmp)[FB_W_BYTES] = (uint8_t (*)[FB_W_BYTES])front_fb;
            front_fb = back_fb;
            back_fb = tmp;
            fb_swap_pending = false;
        }
        next_buf = double_buffer[current_buffer];
    }
    static uint32_t buf_addr; // keep alive in RAM
    buf_addr = (uint32_t)next_buf;
    // Tell channel B to reload channel A from this buffer next line
    dma_channel_set_read_addr(dma_chan_b, &buf_addr, false);
    current_buffer ^= 1; // swap buffers
    // Build next active line (for current 'line_count') directly here; IRQ runs at lower priority
    if (line_count < FB_H)
    {
        // Update only the active video region in a prebuilt line template
        update_active_area(double_buffer[current_buffer], wav_table, table_len, line_count,
                           (const uint8_t (*)[FB_W_BYTES])front_fb);
    }
}
/**
 * @brief Start chained DMA to continuously stream a waveform buffer into a PIO state machine.
 *
 * This function sets up two DMA channels:
 *   - Channel A transfers `length` bytes from `buffer[]` into the PIO TX FIFO (8-bit per transfer).
 *   - Channel B re-arms Channel A by writing the buffer’s start address back into Channel A’s
 *     read pointer when Channel A completes.
 *
 * Together, the two channels form a self-looping DMA chain that continuously outputs the buffer
 * into the PIO pins with no CPU intervention. The transfer count exactly matches `length`, so
 * the buffer length determines the output frequency.
 *
 * @param pio     PIO instance (pio0 or pio1).
 * @param sm      State machine index within the PIO block.
 * @param buffer  Pointer to the waveform buffer containing pre-expanded 8-bit samples.
 * @param length  Number of samples in the buffer; must match samples-per-cycle for desired frequency.
 */
void start_dma(uint32_t *buffer, int length)
{
    printf("Starting DMA: buffer %p length %d\n", buffer, length);

    // --- Channel A: stream buffer to PIO ---
    dma_chan_a = dma_claim_unused_channel(true);
    dma_chan_b = dma_claim_unused_channel(true);
    dma_channel_config c = dma_channel_get_default_config(dma_chan_a);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true); // <-- advance
    channel_config_set_write_increment(&c, false);
    channel_config_set_dreq(&c, pio_get_dreq(pio, sm, true));
    channel_config_set_chain_to(&c, dma_chan_b);
    dma_channel_configure(
        dma_chan_a,
        &c,
        &pio->txf[sm], // dest
        buffer,        // src
        length,        // count
        false);

    //--- Channel B: reset channel A’s read_addr ---

    dma_channel_config c2 = dma_channel_get_default_config(dma_chan_b);
    channel_config_set_transfer_data_size(&c2, DMA_SIZE_32);
    channel_config_set_read_increment(&c2, false);
    channel_config_set_write_increment(&c2, false);
    channel_config_set_chain_to(&c2, dma_chan_a);

    static uint32_t buf_addr; // keep alive in RAM
    buf_addr = (uint32_t)buffer;

    dma_channel_configure(
        dma_chan_b,
        &c2,
        &dma_hw->ch[dma_chan_a].read_addr, // dest
        &buf_addr,                         // src = variable holding the buffer start address
        1,
        false);

    // Kick it off
    dma_channel_set_irq0_enabled(dma_chan_a, true);
    irq_set_exclusive_handler(DMA_IRQ_0, dma_handler);
    // NOTE: Lower DMA IRQ priority so USB can preempt for control requests (e.g., reboot).
    // Do not raise this priority or move line-building out of the ISR without
    // revalidating USB reboot behavior and animation timing.
    irq_set_priority(DMA_IRQ_0, 0xC0);
    irq_set_enabled(DMA_IRQ_0, true);
    dma_channel_start(dma_chan_a);
}

// Clock speed and other init
void initialize()
{
    stdio_init_all();
    // Overclock the Pico
    vreg_set_voltage(VREG_VOLTAGE_1_30);
    sleep_ms(500);
    setup_default_uart();
    set_sys_clock_khz(SYS_CLK / 1000, true);
    setup_default_uart();
    // Initialize the Pico SDK standard I/O (USB/UART)
    stdio_usb_init();
    sleep_ms(1000);
}

#if defined(MODE_PONG)
// Initialize ADC GPIO(s) for potentiometer inputs
static void pong_adc_init(void)
{
    adc_init();
    adc_gpio_init(PONG_ADC0_GPIO);
#if PONG_PLAYERS >= 2
    adc_gpio_init(PONG_ADC1_GPIO);
#endif
}

// Read a single 12-bit ADC sample from input 0..3
static inline uint16_t adc_read_u12(uint input)
{
    adc_select_input(input & 3);
    // Throw away first sample after switch for settling, then read
    (void)adc_read();
    return adc_read() & 0x0FFF;
}

// Map a 12-bit ADC value (0..4095) with symmetric dead-zones to a paddle Y
// within [top .. bottom - paddle_h]. Dead-zones clamp to top/bottom.
static inline int map_adc_to_pos(int32_t v_0_4095, int top, int bottom, int paddle_h)
{
    if (top > bottom)
    {
        int t = top;
        top = bottom;
        bottom = t;
    }
    int min_pos = top;
    int max_pos = bottom - paddle_h;
    if (max_pos < min_pos)
        max_pos = min_pos;

    if (v_0_4095 < 0)
        v_0_4095 = 0;
    if (v_0_4095 > 4095)
        v_0_4095 = 4095;

    int dz_pct = PONG_ADC_DEADZONE_PCT;
    if (dz_pct < 0)
        dz_pct = 0;
    if (dz_pct > 49)
        dz_pct = 49; // prevent degenerate inner span
    const int dz = (4095 * dz_pct) / 100;
    const int inner_min = dz;
    const int inner_max = 4095 - dz;

    if (v_0_4095 <= inner_min)
        return min_pos; // top dead-zone
    if (v_0_4095 >= inner_max)
        return max_pos; // bottom dead-zone

    const int32_t inner_span = inner_max - inner_min;
    if (inner_span <= 0)
        return (min_pos + max_pos) / 2;

    int32_t v_adj = v_0_4095 - inner_min; // 0..inner_span
    const int range = max_pos - min_pos;
    if (range <= 0)
        return min_pos;

    return min_pos + (int)((v_adj * (int32_t)range) / inner_span);
}

// no GPIO->channel auto-mapping; channels are provided explicitly via PONG_ADCx_INPUT
#endif

// Core1: draws into back_fb and requests swap on vblank
static void core1_entry(void)
{
    uint32_t frame = 0;
    // Bouncing sprite state (silence unused warnings in non-bounce modes)
    int x = 10, y = 10;
    int dx = 2, dy = 1;
    (void)x;
    (void)y;
    (void)dx;
    (void)dy;
    static volatile bool drawn = false;
    while (1)
    {
#if defined(MODE_DOOM)
        // --- Static DOOM image ---
        uint8_t (*fb)[FB_W_BYTES] = (uint8_t (*)[FB_W_BYTES])back_fb;
        if (!drawn)
        {
            // Clear to black
            for (int yy = 0; yy < FB_H; ++yy)
                for (int xx = 0; xx < FB_W_BYTES; ++xx)
                    fb[yy][xx] = 0x00;

            // Compute viewframe and draw subtle border
            const int view_w = VIEW_W;
            const int view_h = VIEW_H;
            int vx0 = VIEW_X;
            int vy0 = VIEW_Y;
            int vx1 = vx0 + view_w - 1;
            int vy1 = vy0 + view_h - 1;
            if (vx0 < 0)
                vx0 = 0;
            if (vy0 < 0)
                vy0 = 0;
            if (vx1 >= FB_W_PIXELS)
                vx1 = FB_W_PIXELS - 1;
            if (vy1 >= FB_H)
                vy1 = FB_H - 1;
            const uint8_t border_level = 0x2;
            for (int t = 0; t < 2; ++t)
            {
                fb_hline(fb, vx0, vx1, vy0 + t, border_level);
                fb_hline(fb, vx0, vx1, vy1 - t, border_level);
                fb_vline(fb, vx0 + t, vy0, vy1, border_level);
                fb_vline(fb, vx1 - t, vy0, vy1, border_level);
            }

            // Center the image inside viewframe
            int img_w = DOOM_WIDTH_PIXELS;
            int img_h = DOOM_HEIGHT;
            int dst_x = vx0 + (view_w - img_w) / 2;
            int dst_y = vy0 + (view_h - img_h) / 2;
            if (dst_x < vx0)
                dst_x = vx0;
            if (dst_y < vy0)
                dst_y = vy0;
            fb_blit_4bpp_bytes(fb, dst_x, dst_y, (const uint8_t *)&doom[0][0], DOOM_WIDTH_BYTES, DOOM_HEIGHT);

            // Swap once at vblank and mark as drawn
            fb_swap_pending = true;
            while (fb_swap_pending)
            {
                tight_loop_contents();
            }
            drawn = true;
        }
        else
        {
            tight_loop_contents();
        }
#elif !defined(MODE_BOUNCE) && !defined(MODE_PONG)
        // Draw-once test pattern to avoid per-frame flicker
        uint8_t (*fb)[FB_W_BYTES] = (uint8_t (*)[FB_W_BYTES])back_fb;
        // Clear once: black background for high contrast
        for (int yy = 0; yy < FB_H; ++yy)
            for (int xx = 0; xx < FB_W_BYTES; ++xx)
                fb[yy][xx] = 0x00; // black background

        draw_basic_boxes(fb);

        // Swap once at vblank
        fb_swap_pending = true;
        while (fb_swap_pending)
        {
            tight_loop_contents();
        }
        drawn = true;
#elif defined(MODE_BOUNCE)
        uint8_t (*fb)[FB_W_BYTES] = (uint8_t (*)[FB_W_BYTES])back_fb;
        // Clear background each frame for bounce demo (black for contrast)
        for (int yy = 0; yy < FB_H; ++yy)
            for (int xx = 0; xx < FB_W_BYTES; ++xx)
                fb[yy][xx] = 0x0; // black background

        // Compute viewframe rectangle (top-left justified by default)xw
        const int view_w = VIEW_W;
        const int view_h = VIEW_H;
        int vx0 = VIEW_X;
        int vy0 = VIEW_Y;
        int vx1 = vx0 + view_w - 1;
        int vy1 = vy0 + view_h - 1;
        // Clamp viewframe to screen bounds for safety
        if (vx0 < 0)
            vx0 = 0;
        if (vy0 < 0)
            vy0 = 0;
        if (vx1 >= FB_W_PIXELS)
            vx1 = FB_W_PIXELS - 1;
        if (vy1 >= FB_H)
            vy1 = FB_H - 1;

        // Draw a 2px dark border around the viewframe; background remains black from clear
        const uint8_t border_level = 0x2; // dark gray border
        for (int t = 0; t < 2; ++t)
        {
            fb_hline(fb, vx0, vx1, vy0 + t, border_level); // top
            fb_hline(fb, vx0, vx1, vy1 - t, border_level); // bottom
            fb_vline(fb, vx0 + t, vy0, vy1, border_level); // left
            fb_vline(fb, vx1 - t, vy0, vy1, border_level); // right
        }

        // Update position with bounce constrained to the viewframe
        int next_x = x + dx;
        int next_y = y + dy;
        if (next_x < vx0 || next_x + TINY_SD_WIDTH_PIXELS - 1 > vx1)
        {
            dx = -dx;
            next_x = x + dx;
        }
        if (next_y < vy0 || next_y + TINY_SD_HEIGHT - 1 > vy1)
        {
            dy = -dy;
            next_y = y + dy;
        }
        // Clamp inside viewframe
        if (next_x < vx0)
            next_x = vx0;
        if (next_y < vy0)
            next_y = vy0;
        if (next_x + TINY_SD_WIDTH_PIXELS - 1 > vx1)
            next_x = vx1 - (TINY_SD_WIDTH_PIXELS - 1);
        if (next_y + TINY_SD_HEIGHT - 1 > vy1)
            next_y = vy1 - (TINY_SD_HEIGHT - 1);
        x = next_x;
        y = next_y;

        // Blit the Signal Drift logo sprite
        fb_blit_4bpp_bytes(fb, x, y,
                           (const uint8_t *)&tiny_sd[0][0],
                           TINY_SD_WIDTH_BYTES,
                           TINY_SD_HEIGHT);

        // For bounce, request swap each frame
        // Request swap and wait for ISR to complete it at vblank
        fb_swap_pending = true;
        while (fb_swap_pending)
        {
            tight_loop_contents();
        }
        frame++;

#elif defined(MODE_PONG)
        // --- Simple self-playing Pong ---
        uint8_t (*fb)[FB_W_BYTES] = (uint8_t (*)[FB_W_BYTES])back_fb;
        // Clear to black for maximum contrast
        for (int yy = 0; yy < FB_H; ++yy)
            for (int xx = 0; xx < FB_W_BYTES; ++xx)
                fb[yy][xx] = 0x00;

        // Compute viewframe rectangle and clamp to screen
        const int view_w = VIEW_W;
        const int view_h = VIEW_H;
        int vx0 = VIEW_X;
        int vy0 = VIEW_Y;
        int vx1 = vx0 + view_w - 1;
        int vy1 = vy0 + view_h - 1;
        if (vx0 < 0)
            vx0 = 0;
        if (vy0 < 0)
            vy0 = 0;
        if (vx1 >= FB_W_PIXELS)
            vx1 = FB_W_PIXELS - 1;
        if (vy1 >= FB_H)
            vy1 = FB_H - 1;

        // Draw a 2px dark border around the viewframe
        const uint8_t border_level = 0x2; // subtle border over black
        for (int t = 0; t < 2; ++t)
        {
            fb_hline(fb, vx0, vx1, vy0 + t, border_level); // top
            fb_hline(fb, vx0, vx1, vy1 - t, border_level); // bottom
            fb_vline(fb, vx0 + t, vy0, vy1, border_level); // left
            fb_vline(fb, vx1 - t, vy0, vy1, border_level); // right
        }

        // Arena bounds inside the viewframe with a small margin
        const int margin = 10;
        const int top = vy0 + margin;
        const int bottom = vy1 - margin;
        const int left = vx0 + margin;
        const int right = vx1 - margin;

        // Static game parameters
        const uint8_t col = 0xF; // bright
        const int paddle_w = 4;
        const int paddle_h = 32;
        const int ball_size = 4;

        // Persistent state across frames
        static int ball_x = 0, ball_y = 0;
        static int vx = 2, vy = 1;
        static int p1_y = 0, p2_y = 0;
        static int p1_score = 0, p2_score = 0;

        // Initialize positions based on current viewframe on first frame
        if (frame == 0)
        {
            ball_x = (vx0 + vx1 - ball_size + 1) / 2;
            ball_y = (vy0 + vy1 - ball_size + 1) / 2;
            p1_y = (vy0 + vy1 - paddle_h + 1) / 2;
            p2_y = p1_y;
        }

        // Control paddles: potentiometer(s) or AI fallback
        const int paddle_speed = 2; // AI speed
                                    // Left paddle (Player 1): ADC0 if enabled, otherwise AI
#if PONG_PLAYERS >= 1
        {
            static int32_t p1_filt = -1;
            uint16_t raw = adc_read_u12(PONG_ADC0_INPUT);
            if (p1_filt < 0)
                p1_filt = ((int32_t)raw) << 8;
            // low-pass filter
            p1_filt += (((int32_t)raw << 8) - p1_filt) >> PONG_FILTER_SHIFT;
            int32_t v = p1_filt >> 8; // 0..4095
            p1_y = map_adc_to_pos(v, top, bottom, paddle_h);
        }
#else
        if (p1_y + paddle_h / 2 < ball_y)
            p1_y += paddle_speed;
        else if (p1_y + paddle_h / 2 > ball_y)
            p1_y -= paddle_speed;
#endif

        // Right paddle (Player 2): ADC1 if two players, otherwise AI
#if PONG_PLAYERS >= 2
        {
            static int32_t p2_filt = -1;
            uint16_t raw = adc_read_u12(PONG_ADC1_INPUT);
            if (p2_filt < 0)
                p2_filt = ((int32_t)raw) << 8;
            p2_filt += (((int32_t)raw << 8) - p2_filt) >> PONG_FILTER_SHIFT;
            int32_t v = p2_filt >> 8; // 0..4095
            p2_y = map_adc_to_pos(v, top, bottom, paddle_h);
        }
#else
        if (p2_y + paddle_h / 2 < ball_y)
            p2_y += paddle_speed;
        else if (p2_y + paddle_h / 2 > ball_y)
            p2_y -= paddle_speed;
#endif

        // Clamp paddles
        if (p1_y < top)
            p1_y = top;
        if (p1_y + paddle_h > bottom)
            p1_y = bottom - paddle_h;
        if (p2_y < top)
            p2_y = top;
        if (p2_y + paddle_h > bottom)
            p2_y = bottom - paddle_h;

        // Move ball
        ball_x += vx;
        ball_y += vy;

        // Collide with top/bottom
        if (ball_y <= top)
        {
            ball_y = top;
            vy = -vy;
        }
        else if (ball_y + ball_size - 1 >= bottom)
        {
            ball_y = bottom - (ball_size - 1);
            vy = -vy;
        }

        // Left paddle collision
        int p1_x = left + 4;
        if (ball_x <= p1_x + paddle_w && ball_x + ball_size >= p1_x)
        {
            if (ball_y + ball_size >= p1_y && ball_y <= p1_y + paddle_h)
            {
                ball_x = p1_x + paddle_w; // nudge out
                vx = (vx < 0) ? -vx : vx;
                vx = vx == 0 ? 2 : vx;
            }
        }
        // Right paddle collision
        int p2_x = right - 4 - paddle_w;
        if (ball_x + ball_size >= p2_x && ball_x <= p2_x + paddle_w)
        {
            if (ball_y + ball_size >= p2_y && ball_y <= p2_y + paddle_h)
            {
                ball_x = p2_x - ball_size; // nudge out
                vx = (vx > 0) ? -vx : vx;
                vx = vx == 0 ? -2 : vx;
            }
        }

        // Score if passes paddles; reset to center with direction to scorer
        if (ball_x < left)
        {
            p2_score++;
            ball_x = (vx0 + vx1 - ball_size + 1) / 2;
            ball_y = (vy0 + vy1 - ball_size + 1) / 2;
            vx = 2;
            vy = (frame & 1) ? 1 : -1;
        }
        else if (ball_x + ball_size > right)
        {
            p1_score++;
            ball_x = (vx0 + vx1 - ball_size + 1) / 2;
            ball_y = (vy0 + vy1 - ball_size + 1) / 2;
            vx = -2;
            vy = (frame & 1) ? -1 : 1;
        }

        // Draw arena border
        fb_rect(fb, left, top, right, bottom, col);

        // Center dashed line across the full viewframe height (inside 2px border)
        const int midx = (left + right) / 2; // same as (vx0+vx1)/2 with symmetric margins
        const int line_top = vy0 + 2;
        const int line_bottom = vy1 - 2;
        for (int yline = line_top; yline <= line_bottom; yline += 10)
            fb_vline(fb, midx, yline, yline + 5, col);

        // Draw paddles
        fb_fill_rect(fb, p1_x, p1_y, p1_x + paddle_w - 1, p1_y + paddle_h - 1, col);
        fb_fill_rect(fb, p2_x, p2_y, p2_x + paddle_w - 1, p2_y + paddle_h - 1, col);

        // Draw ball
        fb_fill_rect(fb, ball_x, ball_y, ball_x + ball_size - 1, ball_y + ball_size - 1, col);

        // Draw scores inside the main play border in white for visibility
        // Keeping it minimal: single digit each side
        char score_buf[8];
        const int scale = 2;
        const uint8_t white = 0xF;
        int score_y = top + 4; // inside arena border
        score_buf[0] = '0' + (p1_score % 10);
        score_buf[1] = '\0';
        fb_draw_text_scaled_color(fb, midx - 20, score_y, score_buf, scale, white);
        score_buf[0] = '0' + (p2_score % 10);
        fb_draw_text_scaled_color(fb, midx + 12, score_y, score_buf, scale, white);

        // Request swap at vblank
        fb_swap_pending = true;
        while (fb_swap_pending)
        {
            tight_loop_contents();
        }
        frame++;
#endif
    }
}

int main()
{
    initialize();

#if defined(MODE_PONG)
    pong_adc_init();
#endif

    generate_sine_table(wav_table, table_len);

    pio_init();
    init_luts();
    build_word_lut(wav_table, table_len);
    init_line_template(blank, wav_table, table_len);
    init_line_template(equalizing, wav_table, table_len);
    init_line_template(broad, wav_table, table_len);
    init_line_template(double_buffer[0], wav_table, table_len);
    init_line_template(double_buffer[1], wav_table, table_len);

    // Initialize framebuffers to darkest black for maximum contrast
    for (int y = 0; y < FB_H; ++y)
    {
        for (int x = 0; x < FB_W_BYTES; ++x)
        {
            fb0[y][x] = 0x00; // both nibbles = 0 (darkest)
            fb1[y][x] = 0x00;
        }
    }
    (void)update_active_area(double_buffer[current_buffer], wav_table, table_len, current_line++,
                             (const uint8_t (*)[FB_W_BYTES])front_fb);
    int length = LINE_WORDS; // fixed words per scanline (sync+back+active+front)
    printf("Idx after active: %d\n", length);
    fill_blank(blank, wav_table, table_len);
    fill_equalizing_line(equalizing, wav_table, table_len);
    fill_broad_sync_line(broad, wav_table, table_len);

    printf("Starting DMA transfer of length %d\n", length);
    start_dma(double_buffer[current_buffer], length);

    // Launch core1 to render the next frame into back buffer and request swaps
    multicore_launch_core1(core1_entry);

    while (1)
    {
        tight_loop_contents();
    }

    return 0;
}
