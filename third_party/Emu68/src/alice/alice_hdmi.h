// SPDX-License-Identifier: GPL-2.0-only
//
// alice_hdmi.h - Alice68's HDMI card: the Pi 3's HDMI output as a graphics card
// on the Amiga's bus, for an RTG system (PrismRTG, through videocoreiv.buffer).
//
// A 64 KB Zorro II I/O board, manufacturer 0x6d73, product 0x6c, serial "HDMI",
// uncached on both sides. The picture memory is not on the board: it is the
// VideoCore memory Emu68 reserves (vc4.mem=, 16 MB by default, 32 on the SE
// board), which the 68k sees at the same address as the ARM. The board says
// where it is; the driver puts surfaces there and asks for one to be shown; the
// kernel (core 3, once a chipset frame, arm/aga_hvs.c aga_video_card) builds the
// VideoCore IV display list that scans it out, scaled to the display's own mode,
// with the pointer as a plane of its own.
//
// Shared with the 68k (amiga/hdmi/videocoreiv.c): 32-bit fields only, in the
// byte order both sides use (Emu68's kernel is big-endian, like the 68k).
// Version 1. docs/SE-BRINGUP.md, step 18.

#ifndef ALICE_HDMI_H
#define ALICE_HDMI_H

#define AH_MANUFACTURER   0x6d73
#define AH_PRODUCT        0x6c
#define AH_BOARD_BYTES    0x10000
#define AH_MAGIC          0x48444d49u      // "HDMI"
#define AH_VERSION        1

// pixel formats, the board-driver world's numbers (PrismRTG's framebuffer.h FBFMT_*)
#define AH_FMT_R8G8B8     2
#define AH_FMT_R5G6B5PC   4
#define AH_FMT_A8R8G8B8   6
#define AH_FMT_B8G8R8A8   9
#define AH_FMT_MASK(f)    (1u << (f))

// request flags: framebuffer.h's FBSF_*
#define AH_SF_INTEGER     1u
#define AH_SF_ASPECT      2u
#define AH_SF_SMOOTH      4u

// state
#define AH_ST_OFF         0                 // HDMI shows the chipset's picture (or what it showed)
#define AH_ST_SHOWN       1                 // the surface asked for is on HDMI
#define AH_ST_REFUSED     2                 // the request was not valid: not shown (errors counts them)
#define AH_ST_NOHVS       3                 // the display list could not be built (no HVS, a Pi 4 kernel)

// options (struct ah_hdr options)
#define AH_OPT_MIRROR     1u                // hdmi.mirror: no card screen in front, HDMI shows the chipset's
                                            // picture too (otherwise it keeps the card's: two screens)
#define AH_OPT_NOCURSOR   2u                // hdmi.cursor=off: no pointer plane, the RTG system draws it
#define AH_OPT_CACHED     4u                // the picture memory is cached for the 68k (not hdmi.cache=off):
                                            // core 3 writes the shown part out to memory each frame

#define AH_CURSOR_MAX     64                // the pointer: up to 64 x 64, A8R8G8B8
#define AH_OFF_REQ        0x80              // unit 0, HDMI
#define AH_OFF_REQ_SE     0x100             // unit 1, the SE's own screen (struct ah_req too)
#define AH_OFF_CURSOR     0x1000            // AH_CURSOR_MAX * AH_CURSOR_MAX * 4 bytes, rows of 256 bytes
#define AH_OFF_CURSOR_SE  0x5000            // the SE's pointer image, the same way
#define AH_OFF_LOG        0x9000            // the kernel's log, a ring (struct ah_hdr log_pos), kept
#define AH_LOG_BYTES      0x7000            // across a 68k reset: C:HDMILog prints it
#define AH_CURSOR_PITCH   (AH_CURSOR_MAX * 4)

// Unit 1: the SE's own 512 x 342 screen as a second display. PrismRTG spans one Workbench over
// both (its "second display", ENV:PrismRTG/SecondDisplay "...videocoreiv.buffer,1"): the SE's
// part of the screen, in the card's memory, is turned into the SE's black and white on core 2
// (se/alice_se.c) in place of the chipset's picture, with the pointer drawn in. Off again
// (on 0), the SE shows the chipset's picture.
#define AH_SE_W           512
#define AH_SE_H           342

#ifndef __ASSEMBLER__
#include <stdint.h>

// at the board's start, written by the kernel
struct ah_hdr {
    uint32_t magic;
    uint32_t version;
    uint32_t vram;                          // the picture memory: 68k address (= ARM physical)
    uint32_t vram_size;                     // bytes
    uint32_t native_w, native_h;            // the HDMI mode the firmware set
    uint32_t refresh;                       // hundredths of a hertz, 0 unknown
    uint32_t max_w, max_h;                  // the largest surface shown
    uint32_t formats;                       // AH_FMT_MASK() of the formats shown
    uint32_t frames;                        // + 1 each chipset frame (FBWaitVBlank)
    uint32_t state;                         // AH_ST_*
    uint32_t done_seq;                      // the last request taken (struct ah_req seq)
    uint32_t errors;                        // requests refused
    uint32_t why;                           // the last refusal: 1 address, 2 size, 3 format, 4 pitch
    uint32_t options;                       // AH_OPT_*, from cmdline.txt
    uint32_t se_w, se_h;                    // unit 1, the SE's screen (0: no such unit)
    uint32_t se_state;                      // AH_ST_* of unit 1
    uint32_t se_done_seq;                   // the last unit 1 request taken
    uint32_t log_pos;                       // characters written to the log ring since the Pi started
    uint32_t clean_us;                      // AH_OPT_CACHED: microseconds the last frame's write-out took
    uint32_t clean_max_us;                  // ... and the longest since the Pi started
    uint32_t reserved[9];
};

// at AH_OFF_REQ, written by the 68k: seq odd while it writes, even (and new) when done
struct ah_req {
    uint32_t seq;
    uint32_t on;                            // 0: the chipset's picture; 1: this surface
    uint32_t addr;                          // its first pixel shown (panning applied)
    uint32_t pitch;                         // bytes per row
    uint32_t width, height;                 // pixels shown
    uint32_t format;                        // AH_FMT_*
    uint32_t flags;                         // AH_SF_*
    uint32_t cur_on;                        // the pointer: shown
    int32_t  cur_x, cur_y;                  // its image's top-left corner, in the surface's pixels
    uint32_t cur_w, cur_h;                  // its size (at most AH_CURSOR_MAX)
    uint32_t cur_gen;                       // + 1 when the image at AH_OFF_CURSOR changed
    uint32_t reserved[18];
};

#define AH_CHECK(c) _Static_assert(c, #c)
AH_CHECK(sizeof(struct ah_hdr) == 128);
AH_CHECK(sizeof(struct ah_req) == 128);
#endif

#endif // ALICE_HDMI_H
