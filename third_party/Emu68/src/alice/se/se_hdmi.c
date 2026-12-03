// SPDX-License-Identifier: GPL-2.0-only
//
// se_hdmi.c - Alice68's HDMI card on the SE board: the Pi 3's HDMI output as a
// graphics card on the Amiga's bus (alice_hdmi.h), for PrismRTG through
// amiga/hdmi/videocoreiv.c. Two screens: the chipset's picture on the SE, the
// RTG screen on HDMI.
//
// The board is a 64 KB Zorro II I/O board, configured by Kickstart like any
// other; the picture memory is Emu68's VideoCore memory (vc4.mem=). Each chipset
// frame (core 3, aga_video_present) aliceHdmiFrame reads the driver's request
// and, while it asks for a surface, has aga_hvs.c show that surface on HDMI
// instead of the chipset's picture. Nothing here touches the Mac: the HVS is the
// Pi's own. docs/SE-BRINGUP.md, step 18.

#include <stdint.h>
#include "support.h"
#include "boards.h"
#include "alice_hdmi.h"
#include "aga_glue.h"

extern void *tlsf;
extern void *tlsf_malloc_aligned(void *t, uintptr_t size, uintptr_t align);
extern void mmu_map(uintptr_t phys, uintptr_t virt, uintptr_t length, uint32_t attr_low, uint32_t attr_high);
extern uintptr_t mmu_virt2phys(uintptr_t addr);
extern void arm_flush_cache(uintptr_t addr, uint32_t len);
extern uintptr_t vid_base;
extern uint32_t vid_memory;

#define MMU_ACCESS_ 0x400u
#define MMU_ISHARE_ 0x300u
#define MMU_EL0_    0x040u
#define MMU_NC_     (2u << 2)

#define AC_NIB(n)   ((uint16_t)(((n) & 15u) << 12))
#define AC_BYTE(b)  AC_NIB((b) >> 4), AC_NIB(b)
#define AC_INV(b)   AC_NIB((~(b)) >> 4), AC_NIB(~(b))
static const uint16_t ah_rom[32] = {
    AC_BYTE(0xC1),                                      // 64 KB Zorro II, I/O, not memory
    AC_INV(AH_PRODUCT),
    AC_INV(0x00), AC_INV(0x00),
    AC_INV(AH_MANUFACTURER >> 8), AC_INV(AH_MANUFACTURER & 0xff),
    AC_INV(0x48), AC_INV(0x44), AC_INV(0x4d), AC_INV(0x49),   // "HDMI"
    AC_INV(0x00), AC_INV(0x00), AC_INV(0x00), AC_INV(0x00),
    AC_INV(0x00), AC_INV(0x00)
};

static volatile uint8_t *ah_mem;                        // the board, as the kernel sees it
static uintptr_t ah_phys;
static volatile uint8_t *ahb;                           // set once the board is up
static int shown;                                       // the card has HDMI
static struct ah_req last;                              // the last whole request read
static uint32_t said_refused;
static struct ah_req last_se;                           // unit 1's last whole request (core 2)
static int se_shown;
static uint32_t options;                                // AH_OPT_* (aliceHdmiOptions)
int alice_hdmi_cached;                                  // start.c maps the picture memory write-back

#define FORMATS (AH_FMT_MASK(AH_FMT_A8R8G8B8) | AH_FMT_MASK(AH_FMT_B8G8R8A8) | AH_FMT_MASK(AH_FMT_R5G6B5PC))

static void boardMap(struct ExpansionBoard *board)
{
    if (!ah_mem) {
        ah_mem = tlsf_malloc_aligned(tlsf, AH_BOARD_BYTES, AH_BOARD_BYTES);
        if (!ah_mem) {
            kprintf("[SE] HDMI card: no memory for the board\n");
            return;
        }
        ah_phys = mmu_virt2phys((uintptr_t)ah_mem);
        arm_flush_cache((uintptr_t)ah_mem, AH_BOARD_BYTES);
        mmu_map(ah_phys, (uintptr_t)ah_mem, AH_BOARD_BYTES, MMU_ACCESS_ | MMU_ISHARE_ | MMU_NC_, 0);
        __asm__ volatile("dsb ish; isb" ::: "memory");
    }
    // a first start or a 68k RESET: the board where Kickstart put it, the request cleared; the
    // log ring kept (it says what happened before the reset), its position too
    uint32_t keep_log = ((volatile struct ah_hdr *)ah_mem)->log_pos;
    for (uint32_t i = 0; i < AH_OFF_LOG / 4; i++) {
        ((volatile uint32_t *)ah_mem)[i] = 0;
    }
    ((volatile struct ah_hdr *)ah_mem)->log_pos = keep_log;
    mmu_map(ah_phys, board->map_base, AH_BOARD_BYTES, MMU_ACCESS_ | MMU_ISHARE_ | MMU_EL0_ | MMU_NC_, 0);
    __asm__ volatile("dsb ish; isb" ::: "memory");
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)ah_mem;
    uint32_t w = 0, hh = 0;
    aga_video_display_size(&w, &hh);
    h->version = AH_VERSION;
    h->vram = (uint32_t)vid_base;
    h->vram_size = vid_base ? vid_memory << 20 : 0;
    h->native_w = w;
    h->native_h = hh;
    h->refresh = 0;
    h->max_w = 4095;
    h->max_h = 4095;
    h->formats = FORMATS;
    h->options = options;
    h->se_w = AH_SE_W;
    h->se_h = AH_SE_H;
    h->se_state = AH_ST_OFF;
    h->state = AH_ST_OFF;
    __asm__ volatile("dmb ish" ::: "memory");
    h->magic = AH_MAGIC;
    for (unsigned i = 0; i < sizeof last / 4; i++) {
        ((uint32_t *)&last)[i] = 0;
        ((uint32_t *)&last_se)[i] = 0;
    }
    __atomic_store_n(&ahb, ah_mem, __ATOMIC_RELEASE);
    kprintf("[SE] HDMI card at $%08x: picture memory $%08x, %u MB, display %ux%u (videocoreiv.buffer finds it)\n",
            board->map_base, (uint32_t)vid_base, vid_base ? vid_memory : 0, w, hh);
}

static struct ExpansionBoard ah_board = { ah_rom, AH_BOARD_BYTES, 0, 0, 0, boardMap };
static void * __attribute__((used, section(".boards.z2"))) ah_board_ref = &ah_board;

static int startsWith(const char *s, const char *p)
{
    while (*p) {
        if (*s++ != *p++) {
            return 0;
        }
    }
    return 1;
}

// From aliceSeOptions (the SE board's options, before Emu68 reserves memory): the
// card on unless hdmi.card=off, and 32 MB of picture memory unless vc4.mem= says.
void aliceHdmiOptions(const char *cmdline)
{
    int off = 0, vmem = 0, nocache = 0;
    for (const char *s = cmdline; s && *s; s++) {
        if (s != cmdline && s[-1] != ' ') {
            continue;
        }
        if (startsWith(s, "hdmi.card=off")) {
            off = 1;
        } else if (startsWith(s, "vc4.mem=")) {
            vmem = 1;
        } else if (startsWith(s, "hdmi.mirror")) {
            options |= AH_OPT_MIRROR;
        } else if (startsWith(s, "hdmi.cursor=off")) {
            options |= AH_OPT_NOCURSOR;
        } else if (startsWith(s, "hdmi.cache=off")) {
            nocache = 1;
        }
    }
    if (off) {
        kprintf("[SE] hdmi.card=off: no HDMI card on the bus\n");
        return;
    }
    if (!vmem) {
        vid_memory = 32;
    }
    // The picture memory cached for the 68k. Emu68 maps it write-through, which the Pi 3's
    // Cortex-A53 treats as not cacheable: every read the RTG system makes of its screen (copying a
    // window, blending, drawing a frame with XOR) then goes all the way to memory. Cached, those
    // reads come from the caches; the HVS reads memory, not the caches, so core 3 writes the shown
    // part out once a frame (aliceHdmiFrame). The SE's screen is read by core 2, which sees the
    // caches. hdmi.cache=off: write-through as before.
    if (nocache) {
        kprintf("[SE] hdmi.cache=off: the HDMI card's memory write-through (uncached reads)\n");
    } else {
        options |= AH_OPT_CACHED;
        alice_hdmi_cached = 1;
    }
    ah_board.enabled = 1;
}


static int bppOf(uint32_t f)
{
    return f == AH_FMT_R5G6B5PC ? 2 : 4;
}

// 0 when the request may be shown; else why not (struct ah_hdr why)
static uint32_t check(const struct ah_req *r, const volatile struct ah_hdr *h)
{
    if (r->format >= 32 || !(FORMATS & AH_FMT_MASK(r->format))) {
        return 3;
    }
    if (r->width < 16 || r->height < 16 || r->width > 4095 || r->height > 4095) {
        return 2;
    }
    if (r->pitch < r->width * (uint32_t)bppOf(r->format) || r->pitch > 65536 || (r->pitch & 3)) {
        return 4;
    }
    uint64_t lo = h->vram, hi = (uint64_t)h->vram + h->vram_size;
    uint64_t end = (uint64_t)r->addr + (uint64_t)r->pitch * (r->height - 1) + r->width * (uint32_t)bppOf(r->format);
    if (!h->vram_size || r->addr < lo || end > hi || (r->addr & 3)) {
        return 1;                                       // only the card's own memory is ever scanned out
    }
    return 0;
}

// The shown rectangle out of the caches to memory, where the HVS reads it (AH_OPT_CACHED). By
// address: the clean reaches the other cores' caches too (the memory is inner shareable).
static void cleanShown(const struct ah_req *r, volatile struct ah_hdr *h)
{
    uint64_t t0, t1, freq;
    uintptr_t row = r->addr;
    uint32_t bytes = r->width * (uint32_t)bppOf(r->format);
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t0));
    for (uint32_t y = 0; y < r->height; y++, row += r->pitch) {
        for (uintptr_t a = row & ~(uintptr_t)63; a < row + bytes; a += 64) {
            __asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t1));
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(freq));
    if (freq) {
        uint32_t us = (uint32_t)((t1 - t0) * 1000000u / freq);
        h->clean_us = us;
        if (us > h->clean_max_us) {
            h->clean_max_us = us;
        }
    }
}

// Core 3, each chipset frame (aga_video_present): 1 while the card has HDMI.
int aliceHdmiFrame(void)
{
    volatile uint8_t *b = __atomic_load_n(&ahb, __ATOMIC_ACQUIRE);
    if (!b) {
        return 0;
    }
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)b;
    volatile struct ah_req *q = (volatile struct ah_req *)(b + AH_OFF_REQ);
    h->frames++;
    // the request, whole: seq even and the same before and after the copy
    uint32_t s1 = q->seq;
    if (!(s1 & 1) && s1 != last.seq) {
        struct ah_req r;
        __asm__ volatile("dmb ish" ::: "memory");
        for (unsigned i = 0; i < sizeof r / 4; i++) {
            ((uint32_t *)&r)[i] = ((volatile uint32_t *)q)[i];
        }
        __asm__ volatile("dmb ish" ::: "memory");
        if (q->seq == s1 && r.seq == s1) {
            last = r;
            h->done_seq = s1;
        }
    }
    if (!last.on) {
        if (shown) {
            aga_video_card(0);
            shown = 0;
            kprintf("[SE] HDMI card: HDMI back to the chipset's picture\n");
        }
        h->state = AH_ST_OFF;
        return 0;
    }
    uint32_t why = check(&last, h);
    if (why) {
        if (shown) {
            aga_video_card(0);
            shown = 0;
        }
        if (h->state != AH_ST_REFUSED) {
            h->errors++;
            h->why = why;
            if (said_refused++ < 8) {
                kprintf("[SE] HDMI card: request refused (%s): %ux%u format %u pitch %u at $%08x\n",
                        why == 1 ? "not in the card's memory" : why == 2 ? "size" : why == 3 ? "format" : "pitch",
                        last.width, last.height, last.format, last.pitch, last.addr);
            }
        }
        h->state = AH_ST_REFUSED;
        return 0;
    }
    struct aga_card_view v;
    v.addr = last.addr;
    v.pitch = last.pitch;
    v.w = last.width;
    v.h = last.height;
    v.fmt = last.format;
    v.flags = last.flags & 7;
    v.cur_on = last.cur_on && last.cur_w && last.cur_h;
    v.cur_addr = (uint32_t)ah_phys + AH_OFF_CURSOR;
    v.cur_pitch = AH_CURSOR_PITCH;
    v.cur_w = last.cur_w > AH_CURSOR_MAX ? AH_CURSOR_MAX : last.cur_w;
    v.cur_h = last.cur_h > AH_CURSOR_MAX ? AH_CURSOR_MAX : last.cur_h;
    v.cur_x = last.cur_x;
    v.cur_y = last.cur_y;
    if (options & AH_OPT_CACHED) {
        cleanShown(&last, h);
    }
    int r = aga_video_card(&v);
    if (r < 0) {
        if (h->state != AH_ST_NOHVS) {
            kprintf("[SE] HDMI card: no VideoCore IV display list here: HDMI stays as it is\n");
        }
        h->state = AH_ST_NOHVS;
        return 0;
    }
    static uint32_t said_w, said_h, said_pitch, said_addr;
    if (!shown || v.w != said_w || v.h != said_h || v.pitch != said_pitch || (v.addr != said_addr && !shown)) {
        kprintf("[SE] HDMI card: showing %ux%u format %u, %u bytes a row, from $%08x on HDMI\n",
                v.w, v.h, v.fmt, v.pitch, v.addr);
        said_w = v.w;
        said_h = v.h;
        said_pitch = v.pitch;
        said_addr = v.addr;
    }
    shown = 1;
    h->state = AH_ST_SHOWN;
    return 1;
}

// Core 2, before each conversion for the SE's screen (se/alice_se.c): 1 while unit 1 asks for a
// part of the card's memory to be shown there; *r is then that request (a surface of 32-bit
// 0x..RRGGBB words, A8R8G8B8), *cursor its pointer image (AH_CURSOR_PITCH bytes a row).
int aliceHdmiSeView(struct ah_req *r, const uint32_t **cursor)
{
    volatile uint8_t *b = __atomic_load_n(&ahb, __ATOMIC_ACQUIRE);
    if (!b) {
        return 0;
    }
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)b;
    volatile struct ah_req *q = (volatile struct ah_req *)(b + AH_OFF_REQ_SE);
    uint32_t s1 = q->seq;
    if (!(s1 & 1) && s1 != last_se.seq) {
        struct ah_req n;
        __asm__ volatile("dmb ish" ::: "memory");
        for (unsigned i = 0; i < sizeof n / 4; i++) {
            ((uint32_t *)&n)[i] = ((volatile uint32_t *)q)[i];
        }
        __asm__ volatile("dmb ish" ::: "memory");
        if (q->seq == s1 && n.seq == s1) {
            last_se = n;
            h->se_done_seq = s1;
        }
    }
    if (!last_se.on) {
        if (se_shown) {
            se_shown = 0;
            kprintf("[SE] HDMI card: the SE's screen back to the chipset's picture\n");
        }
        h->se_state = AH_ST_OFF;
        return 0;
    }
    uint32_t why = last_se.format != AH_FMT_A8R8G8B8 && last_se.format != AH_FMT_B8G8R8A8 ? 3 : check(&last_se, h);
    if (!why && (last_se.width > AH_SE_W || last_se.height > AH_SE_H)) {
        why = 2;
    }
    if (why) {
        if (h->se_state != AH_ST_REFUSED) {
            h->errors++;
            h->why = why;
            kprintf("[SE] HDMI card: the SE's screen refused (reason %u): %ux%u format %u pitch %u at $%08x\n",
                    why, last_se.width, last_se.height, last_se.format, last_se.pitch, last_se.addr);
        }
        h->se_state = AH_ST_REFUSED;
        se_shown = 0;
        return 0;
    }
    if (!se_shown) {
        se_shown = 1;
        kprintf("[SE] HDMI card: the SE's screen shows %ux%u from $%08x (a second display)\n",
                last_se.width, last_se.height, last_se.addr);
    }
    h->se_state = AH_ST_SHOWN;
    *r = last_se;
    *cursor = (const uint32_t *)(ah_mem + AH_OFF_CURSOR_SE);
    return 1;
}

// Every character of the kernel's log (support_rpi.c, through se_card.c's aliceLogPutc), once
// the board has memory: into the ring at AH_OFF_LOG. Any core; a character lost in a race is
// a character lost.
void aliceHdmiLogPutc(char c)
{
    volatile uint8_t *m = ah_mem;
    if (!m) {
        return;
    }
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)m;
    uint32_t p = h->log_pos;
    m[AH_OFF_LOG + p % AH_LOG_BYTES] = (uint8_t)c;
    h->log_pos = p + 1;
}
