// SPDX-License-Identifier: GPL-2.0-only
//
// se_test.c - the SE board's screen conversion (src/alice/se/se_screen.c) on
// a PC: a Workbench-like test frame converted and checked. Expect "ALL OK".

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "se_screen.h"

#define FW 800
#define FH 286

static uint32_t frame[FW * FH * 2];
static uint8_t screen[SE_SCREEN_BYTES];
static uint8_t shadow[SE_SCREEN_BYTES];
static int failures;

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static int pixel(const uint8_t *s, int x, int y)
{
    return (s[y * SE_ROW_BYTES + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static int blackIn(const uint8_t *s, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            n += pixel(s, x, y);
        }
    }
    return n;
}

static void fill(int x0, int y0, int x1, int y1, uint32_t rgb)
{
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            frame[y * FW + x] = rgb;
        }
    }
}

// A PAL Workbench in the chipset's frame: grey ($AAA) at 98,18 640 x 256 in a
// black border, a white title bar with black text-like marks, a blue ($68B)
// box.
static void workbench(void)
{
    fill(0, 0, FW, FH, 0x000000);
    fill(98, 18, 98 + 640, 18 + 256, 0xaaaaaa);
    fill(98, 18, 98 + 640, 18 + 11, 0xffffff);
    for (int i = 0; i < 20; i++) {
        fill(98 + 8 + i * 12, 18 + 2, 98 + 8 + i * 12 + 6, 18 + 9, 0x000000);
    }
    fill(98 + 100, 18 + 60, 98 + 300, 18 + 160, 0x6688bb);
}

int main(int argc, char **argv)
{
    struct SeSource src = {
        .pixels = frame, .pitch = FW, .width = FW, .height = FH,
        .x = 98, .y = 18, .w = 640, .h = 256,
    };

    workbench();
    seScreenConvert(&src, SE_FIT_STRETCH, SE_TONE_LINEAR, screen);

    // the title bar: 11 lines become 14 or 15 rows; its white between marks
    // (the marks are on lines 2-8: SE rows 3-11)
    check(blackIn(screen, 0, 0, 512, 2) == 0, "title bar: white above the marks");
    check(blackIn(screen, 0, 5, 512, 6) > 80 && blackIn(screen, 0, 5, 512, 6) < 110, "title bar: 20 marks of 6 pixels, 0.8 across: about 96 black");
    check(pixel(screen, 511, 5) == 0, "title bar: white at the right end");
    // the grey desktop: about a third of its pixels black
    int grey = blackIn(screen, 400, 250, 500, 340);
    check(grey > 9000 * 25 / 100 && grey < 9000 * 42 / 100, "grey $AAA dithered to about one pixel in three black");
    // the blue box: about half black
    int blue = blackIn(screen, 100, 100, 220, 190);
    check(blue > 10800 * 40 / 100 && blue < 10800 * 60 / 100, "blue $68B dithered to about half black");
    // the border is outside the window: nothing of it shows
    check(blackIn(screen, 0, 20, 1, 340) <= 160, "the window fills the screen: the left column is dithered grey, not a black border");

    // a still picture converts to the same bits
    static uint8_t again[SE_SCREEN_BYTES];
    seScreenConvert(&src, SE_FIT_STRETCH, SE_TONE_LINEAR, again);
    check(memcmp(screen, again, sizeof again) == 0, "the same frame gives the same bits (ordered dither)");

    // the HDMI card's B8G8R8A8 surfaces (bytes B,G,R,A: the word 0xBBGGRRAA) give the same bits
    static uint32_t bgra[FW * FH];
    for (int i = 0; i < FW * FH; i++) {
        uint32_t c = frame[i] | 0xff000000u;
        bgra[i] = __builtin_bswap32(c);
    }
    struct SeSource bsrc = src;
    bsrc.pixels = bgra;
    bsrc.bgra = 1;
    seScreenConvert(&bsrc, SE_FIT_STRETCH, SE_TONE_LINEAR, again);
    check(memcmp(screen, again, sizeof again) == 0, "a B8G8R8A8 picture gives the bits of the same A8R8G8B8 one");

    // change tracking
    uint32_t dirty[SE_DIRTY_WORDS] = { 0 };
    int n = seScreenMark(screen, shadow, dirty, 0);
    check(n == SE_SCREEN_H, "first mark: every row changed");
    memset(dirty, 0, sizeof dirty);
    n = seScreenMark(screen, shadow, dirty, 1);
    check(n == 0, "same screen again: no row changed");
    fill(98 + 400, 18 + 200, 98 + 410, 18 + 201, 0x000000);     // one short black line, Amiga row 200
    seScreenConvert(&src, SE_FIT_STRETCH, SE_TONE_LINEAR, screen);
    n = seScreenMark(screen, shadow, dirty, 1);
    check(n >= 1 && n <= 2, "one Amiga line changed: one or two SE rows sent");
    int y = 0;
    while (y * 256 / SE_SCREEN_H < 200) {
        y++;
    }
    check((dirty[y >> 5] >> (y & 31)) & 1, "...and they are the rows under it");

    // pixel for pixel
    src.pan_x = 0;
    src.pan_y = 0;
    seScreenConvert(&src, SE_FIT_CROP, SE_TONE_LINEAR, screen);
    check(pixel(screen, 8, 3) == 1 && pixel(screen, 14, 3) == 0, "crop: the title bar's marks at their own pixels");
    check(blackIn(screen, 0, 256, 512, 342) == 512 * 86, "crop: below a 256-line window, black");

    // an interlaced frame, 572 rows woven from two fields
    src.height = FH * 2;
    src.y = 36;
    src.h = 512;
    for (int i = 0; i < FW * FH * 2; i++) {
        frame[i] = 0xffffff;
    }
    seScreenConvert(&src, SE_FIT_STRETCH, SE_TONE_LINEAR, screen);
    check(blackIn(screen, 0, 0, 512, 342) == 0, "interlaced white frame: all white");

    // the default fit and tone: a PAL Workbench on the SE
    src.height = FH;
    src.y = 18;
    src.h = 256;
    workbench();
    seScreenConvert(&src, SE_FIT_SCALE, SE_TONE_MAC, screen);
    check(blackIn(screen, 0, 0, 512, 43) == 512 * 43 && blackIn(screen, 0, 299, 512, 342) == 512 * 43,
          "scale: 256 lines 1:1, centred: 43 black rows above and below");
    check(blackIn(screen, 400, 200, 500, 290) == 0, "mac tone: the grey desktop is white");
    int marks = blackIn(screen, 0, 43 + 4, 512, 43 + 5);
    check(marks == 100, "scale: the title bar's 20 marks of 6 pixels become 5 solid pixels each (100 black)");
    int blue2 = blackIn(screen, 100, 120, 220, 180);
    check(blue2 > 7200 * 15 / 100 && blue2 < 7200 * 35 / 100, "mac tone: the blue box a light grey (about a quarter black)");
    // a one-pixel black line across white survives 640 -> 512
    fill(98, 18, 98 + 640, 18 + 256, 0xffffff);
    for (int y = 18; y < 18 + 256; y++) {
        frame[y * FW + 98 + 321] = 0x000000;    // a vertical line, one pixel wide
    }
    seScreenConvert(&src, SE_FIT_SCALE, SE_TONE_MAC, screen);
    check(blackIn(screen, 0, 100, 512, 101) == 1, "scale: a one-pixel vertical line stays one solid pixel");
    // an interlaced 640 x 342 screen fills the SE line for line
    src.height = FH * 2;
    src.y = 36;
    src.h = 342;
    for (int i = 0; i < FW * FH * 2; i++) {
        frame[i] = 0xffffff;
    }
    for (int x = 98; x < 98 + 640; x++) {
        frame[(36 + 341) * FW + x] = 0x000000;     // its last line black
    }
    seScreenConvert(&src, SE_FIT_SCALE, SE_TONE_MAC, screen);
    check(blackIn(screen, 0, 341, 512, 342) == 512 && blackIn(screen, 0, 0, 512, 341) == 0,
          "scale: a 342-line interlaced screen fills the SE, its last line on the SE's last row");
    src.height = FH;

    if (argc > 1) {
        workbench();
        src.height = FH;
        src.y = 18;
        src.h = 256;
        seScreenConvert(&src, SE_FIT_SCALE, SE_TONE_MAC, screen);
        FILE *f = fopen(argv[1], "wb");
        if (f) {
            fprintf(f, "P4\n512 342\n");
            fwrite(screen, 1, sizeof screen, f);
            fclose(f);
            printf("wrote %s\n", argv[1]);
        }
    }

    // SE_TONE_CRISP (the HDMI card's SE part): black or white, never a dither. Four bands of 64 columns:
    // dark grey $666, the blue $68B, Workbench grey $AAA, white.
    {
        static uint32_t card[512 * 8];
        static const uint32_t band[4] = { 0x666666, 0x6688BB, 0xAAAAAA, 0xFFFFFF };
        for (int i = 0; i < 512 * 8; i++) {
            card[i] = band[(i % 512) / 128];
        }
        struct SeSource csrc = { .pixels = card, .pitch = 512, .width = 512, .height = 8,
                                 .x = 0, .y = 0, .w = 512, .h = 8, .pan_x = 0, .pan_y = 0 };
        seScreenConvert(&csrc, SE_FIT_CROP, SE_TONE_CRISP, screen);
        check(blackIn(screen, 0, 0, 128, 8) == 128 * 8, "crisp: dark grey all black");
        check(blackIn(screen, 128, 0, 256, 8) == 128 * 8, "crisp: the blue all black (white text stays readable)");
        check(blackIn(screen, 256, 0, 384, 8) == 0, "crisp: Workbench grey all white");
        check(blackIn(screen, 384, 0, 512, 8) == 0, "crisp: white all white");
        seScreenConvert(&csrc, SE_FIT_CROP, SE_TONE_MAC, screen);
        int dark = blackIn(screen, 0, 0, 128, 8);
        check(dark > 0 && dark < 128 * 8, "mac tone: dark grey dithered (what se.cardtone=dither keeps)");
    }

    printf(failures ? "%d FAILED\n" : "ALL OK\n", failures);
    return failures ? 1 : 0;
}
