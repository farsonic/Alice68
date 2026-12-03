// SPDX-License-Identifier: GPL-2.0-only
//
// se_screen.h - the AGA picture as a Macintosh SE shows it: 512 x 342 pixels,
// one bit each, 64 bytes a row, bit 7 of a byte the leftmost pixel and 1 black
// (the SE's own screen buffer layout). Host-independent: tools/se-test builds
// it on a PC. The story is in docs/SE-BRINGUP.md.

#ifndef ALICE_SE_SCREEN_H
#define ALICE_SE_SCREEN_H

#include <stdint.h>

#define SE_SCREEN_W         512
#define SE_SCREEN_H         342
#define SE_ROW_BYTES        64
#define SE_SCREEN_BYTES     (SE_ROW_BYTES * SE_SCREEN_H)
#define SE_DIRTY_WORDS      ((SE_SCREEN_H + 31) / 32)

// How the Amiga's window is put on the SE's screen.
enum SeFit {
    SE_FIT_SCALE,       // the whole window on the screen: 640 across becomes 512 (dark ink kept), lines
                        // 1:1 when there are 342 or fewer (centred), reduced the same way when more
    SE_FIT_CROP,        // pixel for pixel: 512 x 342 of the window from (pan_x, pan_y)
    SE_FIT_STRETCH,     // the whole window stretched to 512 x 342 (640 x 256: 0.8 across, 1.34 down)
};

// How the Amiga's colours become the SE's black and white.
enum SeTone {
    SE_TONE_MAC,        // light colours white, dark ones black, the rest dithered between: Workbench's
                        // grey desktop comes out white and its blue a light grey, as on a Mac
    SE_TONE_LINEAR,     // the luminance as it is, dithered
    SE_TONE_CRISP,      // black or white, cut at SE_CRISP_CUT, no dither: an RTG desktop shown 1:1 (the
                        // HDMI card's SE part), whose icons, frames and text then come out sharp, as a
                        // Macintosh draws them; a blue selection bar goes black under its white text
};
#define SE_CRISP_CUT 140    // luminance at and above which SE_TONE_CRISP is white

// The part of an AGA frame (0x00RRGGBB words) that is shown.
struct SeSource {
    const uint32_t *pixels;     // the frame
    int pitch;                  // words from one row to the next
    int width;                  // the frame's size, to clip the window to
    int height;
    int x;                      // the window
    int y;
    int w;
    int h;
    int pan_x;                  // SE_FIT_CROP only
    int pan_y;
    int bgra;                   // 1: the words are B8G8R8A8 in memory (0xBBGGRRAA), not 0x..RRGGBB
};

// Converts the window into an SE screen (SE_SCREEN_BYTES at out), with an
// ordered (Bayer 8 x 8) dither: a still picture gives the same bits every
// frame, so only rows that really change are sent to the SE.
void seScreenConvert(const struct SeSource *src, int fit, int tone, uint8_t *out);

// Compares a converted screen with the copy of what the SE has (shadow),
// copies the rows that differ into it and sets their bits in dirty (bit y & 31
// of word y >> 5). With valid 0 every row counts as changed. Returns how many
// rows changed.
int seScreenMark(const uint8_t *screen, uint8_t *shadow, uint32_t *dirty, int valid);

// The luminance (0-255) the dither works from, of one 0x00RRGGBB pixel.
static inline int SE_LUMA(uint32_t rgb)
{
    return (int)((((rgb >> 16) & 0xff) * 77 + ((rgb >> 8) & 0xff) * 150 + (rgb & 0xff) * 29) >> 8);
}

#endif // ALICE_SE_SCREEN_H
