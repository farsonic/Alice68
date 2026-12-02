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

// One source row's luminance across the window, black outside the frame.
static void lumaRow(const struct SeSource *src, int sy, int x0, int count, uint8_t *luma)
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
        luma[i] = (sx < 0 || sx >= src->width) ? 0 : (uint8_t)SE_LUMA(row[sx]);
    }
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

void seScreenConvert(const struct SeSource *src, int fit, uint8_t *out)
{
    static uint8_t source_luma[MAX_WINDOW_W];
    static uint8_t se_luma[SE_SCREEN_W];
    int w = src->w;
    int h = src->h;

    if (w < 1 || h < 1) {
        for (int i = 0; i < SE_SCREEN_BYTES; i++) {
            out[i] = 0;
        }
        return;
    }

    if (fit == SE_FIT_CROP) {
        for (int y = 0; y < SE_SCREEN_H; y++) {
            int wy = y + src->pan_y;
            if (wy < h) {
                lumaRow(src, src->y + wy, src->x + src->pan_x, SE_SCREEN_W, se_luma);
            } else {
                lumaRow(src, -1, 0, SE_SCREEN_W, se_luma);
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

    if (w > MAX_WINDOW_W) {
        w = MAX_WINDOW_W;
    }
    int last_sy = -1;
    for (int y = 0; y < SE_SCREEN_H; y++) {
        int sy = (y * h) / SE_SCREEN_H;
        if (sy != last_sy) {
            lumaRow(src, src->y + sy, src->x, w, source_luma);
            // each SE pixel the average of the window's pixels it covers
            for (int x = 0; x < SE_SCREEN_W; x++) {
                int sx0 = (x * w) / SE_SCREEN_W;
                int sx1 = ((x + 1) * w) / SE_SCREEN_W;
                if (sx1 <= sx0) {
                    sx1 = sx0 + 1;
                }
                int sum = 0;
                for (int sx = sx0; sx < sx1; sx++) {
                    sum += source_luma[sx];
                }
                se_luma[x] = (uint8_t)(sum / (sx1 - sx0));
            }
            last_sy = sy;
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
