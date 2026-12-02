// SPDX-License-Identifier: GPL-2.0-only
//
// alice_se.c - the Macintosh SE as Alice68's board (alice68.board=se): a
// Raspberry Pi on a PiStorm in the SE's 68000 socket, the Amiga in the Pi and
// its picture on the SE's own 512 x 342 screen. The story, step by step, is in
// docs/SE-BRINGUP.md.
//
// Core 3 (the chipset loop) hands each finished frame over (aliceSeFrame);
// core 2 converts it into the SE's one bit per pixel (se_screen.c), finds the
// rows that changed and sends only those (aliceSeService). On a bench kernel
// (ALICE68_BENCH, QEMU's Raspberry Pi 3) they go to the Pi's frame buffer,
// so the bench shows what the SE would show; the SE's own bus comes next.
//
// Options (cmdline.txt):
//   alice68.board=se       the SE board (alice68.board=solo, the default, is the Pi alone)
//   se.fit=scale|crop      the Amiga's window scaled to 512 x 342 (default), or pixel for pixel
//   se.window=X,Y,W,H      the window, in the chipset's 800 x 286 frame (default 98,18,640,256:
//                          a PAL Workbench); doubled down the frame when it is interlaced
//   se.pan=X,Y             where se.fit=crop starts in the window

#include <stdint.h>
#include "se_screen.h"

extern void kprintf(const char *format, ...);
extern const char *alice_bootargs(void);

int alice_board_se;

static int se_fit = SE_FIT_SCALE;
static int win_x = 98;
static int win_y = 18;
static int win_w = 640;
static int win_h = 256;
static int pan_x;
static int pan_y;

// the frame core 3 handed over: stable for 20 ms after it is published
static const uint32_t *volatile frame_now;
static volatile int frame_woven;
static volatile uint32_t frame_seq;
static uint32_t frame_done;

static uint8_t screen[SE_SCREEN_BYTES] __attribute__((aligned(16)));
static uint8_t shadow[SE_SCREEN_BYTES] __attribute__((aligned(16)));
static uint32_t dirty[SE_DIRTY_WORDS];
static int shadow_valid;
static uint32_t frames_converted;
static uint32_t rows_sent;

// The value after "key=" in the boot arguments, or 0.
static const char *bootValue(const char *key)
{
    const char *args = alice_bootargs();
    int len = 0;
    while (key[len]) {
        len++;
    }
    for (const char *s = args; *s; s++) {
        if (s != args && s[-1] != ' ') {
            continue;
        }
        int i = 0;
        while (i < len && s[i] == key[i]) {
            i++;
        }
        if (i == len && s[len] == '=') {
            return s + len + 1;
        }
    }
    return 0;
}

static int wordIs(const char *value, const char *word)
{
    int i = 0;
    while (word[i] && value[i] == word[i]) {
        i++;
    }
    return !word[i] && (!value[i] || value[i] == ' ' || value[i] == '\n' || value[i] == ',');
}

// Up to count decimal numbers separated by commas; returns how many were read.
static int readNumbers(const char *value, int *out, int count)
{
    int n = 0;
    while (n < count) {
        int v = 0;
        int digits = 0;
        while (*value >= '0' && *value <= '9') {
            v = v * 10 + (*value++ - '0');
            digits++;
        }
        if (!digits) {
            break;
        }
        out[n++] = v;
        if (*value != ',') {
            break;
        }
        value++;
    }
    return n;
}

void aliceSeOptions(void)
{
    const char *v = bootValue("alice68.board");
    alice_board_se = v && wordIs(v, "se");
    if (!alice_board_se) {
        return;
    }
    if ((v = bootValue("se.fit")) && wordIs(v, "crop")) {
        se_fit = SE_FIT_CROP;
    }
    if ((v = bootValue("se.window"))) {
        int n[4];
        if (readNumbers(v, n, 4) == 4 && n[2] > 0 && n[3] > 0) {
            win_x = n[0];
            win_y = n[1];
            win_w = n[2];
            win_h = n[3];
        }
    }
    if ((v = bootValue("se.pan"))) {
        int n[2];
        if (readNumbers(v, n, 2) == 2) {
            pan_x = n[0];
            pan_y = n[1];
        }
    }
    kprintf("[SE] board: Macintosh SE, screen 512 x 342: %s the window %dx%d at %d,%d\n",
            se_fit == SE_FIT_CROP ? "pixel for pixel from" : "scaled from", win_w, win_h, win_x, win_y);
}

// Core 3, once a frame: the finished frame (AGA_OUT_W x AGA_OUT_H, or twice
// as many rows when woven from an interlaced screen's two fields).
void aliceSeFrame(const uint32_t *frame, int woven)
{
    if (!alice_board_se) {
        return;
    }
    frame_now = frame;
    frame_woven = woven;
    __atomic_add_fetch(&frame_seq, 1, __ATOMIC_RELEASE);
}

#ifdef ALICE68_BENCH
// The bench: the SE's screen drawn into the Pi's frame buffer (16 bits a
// pixel), in the middle, with a grey line round it.
extern void *framebuffer;
extern uint32_t pitch;
extern uint32_t fb_width;
extern uint32_t fb_height;

static void benchRow(int y, const uint8_t *bits)
{
    if (!framebuffer || fb_width < SE_SCREEN_W + 2 || fb_height < SE_SCREEN_H + 2) {
        return;
    }
    uint32_t ox = (fb_width - SE_SCREEN_W) / 2;
    uint32_t oy = (fb_height - SE_SCREEN_H) / 2;
    uint16_t *p = (uint16_t *)((uintptr_t)framebuffer + pitch * (oy + y)) + ox;
    for (int x = 0; x < SE_SCREEN_W; x++) {
        p[x] = (bits[x >> 3] & (0x80 >> (x & 7))) ? 0x0000 : 0xffff;
    }
}

extern volatile int frf_bootlog_on;

// Once a second: the whole picture again (the bench's screenshots may come
// at any moment) and how far the SE's screen has got, in the log.
static void benchTick(void)
{
    static uint64_t next;
    static uint32_t frames_before;
    static uint32_t rows_before;
    uint64_t now;
    uint64_t hz;
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(now));
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    if (now < next || !shadow_valid) {
        return;
    }
    next = now + hz;
    for (int w = 0; w < SE_DIRTY_WORDS; w++) {
        __atomic_store_n(&dirty[w], 0xffffffffu, __ATOMIC_RELEASE);
    }
    static int seconds;
    if (++seconds % 10 == 0) {
        kprintf("[SE] bench: %u frames converted (%u in the last 10 s), %u rows sent (%u)\n",
                frames_converted, frames_converted - frames_before, rows_sent, rows_sent - rows_before);
        frames_before = frames_converted;
        rows_before = rows_sent;
    }
}

static void benchFrame(void)
{
    static int framed;
    benchTick();
    if (framed || !shadow_valid || !framebuffer || fb_width < SE_SCREEN_W + 2 || fb_height < SE_SCREEN_H + 2) {
        return;
    }
    framed = 1;
    // the splash's boot log stops drawing: the frame buffer is the SE's screen now
    frf_bootlog_on = 0;
    uint32_t ox = (fb_width - SE_SCREEN_W) / 2;
    uint32_t oy = (fb_height - SE_SCREEN_H) / 2;
    uint16_t grey = __builtin_bswap16(0x8410);      // the frame buffer is little-endian
    for (uint32_t y = 0; y < fb_height; y++) {
        uint16_t *p = (uint16_t *)((uintptr_t)framebuffer + pitch * y);
        for (uint32_t x = 0; x < fb_width; x++) {
            int inside = x >= ox && x < ox + SE_SCREEN_W && y >= oy && y < oy + SE_SCREEN_H;
            int edge = x + 1 >= ox && x <= ox + SE_SCREEN_W && y + 1 >= oy && y <= oy + SE_SCREEN_H;
            if (!inside) {
                p[x] = edge ? grey : 0;
            }
        }
    }
}
#endif

static void sendRow(int y, const uint8_t *bits)
{
#ifdef ALICE68_BENCH
    benchRow(y, bits);
#else
    (void)y;
    (void)bits;
#endif
    rows_sent++;
}

// Core 2, every turn of its loop.
void aliceSeService(void)
{
    if (!alice_board_se) {
        return;
    }
    uint32_t seq = __atomic_load_n(&frame_seq, __ATOMIC_ACQUIRE);
    if (seq != frame_done) {
        frame_done = seq;
        int woven = frame_woven;
        struct SeSource src = {
            .pixels = frame_now,
            .pitch = 800,
            .width = 800,
            .height = woven ? 572 : 286,
            .x = win_x,
            .y = woven ? win_y * 2 : win_y,
            .w = win_w,
            .h = woven ? win_h * 2 : win_h,
            .pan_x = pan_x,
            .pan_y = pan_y,
        };
        if (src.pixels) {
            seScreenConvert(&src, se_fit, screen);
            seScreenMark(screen, shadow, dirty, shadow_valid);
            shadow_valid = 1;
            if (++frames_converted == 1) {
                kprintf("[SE] first frame converted for the SE's screen (%s the window %dx%d at %d,%d)\n",
                        se_fit == SE_FIT_CROP ? "pixel for pixel from" : "scaled from", win_w, win_h, win_x, win_y);
            }
        }
    }
#ifdef ALICE68_BENCH
    benchFrame();
#endif
    for (int w = 0; w < SE_DIRTY_WORDS; w++) {
        uint32_t bits = __atomic_exchange_n(&dirty[w], 0, __ATOMIC_ACQ_REL);
        while (bits) {
            int y = w * 32 + __builtin_ctz(bits);
            bits &= bits - 1;
            if (y < SE_SCREEN_H) {
                sendRow(y, shadow + y * SE_ROW_BYTES);
            }
        }
    }
}
