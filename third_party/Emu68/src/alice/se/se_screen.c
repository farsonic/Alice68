// SPDX-License-Identifier: GPL-2.0-only
//
// se_screen.c - the AGA picture as a Macintosh SE shows it (se_screen.h).
// Host-independent: tools/se-test builds it on a PC. The story is in
// docs/SE-BRINGUP.md, step 6.

#include "se_screen.h"

// The 8 x 8 Bayer matrix, 0-63. A pixel is white when its luminance is above
// the cell's threshold, 4 * cell + 2: black stays black, white stays white,
// and Workbench's grey ($AAA) comes out two pixels in three white.
static const uint8_t BAYER[8][8] = {
    {  0, 32,  8, 40,  2, 34, 10, 42 },
    { 48, 16, 56, 24, 50, 18, 58, 26 },
    { 12, 44,  4, 36, 14, 46,  6, 38 },
    { 60, 28, 52, 20, 62, 30, 54, 22 },
    {  3, 35, 11, 43,  1, 33,  9, 41 },
    { 51, 19, 59, 27, 49, 17, 57, 25 },
    { 15, 47,  7, 39, 13, 45,  5, 37 },
    { 63, 31, 55, 23, 61, 29, 53, 21 },
};

// The tone curve: SE_TONE_MAC maps luminance 48 and below to black, 160 and
// above to white and stretches what lies between (Workbench's $AAA grey is
// white, its $68B blue about one pixel in four black).
static uint8_t toneOf(int luma, int tone)
{
    if (tone == SE_TONE_CRISP) {            // 0 or 255: no cell of the matrix turns either over
        return luma >= SE_CRISP_CUT ? 255 : 0;
    }
    if (tone != SE_TONE_MAC) {
        return (uint8_t)luma;
    }
    if (luma <= 48) {
        return 0;
    }
    if (luma >= 160) {
        return 255;
    }
    return (uint8_t)(((luma - 48) * 255) / (160 - 48));
}

// One source row's tone across the window, black outside the frame.
static void lumaRow(const struct SeSource *src, int sy, int x0, int count, int tone, uint8_t *luma)
{
    if (sy < 0 || sy >= src->height) {
        for (int i = 0; i < count; i++) {
            luma[i] = 0;
        }
        return;
    }
    const uint32_t *row = src->pixels + (long)sy * src->pitch;
    for (int i = 0; i < count; i++) {
        int sx = x0 + i;
        if (sx < 0 || sx >= src->width) {
            luma[i] = 0;
        } else {
            uint32_t px = src->bgra ? __builtin_bswap32(row[sx]) : row[sx];
            luma[i] = (uint8_t)toneOf(SE_LUMA(px), tone);
        }
    }
}

// Several source pixels (or rows) made one: dark ink wins, so a stroke one
// pixel wide survives the reduction instead of turning into a grey dither;
// anything else is averaged.
#define INK 96

static uint8_t reduceSpan(const uint8_t *v, int count, int step)
{
    int sum = 0;
    int low = 255;
    for (int i = 0; i < count; i++) {
        int x = v[i * step];
        sum += x;
        if (x < low) {
            low = x;
        }
    }
    return (uint8_t)(low < INK ? low : sum / count);
}

// One SE row from its luminance (SE_SCREEN_W values), dithered.
static void ditherRow(const uint8_t *luma, int y, uint8_t *out)
{
    const uint8_t *cells = BAYER[y & 7];
    for (int b = 0; b < SE_ROW_BYTES; b++) {
        uint8_t bits = 0;
        for (int k = 0; k < 8; k++) {
            int x = b * 8 + k;
            if (luma[x] <= cells[x & 7] * 4 + 2) {
                bits |= (uint8_t)(0x80 >> k);       // 1 is black on the SE
            }
        }
        out[b] = bits;
    }
}

// The widest window SE_FIT_SCALE takes: an interlaced overscan screen's.
#define MAX_WINDOW_W 1024
// The most source rows one SE row covers (a 1024-row window on 342 rows).
#define MAX_SPAN_ROWS 4

// A source row reduced to SE_SCREEN_W across: each SE pixel from the window
// pixels it covers (reduceSpan); a window as narrow as the SE or narrower is
// taken pixel for pixel, centred.
static void acrossRow(const struct SeSource *src, int sy, int w, int tone, uint8_t *se_luma)
{
    static uint8_t source_luma[MAX_WINDOW_W];
    if (w <= SE_SCREEN_W) {
        int left = (SE_SCREEN_W - w) / 2;
        lumaRow(src, sy, src->x - left, SE_SCREEN_W, tone, se_luma);
        for (int x = 0; x < SE_SCREEN_W; x++) {
            if (x < left || x >= left + w) {
                se_luma[x] = 0;
            }
        }
        return;
    }
    lumaRow(src, sy, src->x, w, tone, source_luma);
    for (int x = 0; x < SE_SCREEN_W; x++) {
        int sx0 = (x * w) / SE_SCREEN_W;
        int sx1 = ((x + 1) * w) / SE_SCREEN_W;
        if (sx1 <= sx0) {
            sx1 = sx0 + 1;
        }
        se_luma[x] = reduceSpan(source_luma + sx0, sx1 - sx0, 1);
    }
}

void seScreenConvert(const struct SeSource *src, int fit, int tone, uint8_t *out)
{
    static uint8_t se_luma[SE_SCREEN_W];
    static uint8_t rows[MAX_SPAN_ROWS][SE_SCREEN_W];
    int w = src->w;
    int h = src->h;

    if (w < 1 || h < 1) {
        for (int i = 0; i < SE_SCREEN_BYTES; i++) {
            out[i] = 0;
        }
        return;
    }
    if (w > MAX_WINDOW_W) {
        w = MAX_WINDOW_W;
    }

    if (fit == SE_FIT_CROP) {
        for (int y = 0; y < SE_SCREEN_H; y++) {
            int wy = y + src->pan_y;
            if (wy < h) {
                lumaRow(src, src->y + wy, src->x + src->pan_x, SE_SCREEN_W, tone, se_luma);
            } else {
                lumaRow(src, -1, 0, SE_SCREEN_W, tone, se_luma);
            }
            // columns past the window's right edge are black too
            for (int x = w - src->pan_x; x < SE_SCREEN_W; x++) {
                if (x >= 0) {
                    se_luma[x] = 0;
                }
            }
            ditherRow(se_luma, y, out + y * SE_ROW_BYTES);
        }
        return;
    }

    if (fit == SE_FIT_STRETCH) {
        int last_sy = -1;
        for (int y = 0; y < SE_SCREEN_H; y++) {
            int sy = (y * h) / SE_SCREEN_H;
            if (sy != last_sy) {
                acrossRow(src, src->y + sy, w, tone, se_luma);
                last_sy = sy;
            }
            ditherRow(se_luma, y, out + y * SE_ROW_BYTES);
        }
        return;
    }

    // SE_FIT_SCALE: lines 1:1 when they fit, centred; reduced when they do not
    if (h <= SE_SCREEN_H) {
        int top = (SE_SCREEN_H - h) / 2;
        for (int y = 0; y < SE_SCREEN_H; y++) {
            int wy = y - top;
            if (wy >= 0 && wy < h) {
                acrossRow(src, src->y + wy, w, tone, se_luma);
            } else {
                acrossRow(src, -1, w, tone, se_luma);
            }
            ditherRow(se_luma, y, out + y * SE_ROW_BYTES);
        }
        return;
    }
    for (int y = 0; y < SE_SCREEN_H; y++) {
        int sy0 = (y * h) / SE_SCREEN_H;
        int sy1 = ((y + 1) * h) / SE_SCREEN_H;
        if (sy1 <= sy0) {
            sy1 = sy0 + 1;
        }
        if (sy1 - sy0 > MAX_SPAN_ROWS) {
            sy1 = sy0 + MAX_SPAN_ROWS;
        }
        for (int r = 0; r < sy1 - sy0; r++) {
            acrossRow(src, src->y + sy0 + r, w, tone, rows[r]);
        }
        for (int x = 0; x < SE_SCREEN_W; x++) {
            se_luma[x] = reduceSpan(&rows[0][x], sy1 - sy0, SE_SCREEN_W);
        }
        ditherRow(se_luma, y, out + y * SE_ROW_BYTES);
    }
}

int seScreenMark(const uint8_t *screen, uint8_t *shadow, uint32_t *dirty, int valid)
{
    int changed = 0;
    for (int y = 0; y < SE_SCREEN_H; y++) {
        const uint8_t *a = screen + y * SE_ROW_BYTES;
        uint8_t *b = shadow + y * SE_ROW_BYTES;
        int differs = !valid;
        for (int i = 0; i < SE_ROW_BYTES && !differs; i++) {
            differs = a[i] != b[i];
        }
        if (differs) {
            for (int i = 0; i < SE_ROW_BYTES; i++) {
                b[i] = a[i];
            }
            __atomic_fetch_or(&dirty[y >> 5], 1u << (y & 31), __ATOMIC_RELEASE);
            changed++;
        }
    }
    return changed;
}
