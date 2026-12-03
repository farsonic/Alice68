// SPDX-License-Identifier: GPL-2.0-only
//
// alice_se.c - the Macintosh SE as Alice68's board (alice68.board=se): a
// Raspberry Pi on a PiStorm in the SE's 68000 socket, the Amiga in the Pi and
// its picture on the SE's own 512 x 342 screen. The story, step by step, is in
// docs/SE-BRINGUP.md.
//
// Core 3 (the chipset loop) hands each finished frame over (aliceSeFrame);
// core 2 converts it into the SE's one bit per pixel (se_screen.c), finds the
// rows that changed and sends only those (aliceSeService). On a Pi they go
// over the PiStorm into the SE's screen buffer, core 2 being the only core on
// the bus (seBusStart); on a bench kernel (ALICE68_BENCH, QEMU's Raspberry
// Pi 3) they go to the Pi's frame buffer, so the bench shows what the SE would.
//
// Options (cmdline.txt):
//   alice68.board=se       the SE board (alice68.board=solo, the default, is the Pi alone)
//   se.fit=scale           the window on the screen (default): 640 across becomes 512 with dark ink
//                          kept, lines 1:1 when 342 or fewer (centred), reduced the same way if more
//   se.fit=crop            pixel for pixel, from se.pan=X,Y in the window
//   se.fit=stretch         the window stretched to 512 x 342
//   se.tone=mac|linear     light colours white and dark ones black, dithered between (default:
//                          Workbench's grey desktop comes out white), or the plain luminance
//   se.cardtone=dither     the HDMI card's SE part (a PrismOS desktop spanning HDMI and the SE) dithered
//                          as se.tone says; by default it is cut to black and white without a dither
//                          (SE_TONE_CRISP), so icons, window frames and text stay sharp
//   se.window=X,Y,W,H      a fixed window, in the chipset's 800 x 286 frame, doubled down the frame
//                          when interlaced; without it the screen's own display window, once it has
//                          held for half a second (until then 98,18,640,256: a PAL Workbench)
//   se.ram=KB              the SE's own memory, 1024, 2048, 2560 or 4096 (default): its screen
//                          buffer starts 0x5900 bytes below the top (Aurora68's psmac_board_se.c)
//   se.adb=off             leave the SE's ADB keyboard and mouse alone (se_adb.c polls them through
//                          the SE's VIA otherwise: port B bits 4-5, the shift register, ACR's shift bits)
//   se.hdmi=rtg            HDMI never shows the chipset's picture, only an RTG system's screen
//                          (PrismRTG): the chipset on the SE, the card on HDMI, two screens
//   se.scsi=off            leave the SE's 5380 alone: no SCSI disks for AmigaOS (se_scsicard.c runs
//                          read-only commands on it otherwise, for alice68scsi.device)
//   se.bus=off             never touch the SE's bus: no reset, no reads, no screen writes (the
//                          picture is converted and counted, HDMI shows the Amiga as usual)

#include <stdint.h>
#include "se_screen.h"
#include "se_adb.h"
#include "se_scsi.h"

void aliceScsiService(const struct SeScsiIo *io);     // se_scsicard.c
#include "alice_hdmi.h"
#ifndef ALICE68_BENCH
#include "ps_protocol.h"
#endif

extern void kprintf(const char *format, ...);
extern const char *alice_bootargs(void);

int alice_board_se;
int alice_se_hdmi_rtg;                  // se.hdmi=rtg (aga_hvs.c aga_video_present)
// set while the PiStorm's lines belong to the bus: the log is not bit-banged
// on GPIO 14, one of its data lines (support_rpi.c putByte)
volatile int alice_gpio_log_off;

static int se_fit = SE_FIT_SCALE;
static int se_tone = SE_TONE_MAC;
static int se_card_tone = SE_TONE_CRISP;
static int win_fixed;                   // se.window= given
static int win_x = 98;
static int win_y = 18;
static int win_w = 640;
static int win_h = 256;
static int pan_x;
static int pan_y;
static uint32_t se_ram_kb = 4096;
static int bus_off;                     // se.bus=off
static int adb_off;                     // se.adb=off

// the frame core 3 handed over: stable for 20 ms after it is published
static const uint32_t *volatile frame_now;
static volatile int frame_woven;
// the display window of that frame (aga_last_frame_window: hires pixels
// [x0, x1), field lines y0..y1), and how many frames running it has held
static volatile int frame_win_ok;
static volatile int frame_win[4];
static int cand_win[4];
static int cand_frames;
static volatile uint32_t frame_seq;
static uint32_t frame_done;

static const char *fitName(void);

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
    extern void aliceHdmiOptions(const char *cmdline);
    aliceHdmiOptions(alice_bootargs());        // the HDMI card (se_hdmi.c)
    extern void aliceScsiOptions(const char *cmdline);
    aliceScsiOptions(alice_bootargs());        // the SCSI card (se_scsicard.c)
    if ((v = bootValue("se.fit"))) {
        if (wordIs(v, "crop")) {
            se_fit = SE_FIT_CROP;
        } else if (wordIs(v, "stretch")) {
            se_fit = SE_FIT_STRETCH;
        }
    }
    if ((v = bootValue("se.tone")) && wordIs(v, "linear")) {
        se_tone = SE_TONE_LINEAR;
    }
    if ((v = bootValue("se.cardtone")) && wordIs(v, "dither")) {
        se_card_tone = se_tone;
    }
    if ((v = bootValue("se.window"))) {
        int n[4];
        if (readNumbers(v, n, 4) == 4 && n[2] > 0 && n[3] > 0) {
            win_x = n[0];
            win_y = n[1];
            win_w = n[2];
            win_h = n[3];
            win_fixed = 1;
        }
    }
    if ((v = bootValue("se.ram"))) {
        int n[1];
        if (readNumbers(v, n, 1) == 1 && (n[0] == 1024 || n[0] == 2048 || n[0] == 2560 || n[0] == 4096)) {
            se_ram_kb = (uint32_t)n[0];
        }
    }
    if ((v = bootValue("se.hdmi")) && wordIs(v, "rtg")) {
        alice_se_hdmi_rtg = 1;
        kprintf("[SE] se.hdmi=rtg: HDMI shows the RTG screen only, the chipset's picture goes to the SE\n");
    }
    if ((v = bootValue("se.adb")) && wordIs(v, "off")) {
        adb_off = 1;
    }
    if ((v = bootValue("se.bus")) && wordIs(v, "off")) {
        bus_off = 1;
        kprintf("[SE] se.bus=off: the SE's bus is never touched\n");
    }
    if ((v = bootValue("se.pan"))) {
        int n[2];
        if (readNumbers(v, n, 2) == 2) {
            pan_x = n[0];
            pan_y = n[1];
        }
    }
    kprintf("[SE] board: Macintosh SE, screen 512 x 342: %s the window %dx%d at %d,%d\n",
            fitName(), win_w, win_h, win_x, win_y);
}

// Core 3, once a frame: the finished frame (AGA_OUT_W x AGA_OUT_H, or twice
// as many rows when woven from an interlaced screen's two fields).
void aliceSeFrame(const uint32_t *frame, int woven, int win_ok, int x0, int x1, int y0, int y1)
{
    if (!alice_board_se) {
        return;
    }
    frame_now = frame;
    frame_woven = woven;
    frame_win_ok = win_ok;
    frame_win[0] = x0;
    frame_win[1] = x1;
    frame_win[2] = y0;
    frame_win[3] = y1;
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
        extern volatile uint32_t alice_bench_dsklen, alice_bench_dskdone, alice_bench_prb, alice_bench_pra;
        extern volatile uint8_t alice_bench_prb_last, alice_bench_pra_last;
        kprintf("[SE] bench: %u frames converted (%u in the last 10 s), %u rows sent (%u); "
                "floppy: DSKLEN %u, DMA done %u, PRB %u (last %02x), PRA %u (last %02x)\n",
                frames_converted, frames_converted - frames_before, rows_sent, rows_sent - rows_before,
                alice_bench_dsklen, alice_bench_dskdone, alice_bench_prb, alice_bench_prb_last,
                alice_bench_pra, alice_bench_pra_last);
        extern volatile uint32_t alice_bench_spin, alice_bench_synced, alice_bench_nprb;
        extern volatile uint8_t alice_bench_prbs[32];
        extern volatile uint32_t alice_bench_dmaok, alice_bench_lastlen, alice_bench_dmacon;
        kprintf("[SE] bench: motor lines %u, synced DMA lines %u, DSKEN lines %u, DSKLEN/left %08x, state %08x, PRB changes:",
                alice_bench_spin, alice_bench_synced, alice_bench_dmaok, alice_bench_lastlen, alice_bench_dmacon);
        for (uint32_t i = 0; i < alice_bench_nprb; i++) {
            kprintf(" %02x", alice_bench_prbs[i]);
        }
        kprintf("\n");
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

#ifndef ALICE68_BENCH
// The SE's main screen buffer: 21,888 bytes, 0x5900 below the top of its RAM.
static uint32_t screenBase(void)
{
    return (se_ram_kb << 10) - 0x5900;
}

static int bus_up;
// how far seBusStart has got, for the heartbeat on CPU1 (se_card.c): if CPU2
// waits for ever on the SE, the log says at which step
static volatile int bus_step;
static const char *const BUS_STEPS[] = {
    "not started", "PiStorm set-up (ps_setup_protocol)", "CPLD state machine reset", "SE reset pulse",
    "read at $400000 (ROM overlay off)", "screen buffer test read", "screen buffer test write", "screen buffer read-back",
    "up",
};

// Core 2, once: the PiStorm's lines become the SE's bus. Emu68's own set-up
// of the classic PiStorm (FRF's standalone start leaves it out), a reset of
// the SE, then one read of the ROM's own space ($400000), which moves the
// ROM overlay away and puts the SE's RAM back at 0, where its screen buffer
// is (Aurora68's psmac_board_se.c, se_overlay_off). One word of the buffer
// is written and read back, to say in the log whether the SE answers.
static void seBusStart(void)
{
    kprintf("[SE] taking the PiStorm's lines for the SE's bus (log no longer on GPIO 14)\n");
    alice_gpio_log_off = 1;
    bus_step = 1;
    ps_setup_protocol();
    kprintf("[SE] bus: PiStorm protocol set up (GPIO, 200 MHz clock for the CPLD)\n");
    bus_step = 2;
    ps_reset_state_machine();
    kprintf("[SE] bus: CPLD state machine reset\n");
    bus_step = 3;
    ps_pulse_reset();
    kprintf("[SE] bus: SE reset pulsed\n");
    bus_step = 4;
    uint32_t rom = ps_read_16(0x400000) & 0xffff;
    kprintf("[SE] bus: first cycle done, $400000 = $%04x (the SE ROM's first word is $4D1E for 256 KB SE ROMs)\n", rom);
    uint32_t base = screenBase();
    bus_step = 5;
    uint32_t old = ps_read_16(base) & 0xffff;
    bus_step = 6;
    ps_write_16(base, 0x5aa5);
    bus_step = 7;
    uint32_t got = ps_read_16(base) & 0xffff;
    ps_write_16(base, old);
    kprintf("[SE] SE bus up: %u KB, screen buffer at $%06x; test word %s (read $%04x)\n",
            se_ram_kb, base, got == 0x5aa5 ? "read back as written" : "NOT read back", got);
    bus_step = 8;
    bus_up = 1;
}
#endif

static void sendRow(int y, const uint8_t *bits);

#ifndef ALICE68_BENCH
// ---- the SE's ADB keyboard and mouse (se_adb.c), on this core with the bus ----
#define SE_VIA_REG(reg) (0xEFE1FEu + ((uint32_t)(reg) << 9))

static uint8_t viaRead(int reg)
{
    return (uint8_t)ps_read_8(SE_VIA_REG(reg));
}

static void viaWrite(int reg, uint8_t value)
{
    ps_write_8(SE_VIA_REG(reg), value);
}

static uint64_t nowUs(void)
{
    uint64_t t;
    uint64_t hz;
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t));
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    return t / (hz / 1000000u);
}

static const struct SeAdbIo ADB_IO = { viaRead, viaWrite, nowUs };

// ---- the SE's 5380 (se_scsi.c, se_scsicard.c): read on even addresses, written on odd ones ----
// Aurora68's psmac_board_se.c SE_SCSI_RD/WR. The pseudo-DMA window ($5FF200) is never used: the
// SE's BBU holds DTACK there until the 5380 raises DRQ, and this core's bus calls have no time limit.
#define SE_SCSI_RD(reg) (0x5FF000u + ((uint32_t)(reg) << 4))
#define SE_SCSI_WR(reg) (0x5FF001u + ((uint32_t)(reg) << 4))

static uint8_t scsiRead(int reg)
{
    return (uint8_t)ps_read_8(SE_SCSI_RD(reg & 7));
}

static void scsiWrite(int reg, uint8_t value)
{
    ps_write_8(SE_SCSI_WR(reg & 7), value);
}

static const struct SeScsiIo SCSI_IO = { scsiRead, scsiWrite, nowUs };
extern void aga_virtual_mouse_source(int src, int dx, int dy, unsigned buttons);

// the SE's ADB mouse as a mouse of its own: its button never releases a USB mouse's (aga_glue.c)
static void adbMouse(int dx, int dy, unsigned buttons)
{
    aga_virtual_mouse_source(1, dx, dy, buttons);
}
extern void frf_native_usb_keyboard_boot_report(const uint8_t report[8]) __attribute__((weak));
static struct SeAdbStats adb_stats;
static int adb_up;
static uint64_t adb_next;
static uint32_t adb_fail_run;

static void adbRaw(int addr, int from, int n, const uint8_t *d)
{
    kprintf("[SE] adb raw: talk %d answered by %d, %d bytes: %02x %02x%s\n", addr, from, n, d[0], d[1],
            n > 2 ? " ..." : "");
}

static void adbKeyboard(const uint8_t r[8])
{
    if (frf_native_usb_keyboard_boot_report) {
        frf_native_usb_keyboard_boot_report(r);
    }
}

// Every 6 ms, the mouse and the keyboard in turn; after ten polls in a row the
// transceiver does not clock, once a second, and the log says so once.
static void adbService(void)
{
    uint64_t now = nowUs();
    if (adb_off || now < adb_next) {
        return;
    }
    if (!adb_up) {
        seAdbInit(&ADB_IO);
        adb_stats.log = adbRaw;                 // the first 80 answers, raw
        adb_up = 1;
        kprintf("[SE] ADB: polling the SE's keyboard (address 2) and mouse (address 3) through its VIA\n");
    }
    uint32_t errors = adb_stats.errors;
    seAdbStep(adbMouse, adbKeyboard, &adb_stats);
    // the first 120 transactions in full, every 200th after, and the first 60 that a device
    // answered (its first data byte with the line high): each flag's state, line and byte
    static uint32_t traced;
    static uint32_t answered;
    const struct SeAdbTrace *t = seAdbTrace();
    int has_answer = t->n >= 2 && t->flag[1].kind == 'd' && !t->flag[1].low;
    if (traced < 120 || (adb_stats.talks % 200) == 0 || (has_answer && answered < 60)) {
        traced++;
        if (has_answer) {
            answered++;
        }
        char line[160];
        int k = 0;
        static const char HEX[] = "0123456789abcdef";
        for (int i = 0; i < t->n && k < 150; i++) {
            const struct SeAdbFlag *f = &t->flag[i];
            line[k++] = ' ';
            line[k++] = f->kind;
            line[k++] = (char)('0' + f->state);
            line[k++] = f->low ? 'L' : 'h';
            line[k++] = HEX[f->byte >> 4];
            line[k++] = HEX[f->byte & 15];
        }
        line[k] = 0;
        kprintf("[SE] adb trace: cmd %02x:%s\n", t->cmd, line);
    }
    if (adb_stats.errors != errors) {
        if (++adb_fail_run == 10) {
            kprintf("[SE] ADB: the transceiver does not answer (10 polls): trying once a second\n");
        }
    } else {
        if (adb_fail_run >= 10) {
            kprintf("[SE] ADB: the transceiver answers again\n");
        }
        adb_fail_run = 0;
    }
    adb_next = now + (adb_fail_run >= 10 ? 1000000u : 6000u);
}
#endif

#ifndef ALICE68_BENCH
// The test card, sent once when the bus comes up and held for 5 s: white,
// a black frame 8 pixels wide, a grey checker band across the middle and a
// black cross. Kickstart's first frames are all black, which on an SE looks
// just like a tube that is switched off; this shows the screen is on and the
// writes arrive.
static void testCard(void)
{
    static uint8_t row[SE_ROW_BYTES];
    for (int y = 0; y < SE_SCREEN_H; y++) {
        for (int b = 0; b < SE_ROW_BYTES; b++) {
            uint8_t bits = 0;
            for (int k = 0; k < 8; k++) {
                int x = b * 8 + k;
                int black = x < 8 || x >= SE_SCREEN_W - 8 || y < 8 || y >= SE_SCREEN_H - 8;
                if (y >= 151 && y < 191) {
                    black |= (x ^ y) & 1;                                   // the grey band
                }
                int d = x * SE_SCREEN_H - y * SE_SCREEN_W;                   // the two diagonals
                int e = x * SE_SCREEN_H - (SE_SCREEN_H - 1 - y) * SE_SCREEN_W;
                black |= (d < 0 ? -d : d) < 2 * SE_SCREEN_W || (e < 0 ? -e : e) < 2 * SE_SCREEN_W;
                if (black) {
                    bits |= (uint8_t)(0x80 >> k);
                }
            }
            row[b] = bits;
        }
        sendRow(y, row);
    }
    kprintf("[SE] test card on the SE's screen (white, black frame, grey band, cross), held 5 s\n");
    uint64_t hz;
    uint64_t t0;
    uint64_t t;
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t0));
    do {
        __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t));
    } while (t - t0 < hz * 5);
    shadow_valid = 0;                       // the Amiga's picture is sent whole after it
}
#endif

static void sendRow(int y, const uint8_t *bits)
{
#ifdef ALICE68_BENCH
    benchRow(y, bits);
#else
    // only ever inside the screen buffer: below $400000 whatever se.ram is, never
    // a chip (the SE's I/O is at $580000 and above)
    uint32_t at = screenBase() + (uint32_t)y * SE_ROW_BYTES;
    if (!bus_up || y < 0 || y >= SE_SCREEN_H || at + SE_ROW_BYTES > (se_ram_kb << 10)) {
        rows_sent++;
        return;
    }
    for (int i = 0; i < SE_ROW_BYTES; i += 2) {
        ps_write_16(at + i, ((uint32_t)bits[i] << 8) | bits[i + 1]);
    }
#endif
    rows_sent++;
}

static const char *fitName(void)
{
    return se_fit == SE_FIT_CROP ? "pixel for pixel from" : se_fit == SE_FIT_STRETCH ? "stretched from" : "fitted from";
}

// The screen's own display window, taken once it has held for 25 frames
// (half a second): a requester opening does not move the picture, a new
// screen mode does. Clipped to the frame; ignored when implausibly small.
static void followWindow(void)
{
    if (win_fixed || !frame_win_ok) {
        cand_frames = 0;
        return;
    }
    int x0 = frame_win[0] < 0 ? 0 : frame_win[0];
    int x1 = frame_win[1] > 800 ? 800 : frame_win[1];
    int y0 = frame_win[2] < 0 ? 0 : frame_win[2];
    int y1 = frame_win[3] > 285 ? 285 : frame_win[3];
    int w = x1 - x0;
    int h = y1 - y0 + 1;
    if (w < 320 || h < 100) {
        cand_frames = 0;
        return;
    }
    if (x0 != cand_win[0] || y0 != cand_win[1] || w != cand_win[2] || h != cand_win[3]) {
        cand_win[0] = x0;
        cand_win[1] = y0;
        cand_win[2] = w;
        cand_win[3] = h;
        cand_frames = 0;
        return;
    }
    if (++cand_frames != 25 || (x0 == win_x && y0 == win_y && w == win_w && h == win_h)) {
        return;
    }
    win_x = x0;
    win_y = y0;
    win_w = w;
    win_h = h;
    kprintf("[SE] screen %s the window %dx%d at %d,%d\n", fitName(), win_w, win_h, win_x, win_y);
}

// CPU1, every 5 s (se_card.c): what the SE board is doing, even if CPU2 is stuck.
void aliceSeHeartbeat(void)
{
    static uint32_t seq_before;
    static uint32_t rows_before;
    uint32_t seq = __atomic_load_n(&frame_seq, __ATOMIC_ACQUIRE);
#ifdef ALICE68_BENCH
    const char *step = "bench (no bus)";
#else
    int s = bus_step;
    const char *step = s >= 0 && s <= 8 ? BUS_STEPS[s] : "?";
#endif
    kprintf("[SE] heartbeat: chipset frames %u (+%u), converted %u, rows sent %u (+%u), window %dx%d at %d,%d, bus: %s\n",
            seq, seq - seq_before, frames_converted, rows_sent, rows_sent - rows_before, win_w, win_h, win_x, win_y, step);
    seq_before = seq;
    rows_before = rows_sent;
#ifndef ALICE68_BENCH
    kprintf("[SE] adb: %s, talks %u, mouse reports %u, key reports %u, errors %u\n",
            adb_off ? "off (se.adb=off)" : adb_up ? (adb_fail_run >= 10 ? "no answer" : "polling") : "not started",
            adb_stats.talks, adb_stats.mouse_reports, adb_stats.key_reports, adb_stats.errors);
#endif
    extern void aliceScsiHeartbeat(void);
    aliceScsiHeartbeat();

    // the Amiga's side: is a display on, is the floppy being read, is the 68k
    // polling the drive (core/src/disk.c, arm/aga_glue.c)
    extern void aliceSeChipDiag(uint32_t out[8]);
    extern volatile uint32_t alice_bench_dsklen, alice_bench_dskdone, alice_bench_spin, alice_bench_prb, alice_bench_pra;
    extern volatile uint8_t alice_bench_prb_last;
    uint32_t c[8];
    aliceSeChipDiag(c);
    kprintf("[SE] amiga: DMACON %04x BPLCON0 %04x, copper at %06x, COLOR00 %06x | floppy: DSKLEN writes %u, "
            "transfers done %u, motor lines %u, drive line changes %u (last %02x), drive status reads %u\n",
            c[0], c[3], c[4], c[5], alice_bench_dsklen, alice_bench_dskdone, alice_bench_spin, alice_bench_prb,
            alice_bench_prb_last, alice_bench_pra);
}

extern int aliceHdmiSeView(struct ah_req *r, const uint32_t **cursor);

// The pointer of the HDMI card's second display (unit 1) drawn into the SE's screen: its
// pixels with more than half alpha, black where they are dark and white where they are light.
static void drawCursor(uint8_t *out, const struct ah_req *r, const uint32_t *img)
{
    int cw = (int)(r->cur_w > AH_CURSOR_MAX ? AH_CURSOR_MAX : r->cur_w);
    int ch = (int)(r->cur_h > AH_CURSOR_MAX ? AH_CURSOR_MAX : r->cur_h);
    for (int y = 0; y < ch; y++) {
        int sy = r->cur_y + y;
        if (sy < 0 || sy >= SE_SCREEN_H) {
            continue;
        }
        for (int x = 0; x < cw; x++) {
            int sx = r->cur_x + x;
            uint32_t px = img[y * (AH_CURSOR_PITCH / 4) + x];
            if (sx < 0 || sx >= SE_SCREEN_W || (px >> 24) < 0x80) {
                continue;
            }
            uint8_t *p = out + sy * SE_ROW_BYTES + (sx >> 3);
            uint8_t bit = (uint8_t)(0x80 >> (sx & 7));
            if (SE_LUMA(px) < 128) {
                *p |= bit;
            } else {
                *p &= (uint8_t)~bit;
            }
        }
    }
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
        followWindow();
        // the HDMI card's second display: the SE's part of a Workbench spanning HDMI and the SE
        struct ah_req card;
        const uint32_t *card_cursor;
        if (aliceHdmiSeView(&card, &card_cursor)) {
            struct SeSource csrc = {
                .pixels = (const uint32_t *)(uintptr_t)card.addr,
                .pitch = (int)(card.pitch / 4),
                .width = (int)card.width,
                .height = (int)card.height,
                .x = 0,
                .y = 0,
                .w = (int)card.width,
                .h = (int)card.height,
                .pan_x = 0,
                .pan_y = 0,
                .bgra = card.format == AH_FMT_B8G8R8A8,
            };
            seScreenConvert(&csrc, SE_FIT_CROP, se_card_tone, screen);
            if (card.cur_on) {
                drawCursor(screen, &card, card_cursor);
            }
            seScreenMark(screen, shadow, dirty, shadow_valid);
            shadow_valid = 1;
            frames_converted++;
            goto converted;
        }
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
            seScreenConvert(&src, se_fit, se_tone, screen);
            seScreenMark(screen, shadow, dirty, shadow_valid);
            shadow_valid = 1;
            if (++frames_converted == 1) {
                kprintf("[SE] first frame converted for the SE's screen (%s the window %dx%d at %d,%d)\n",
                        fitName(), win_w, win_h, win_x, win_y);
            }
        }
    }
converted:
#ifdef ALICE68_BENCH
    benchFrame();
    aliceScsiService(0);
#else
    if (!bus_up && !bus_off) {
        if (!shadow_valid) {
            return;                 // the bus is taken with the first picture, after the boot's own use of the pins
        }
        seBusStart();
        if (bus_up) {
            testCard();
            return;
        }
    }
    if (bus_up) {
        adbService();
        aliceScsiService(&SCSI_IO);
    } else if (bus_off) {
        aliceScsiService(0);
    }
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
