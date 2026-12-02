// SPDX-License-Identifier: MPL-2.0
//
// se_card.c - the kernel's log saved on the boot SD card as alice68.log, for
// the SE board (alice68.board=se), where there is no serial line (GPIO 14/15
// are the PiStorm's data lines) and a boot that stops before the SE's screen
// comes up would otherwise leave nothing to read. docs/SE-BRINGUP.md, step 11.
//
// From Aurora68's psmac_card.c (MPL-2.0, the same owner): the BCM2835 "sdhost"
// controller on GPIO 48-53 (ALT0), driven the way Linux's bcm2835-sdhost does,
// the SD protocol from the SD Physical Layer Simplified Specification, and a
// small FAT16/FAT32 writer that never moves, shrinks or grows anything but
// its own file. alice68.log is made once in the root, as large as the log can
// be, and rewritten in place: an interruption leaves at worst a lost cluster.
//
// Runs on CPU1, from alice_net_poll(), one step (at most a sector) per turn,
// so the SE's bus on CPU2 can hang without taking the log with it. The card
// is the kernel's while this runs: on the SE board AmigaOS's SD drivers are
// left out of Emu68's ROM board (boards/emu68rom.c) unless se.sd=amiga.
//
// Options: alice68.logsave=S seconds between saves (default 10 on the SE board,
// 0: never); alice68.log=card the same on any board (then leave the card to
// the kernel: no hardfiles).

#include <stdint.h>
#include "support.h"
#include "support_rpi.h"

extern void kprintf(const char *format, ...);
extern const char *alice_bootargs(void);
extern int alice_mbox(uint32_t tag, uint32_t a, uint32_t b, uint32_t *out);
extern int alice_board_se;

// ---- the kernel's log, kept for the card ---------------------------------------------------

#define LOG_HEAD    (48u * 1024u)       // the boot's first lines, kept for good
#define LOG_RING    (80u * 1024u)       // and the latest ones

static char log_head[LOG_HEAD];
static char log_ring[LOG_RING];
static volatile uint32_t log_head_len;
static volatile uint32_t log_ring_pos;  // bytes ever written to the ring

// Every character of the kernel's log (support_rpi.c putByte, under its lock).
void aliceLogPutc(char c)
{
    if (c == '\r') {
        return;
    }
    extern void aliceHdmiLogPutc(char c);
    aliceHdmiLogPutc(c);            // and onto the HDMI card, for C:HDMILog (se_hdmi.c)
    if (log_head_len < LOG_HEAD) {
        log_head[log_head_len] = c;
        __atomic_store_n(&log_head_len, log_head_len + 1, __ATOMIC_RELEASE);
        return;
    }
    log_ring[log_ring_pos % LOG_RING] = c;
    __atomic_store_n(&log_ring_pos, log_ring_pos + 1, __ATOMIC_RELEASE);
}

// ---- the controller and the card (Aurora68's psmac_card.c) ---------------------------------

#define PERI        0xf2000000u          // the peripherals, as Emu68 maps them (support_rpi.c)
#define GPIO        (PERI + 0x200000u)
#define SDH         (PERI + 0x202000u)
#define SDCMD       0x00
#define SDARG       0x04
#define SDTOUT      0x08
#define SDCDIV      0x0c
#define SDRSP0      0x10
#define SDHSTS      0x20
#define SDVDD       0x30
#define SDEDM       0x34
#define SDHCFG      0x38
#define SDHBCT      0x3c
#define SDDATA      0x40
#define SDHBLC      0x50
#define CMD_NEW     0x8000u
#define CMD_FAIL    0x4000u
#define CMD_BUSY    0x0800u
#define CMD_NORSP   0x0400u
#define CMD_LONG    0x0200u
#define CMD_WRITE   0x0080u
#define CMD_READ    0x0040u
#define HSTS_ERRORS 0x00f8u
#define HSTS_CLEAR  0x07f8u
#define HSTS_CRC7   0x0010u
#define HCFG_BUSY_EN    0x0400u
#define HCFG_SLOW       0x0008u
#define HCFG_WIDE_EXT   0x0004u
#define HCFG_WIDE_INT   0x0002u
#define EDM_FSM(e)  ((e) & 0xfu)
#define EDM_FILL(e) (((e) >> 4) & 0x1fu)
#define FSM_IDENT   0x0u
#define FSM_DATA    0x1u

static inline uint32_t sdRead32(uint32_t o)
{
    return rd32le(SDH + o);
}

static inline void sdWrite32(uint32_t o, uint32_t v)
{
    wr32le(SDH + o, v);
}

static inline uint64_t ticks(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(v));
    return v;
}

static inline uint64_t tickHz(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(v));
    return v;
}

static uint32_t millis(void)
{
    return (uint32_t)(ticks() / (tickHz() / 1000u));
}

static void waitUs(uint32_t us)
{
    uint64_t end = ticks() + tickHz() * us / 1000000u;
    while (ticks() < end) {
    }
}

static struct {
    int state;                          // 0 not started, 1 ready, -1 no card or failed
    uint32_t rca;
    uint32_t ccs;                       // block addressing (SDHC/SDXC)
    uint32_t errors;
} sd;

static int sdCmd(uint32_t idx, uint32_t arg, uint32_t flags, uint32_t *rsp)
{
    uint64_t t = ticks();
    while (sdRead32(SDCMD) & CMD_NEW) {
        if (ticks() - t > tickHz() / 20) {
            sd.errors++;
            return -1;
        }
    }
    uint32_t h = sdRead32(SDHSTS);
    if (h & HSTS_CLEAR) {
        sdWrite32(SDHSTS, h & HSTS_CLEAR);
    }
    sdWrite32(SDARG, arg);
    sdWrite32(SDCMD, (idx & 0x3fu) | flags | CMD_NEW);
    t = ticks();
    uint64_t limit = (flags & CMD_BUSY) ? tickHz() : tickHz() / 10;
    while (sdRead32(SDCMD) & CMD_NEW) {
        if (ticks() - t > limit) {
            sd.errors++;
            sdWrite32(SDCMD, 0);
            return -2;
        }
    }
    if (sdRead32(SDCMD) & CMD_FAIL) {
        h = sdRead32(SDHSTS);
        sdWrite32(SDHSTS, h & HSTS_CLEAR);
        // R3 (ACMD41) and R2 carry no CRC7 the controller can check: that "error" is expected
        if (!((h & HSTS_ERRORS) == HSTS_CRC7 && (idx == 41 || (flags & CMD_LONG)))) {
            sd.errors++;
            return -3;
        }
    }
    if (rsp) {
        rsp[0] = sdRead32(SDRSP0);
        if (flags & CMD_LONG) {
            rsp[1] = sdRead32(SDRSP0 + 4);
            rsp[2] = sdRead32(SDRSP0 + 8);
            rsp[3] = sdRead32(SDRSP0 + 12);
        }
    }
    return 0;
}

static int sdAcmd(uint32_t idx, uint32_t arg, uint32_t flags, uint32_t *rsp)
{
    uint32_t r1;
    if (sdCmd(55, sd.rca << 16, 0, &r1)) {
        return -1;
    }
    return sdCmd(idx, arg, flags, rsp);
}

// GPIO 48-53 to ALT0: the card on the sdhost (SD0 CLK, CMD, DAT0-3)
static void sdPins(void)
{
    uint32_t f4 = rd32le(GPIO + 0x10);
    uint32_t f5 = rd32le(GPIO + 0x14);
    f4 = (f4 & ~(077u << 24)) | (044u << 24);
    f5 = (f5 & ~07777u) | 04444u;
    wr32le(GPIO + 0x10, f4);
    wr32le(GPIO + 0x14, f5);
}

// The core clock (the sdhost's input), through Alice68's bounded mailbox call;
// without an answer 400 MHz, a Pi 3's core_freq: a slower card clock if the
// truth is 250 MHz, never a faster one.
static uint32_t coreClock(void)
{
    static uint32_t core_hz;
    if (core_hz) {
        return core_hz;
    }
    uint32_t hz = 0;
    int e = -9;
    for (int i = 0; i < 20 && e == -9; i++) {
        e = alice_mbox(0x00030002u, 4u, 0u, &hz);       // GET_CLOCK_RATE: CORE
        if (e == -9) {
            waitUs(5000);
        }
    }
    core_hz = (!e && hz >= 100000000u) ? hz : 400000000u;
    return core_hz;
}

static void sdClock(uint32_t hz)
{
    uint32_t core = coreClock();
    uint32_t div = core / hz;
    div = div > 2 ? div - 2 : 0;
    if (core / (div + 2) > hz) {
        div++;
    }
    if (div > 0x7ff) {
        div = 0x7ff;
    }
    sdWrite32(SDCDIV, div);
}

static int sdInit(void)
{
    sdPins();
    sdWrite32(SDVDD, 0);
    sdWrite32(SDCMD, 0);
    sdWrite32(SDARG, 0);
    sdWrite32(SDTOUT, 0xf00000u);
    sdWrite32(SDCDIV, 0);
    sdWrite32(SDHSTS, HSTS_CLEAR);
    sdWrite32(SDHCFG, 0);
    sdWrite32(SDHBCT, 0);
    sdWrite32(SDHBLC, 0);
    uint32_t e = sdRead32(SDEDM);
    e &= ~((0x1fu << 9) | (0x1fu << 14));
    e |= (4u << 9) | (4u << 14);                        // FIFO thresholds, as Linux
    sdWrite32(SDEDM, e);
    waitUs(20000);
    sdWrite32(SDVDD, 1);
    waitUs(20000);
    sdWrite32(SDHCFG, HCFG_WIDE_INT | HCFG_SLOW | HCFG_BUSY_EN);
    sdClock(400000);
    waitUs(2000);
    uint32_t rsp[4];
    sd.rca = 0;
    sdCmd(0, 0, CMD_NORSP, 0);
    waitUs(2000);
    int v2 = sdCmd(8, 0x1aa, 0, rsp) == 0 && (rsp[0] & 0xfff) == 0x1aa;
    uint32_t t0 = millis();
    for (;;) {
        int err = sdAcmd(41, v2 ? 0x40ff8000u : 0x00ff8000u, 0, rsp);
        if (!err && (rsp[0] & 0x80000000u)) {
            break;                                      // powered up
        }
        if (millis() - t0 > 1500) {
            return -1;
        }
        waitUs(10000);
    }
    sd.ccs = (rsp[0] >> 30) & 1;
    if (sdCmd(2, 0, CMD_LONG, rsp)) {
        return -2;
    }
    if (sdCmd(3, 0, 0, rsp)) {
        return -3;
    }
    sd.rca = rsp[0] >> 16;
    if (sdCmd(7, sd.rca << 16, CMD_BUSY, rsp)) {
        return -4;
    }
    if (sdAcmd(6, 2, 0, rsp) == 0) {
        sdWrite32(SDHCFG, HCFG_WIDE_INT | HCFG_SLOW | HCFG_BUSY_EN | HCFG_WIDE_EXT);
    }
    if (!sd.ccs) {
        sdCmd(16, 512, 0, rsp);
    }
    sdClock(25000000);
    return 0;
}

static int fsmWait(uint32_t us)
{
    uint64_t t = ticks();
    uint64_t limit = tickHz() * us / 1000000u;
    for (;;) {
        uint32_t f = EDM_FSM(sdRead32(SDEDM));
        if (f == FSM_DATA || f == FSM_IDENT) {
            return 0;
        }
        if (ticks() - t > limit) {
            return -1;
        }
    }
}

static int sdReadSector(uint32_t lba, uint8_t *buf)
{
    if (sd.state != 1) {
        return -1;
    }
    sdWrite32(SDHBCT, 512);
    sdWrite32(SDHBLC, 1);
    if (sdCmd(17, sd.ccs ? lba : lba * 512u, CMD_READ, 0)) {
        return -2;
    }
    uint32_t *p = (uint32_t *)buf;
    for (int i = 0; i < 128; i++) {
        uint64_t t = ticks();
        while (!EDM_FILL(sdRead32(SDEDM)) && !(sdRead32(SDHSTS) & 1u)) {
            if (ticks() - t > tickHz() / 10) {
                sd.errors++;
                return -3;
            }
        }
        p[i] = *(volatile uint32_t *)(uintptr_t)(SDH + SDDATA);    // raw: the bytes keep their order
    }
    if (fsmWait(100000) || (sdRead32(SDHSTS) & HSTS_ERRORS)) {
        sdWrite32(SDHSTS, sdRead32(SDHSTS) & HSTS_CLEAR);
        sd.errors++;
        return -4;
    }
    return 0;
}

// the card's state from CMD13: 4 transfer (idle), 7 programming; -1 no answer
static int sdStatus(void)
{
    uint32_t rsp;
    if (sdCmd(13, sd.rca << 16, 0, &rsp)) {
        return -1;
    }
    return (int)((rsp >> 9) & 0xf);
}

static int sdWriteSector(uint32_t lba, const uint8_t *buf)
{
    if (sd.state != 1) {
        return -1;
    }
    sdWrite32(SDHBCT, 512);
    sdWrite32(SDHBLC, 1);
    if (sdCmd(24, sd.ccs ? lba : lba * 512u, CMD_WRITE, 0)) {
        return -2;
    }
    const uint32_t *p = (const uint32_t *)buf;
    for (int i = 0; i < 128; i++) {
        uint64_t t = ticks();
        while (EDM_FILL(sdRead32(SDEDM)) >= 15) {
            if (ticks() - t > tickHz() / 10) {
                sd.errors++;
                return -3;
            }
        }
        *(volatile uint32_t *)(uintptr_t)(SDH + SDDATA) = p[i];
    }
    uint32_t t0 = millis();
    for (;;) {
        uint32_t f = EDM_FSM(sdRead32(SDEDM));
        if (f == FSM_DATA || f == FSM_IDENT) {
            uint32_t h = sdRead32(SDHSTS);
            if (h & HSTS_ERRORS) {
                sdWrite32(SDHSTS, h & HSTS_CLEAR);
                sd.errors++;
                return -4;
            }
            int s = sdStatus();
            if (s < 0) {
                return -5;
            }
            if (s == 4) {
                return 0;
            }
        }
        if (millis() - t0 > 1000) {
            return -6;
        }
    }
}

// ---- FAT (Aurora68's psmac_card.c) -----------------------------------------------------------

static struct {
    int fat32;
    uint32_t spc;
    uint32_t fat_lba;
    uint32_t nfats;
    uint32_t fatsz;
    uint32_t root_lba;
    uint32_t rootsecs;
    uint32_t data_lba;
    uint32_t clusters;
    uint32_t root_clus;
    uint32_t fsinfo;
} fs;

static uint8_t sec[512] __attribute__((aligned(16)));
static uint8_t fsec[512] __attribute__((aligned(16)));
static uint32_t fsec_lba = 0xffffffffu;

static inline uint16_t LE16P(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static inline uint32_t LE32P(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void PUT16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static inline void PUT32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t clusterLba(uint32_t c)
{
    return fs.data_lba + (c - 2) * fs.spc;
}

static int isFatVbr(const uint8_t *b)
{
    return b[510] == 0x55 && b[511] == 0xaa && (b[0] == 0xeb || b[0] == 0xe9) && LE16P(b + 11) == 512 && b[13] && b[16];
}

// the first FAT partition of an MBR card, or a card without a partition table
static int fsMount(void)
{
    if (sdReadSector(0, sec)) {
        return -1;
    }
    uint32_t part = 0;
    if (!isFatVbr(sec)) {
        if (sec[510] != 0x55 || sec[511] != 0xaa) {
            return -2;
        }
        for (int i = 0; i < 4 && !part; i++) {
            const uint8_t *e = sec + 0x1be + 16 * i;
            uint8_t t = e[4];
            if ((t == 0x0b || t == 0x0c || t == 0x0e || t == 0x06 || t == 0x04) && LE32P(e + 12)) {
                part = LE32P(e + 8);
            }
        }
        if (!part || sdReadSector(part, sec) || !isFatVbr(sec)) {
            return -3;
        }
    }
    fs.spc = sec[13];
    fs.nfats = sec[16];
    uint32_t rsvd = LE16P(sec + 14);
    uint32_t rootent = LE16P(sec + 17);
    uint32_t tot = LE16P(sec + 19) ? LE16P(sec + 19) : LE32P(sec + 32);
    fs.fatsz = LE16P(sec + 22) ? LE16P(sec + 22) : LE32P(sec + 36);
    fs.rootsecs = (rootent * 32u + 511u) / 512u;
    fs.fat_lba = part + rsvd;
    fs.root_lba = fs.fat_lba + fs.nfats * fs.fatsz;
    fs.data_lba = fs.root_lba + fs.rootsecs;
    fs.clusters = (tot - (rsvd + fs.nfats * fs.fatsz + fs.rootsecs)) / fs.spc;
    fs.fat32 = fs.clusters >= 65525u;
    if (!fs.fat32 && fs.clusters < 4085u) {
        return -4;                                      // FAT12: not a boot card
    }
    fs.root_clus = fs.fat32 ? LE32P(sec + 44) : 0;
    fs.fsinfo = fs.fat32 ? part + LE16P(sec + 48) : 0;
    return 0;
}

static uint32_t fatGet(uint32_t c)
{
    uint32_t off = c * (fs.fat32 ? 4u : 2u);
    uint32_t lba = fs.fat_lba + off / 512u;
    if (lba != fsec_lba) {
        if (sdReadSector(lba, fsec)) {
            return 0x0fffffffu;
        }
        fsec_lba = lba;
    }
    return fs.fat32 ? LE32P(fsec + off % 512u) & 0x0fffffffu : LE16P(fsec + off % 512u);
}

// in every copy of the FAT
static int fatSet(uint32_t c, uint32_t v)
{
    uint32_t off = c * (fs.fat32 ? 4u : 2u);
    for (uint32_t i = 0; i < fs.nfats; i++) {
        uint32_t lba = fs.fat_lba + i * fs.fatsz + off / 512u;
        if (sdReadSector(lba, sec)) {
            return -1;
        }
        if (fs.fat32) {
            PUT32(sec + off % 512u, (LE32P(sec + off % 512u) & 0xf0000000u) | (v & 0x0fffffffu));
        } else {
            PUT16(sec + off % 512u, v);
        }
        if (sdWriteSector(lba, sec)) {
            return -2;
        }
    }
    fsec_lba = 0xffffffffu;
    return 0;
}

static int endOfChain(uint32_t v)
{
    return fs.fat32 ? v >= 0x0ffffff8u : v >= 0xfff8u;
}

struct CardFile {
    uint32_t dir_lba;
    uint32_t dir_off;
    uint32_t clus;
    uint32_t size;
};

// The root directory's sectors in turn; f returns non-zero to stop.
static int rootWalk(int (*f)(uint32_t lba, void *ctx), void *ctx)
{
    if (!fs.fat32) {
        for (uint32_t i = 0; i < fs.rootsecs; i++) {
            int k = f(fs.root_lba + i, ctx);
            if (k) {
                return k;
            }
        }
        return 0;
    }
    uint32_t c = fs.root_clus;
    for (int guard = 0; c >= 2 && !endOfChain(c) && guard < 4096; guard++) {
        for (uint32_t i = 0; i < fs.spc; i++) {
            int k = f(clusterLba(c) + i, ctx);
            if (k) {
                return k;
            }
        }
        c = fatGet(c);
    }
    return 0;
}

struct FindCtx {
    const char *name83;                 // 11 characters, as in the directory entry
    struct CardFile *out;
};

static int findSector(uint32_t lba, void *vctx)
{
    struct FindCtx *x = vctx;
    if (sdReadSector(lba, sec)) {
        return -1;
    }
    for (int i = 0; i < 16; i++) {
        const uint8_t *e = sec + 32 * i;
        if (e[0] == 0) {
            return 2;                                   // the end of the directory
        }
        if (e[0] == 0xe5 || e[11] == 0x0f || (e[11] & 0x18)) {
            continue;                                   // deleted, long-name piece, label, directory
        }
        int same = 1;
        for (int k = 0; k < 11 && same; k++) {
            same = e[k] == (uint8_t)x->name83[k];
        }
        if (same) {
            x->out->dir_lba = lba;
            x->out->dir_off = 32u * (unsigned)i;
            x->out->clus = (fs.fat32 ? (uint32_t)LE16P(e + 20) << 16 : 0) | LE16P(e + 26);
            x->out->size = LE32P(e + 28);
            return 1;
        }
    }
    return 0;
}

struct FreeCtx {
    uint32_t lba;
    uint32_t off;
};

static int freeSector(uint32_t lba, void *vctx)
{
    struct FreeCtx *x = vctx;
    if (sdReadSector(lba, sec)) {
        return -1;
    }
    for (int i = 0; i < 16; i++) {
        if (sec[32 * i] == 0 || sec[32 * i] == 0xe5) {
            x->lba = lba;
            x->off = 32u * (unsigned)i;
            return 1;
        }
    }
    return 0;
}

// a free cluster, marked end of chain before anything points to it
static uint32_t clusterAlloc(void)
{
    uint32_t start = 2;
    if (fs.fsinfo && !sdReadSector(fs.fsinfo, sec) && LE32P(sec) == 0x41615252u && LE32P(sec + 484) == 0x61417272u) {
        uint32_t hint = LE32P(sec + 492);
        if (hint >= 2 && hint < fs.clusters + 2) {
            start = hint;
        }
    }
    for (uint32_t n = 0; n < fs.clusters; n++) {
        uint32_t c = 2 + (start - 2 + n) % fs.clusters;
        if (fatGet(c) == 0) {
            if (fatSet(c, fs.fat32 ? 0x0fffffffu : 0xffffu)) {
                return 0;
            }
            if (fs.fsinfo && !sdReadSector(fs.fsinfo, sec) && LE32P(sec) == 0x41615252u) {
                uint32_t fc = LE32P(sec + 488);
                if (fc != 0xffffffffu && fc) {
                    PUT32(sec + 488, fc - 1);
                }
                PUT32(sec + 492, c + 1);
                sdWriteSector(fs.fsinfo, sec);
            }
            return c;
        }
    }
    return 0;
}

// a new file in the root, 8.3 name, one cluster, empty
static int fileCreate(const char *name83, struct CardFile *f)
{
    struct FreeCtx x;
    if (rootWalk(freeSector, &x) != 1) {
        return -1;
    }
    uint32_t c = clusterAlloc();
    if (!c) {
        return -2;
    }
    if (sdReadSector(x.lba, sec)) {
        return -3;
    }
    uint8_t *e = sec + x.off;
    for (int k = 0; k < 32; k++) {
        e[k] = 0;
    }
    for (int k = 0; k < 11; k++) {
        e[k] = (uint8_t)name83[k];
    }
    e[11] = 0x20;
    e[12] = 0x18;                                       // shown in lower case
    uint32_t date = (uint32_t)((2026 - 1980) << 9 | 12 << 5 | 2);
    PUT16(e + 16, date);
    PUT16(e + 18, date);
    PUT16(e + 24, date);
    PUT16(e + 20, c >> 16);
    PUT16(e + 26, c & 0xffff);
    if (sdWriteSector(x.lba, sec)) {
        return -4;
    }
    f->dir_lba = x.lba;
    f->dir_off = x.off;
    f->clus = c;
    f->size = 0;
    return 0;
}

// ---- secrets out of the saved text (Aurora68's log_redact, simplified) --------------------

static int lowerChar(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

// the option's name ends in one of these (after a dot, _ or -): its value is hidden
static int secretName(const char *s, uint32_t n)
{
    static const char *const NAMES[] = { "psk", "pass", "passwd", "password", "passphrase", "key", "secret", "token" };
    for (unsigned i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        uint32_t m = 0;
        while (NAMES[i][m]) {
            m++;
        }
        if (n < m) {
            continue;
        }
        uint32_t j = 0;
        while (j < m && lowerChar(s[n - m + j]) == NAMES[i][j]) {
            j++;
        }
        if (j == m && (n == m || s[n - m - 1] == '.' || s[n - m - 1] == '_' || s[n - m - 1] == '-')) {
            return 1;
        }
    }
    return n == 6 && lowerChar(s[0]) == 'b' && lowerChar(s[1]) == 't' && s[2] == '.' && lowerChar(s[3]) == 'd';   // bt.dev (link keys)
}

static uint32_t redact(const char *in, uint32_t n, uint8_t *out, uint32_t cap)
{
    uint32_t o = 0;
    uint32_t name_start = 0;
    for (uint32_t i = 0; i < n && o < cap; i++) {
        char c = in[i];
        out[o++] = (uint8_t)c;
        int name_char = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (c != '=') {
            if (!name_char) {
                name_start = o;
            }
            continue;
        }
        if (!secretName((const char *)out + name_start, o - 1 - name_start)) {
            name_start = o;
            continue;
        }
        uint32_t e = i + 1;
        if (e < n && in[e] == '"') {
            e++;
            while (e < n && in[e] != '"' && in[e] != '\n') {
                e++;
            }
            if (e < n && in[e] == '"') {
                e++;
            }
        } else {
            while (e < n && in[e] != ' ' && in[e] != '\t' && in[e] != '\n') {
                e++;
            }
        }
        for (const char *r = "***"; *r && o < cap; r++) {
            out[o++] = (uint8_t)*r;
        }
        i = e - 1;
        name_start = o;
    }
    return o;
}

// ---- alice68.log -----------------------------------------------------------------------------

#define LOGF_CAP    (LOG_HEAD + LOG_RING + 4096u)

static const char LOG_NAME83[11] = { 'A', 'L', 'I', 'C', 'E', '6', '8', ' ', 'L', 'O', 'G' };
static uint8_t logf_buf[LOGF_CAP] __attribute__((aligned(16)));
static uint32_t logf_len;
static uint32_t logf_done;
static uint32_t logf_clus;
static uint32_t logf_ci;
static uint32_t logf_tail;
static uint32_t logf_nclus;
static struct CardFile logf_file;
static int logf_have;
static int phase;                       // 0 idle, 1 file, 2 chain, 3 sectors, 4 size, -1 given up
static uint32_t save_every_s;
static uint64_t next_save;
static uint32_t saves;
static int card_on = -1;                // -1 not decided yet

int aliceCardWanted(void)
{
    const char *a = alice_bootargs();
    const char *k = "alice68.log=card";
    for (const char *s = a; *s; s++) {
        int i = 0;
        while (k[i] && s[i] == k[i]) {
            i++;
        }
        if (!k[i]) {
            return 1;
        }
    }
    return alice_board_se;
}

static uint32_t optionNumber(const char *key, uint32_t fallback)
{
    const char *a = alice_bootargs();
    int len = 0;
    while (key[len]) {
        len++;
    }
    for (const char *s = a; *s; s++) {
        if (s != a && s[-1] != ' ') {
            continue;
        }
        int i = 0;
        while (i < len && s[i] == key[i]) {
            i++;
        }
        if (i == len && s[len] == '=') {
            uint32_t v = 0;
            for (const char *p = s + len + 1; *p >= '0' && *p <= '9'; p++) {
                v = v * 10 + (uint32_t)(*p - '0');
            }
            return v;
        }
    }
    return fallback;
}

static void giveUp(const char *why, int code)
{
    kprintf("[LOG] alice68.log: %s (%d): the log is not saved on the card\n", why, code);
    phase = -1;
}

// The text: a header, the boot's first lines, then the latest ones.
static void snapshot(void)
{
    static char raw[LOG_RING];
    uint32_t h = 0;
    static const char HEAD[] = "Alice68 kernel log (alice68.log, saved by the kernel; docs/SE-BRINGUP.md)\n"
                               "=== the boot's first lines ===\n";
    for (uint32_t k = 0; HEAD[k]; k++) {
        logf_buf[h++] = (uint8_t)HEAD[k];
    }
    uint32_t hl = __atomic_load_n(&log_head_len, __ATOMIC_ACQUIRE);
    h += redact(log_head, hl, logf_buf + h, LOGF_CAP - h);
    uint32_t pos = __atomic_load_n(&log_ring_pos, __ATOMIC_ACQUIRE);
    if (pos) {
        static const char MID[] = "\n=== ... the latest lines ===\n";
        for (uint32_t k = 0; MID[k]; k++) {
            logf_buf[h++] = (uint8_t)MID[k];
        }
        uint32_t n = pos < LOG_RING ? pos : LOG_RING;
        uint32_t from = pos - n;
        for (uint32_t k = 0; k < n; k++) {
            raw[k] = log_ring[(from + k) % LOG_RING];
        }
        uint32_t s = 0;
        if (pos > LOG_RING) {
            while (s < n && raw[s] != '\n') {
                s++;                                    // the oldest line is cut: from the next
            }
        }
        h += redact(raw + s, n - s, logf_buf + h, LOGF_CAP - h);
    }
    logf_len = h;
}

// One step: card and file once, then a save every save_every_s seconds, a sector a turn.
static void cardStep(void)
{
    if (phase < 0) {
        return;
    }
    if (sd.state == 0) {
        int e = sdInit();
        sd.state = e ? -1 : 1;
        if (e) {
            giveUp("the card does not answer", e);
            return;
        }
        e = fsMount();
        if (e) {
            giveUp("no FAT16/FAT32 partition", e);
            return;
        }
        save_every_s = optionNumber("alice68.logsave", 10);
        kprintf("[LOG] the SD card is the kernel's: alice68.log every %u s (FAT%d, %u clusters of %u KB)\n",
                save_every_s, fs.fat32 ? 32 : 16, fs.clusters, fs.spc / 2);
        if (!save_every_s) {
            phase = -1;
            return;
        }
        next_save = ticks();
        return;
    }
    if (phase == 0) {
        if (ticks() < next_save) {
            return;
        }
        next_save = ticks() + tickHz() * save_every_s;
        snapshot();
        phase = 1;
        return;
    }
    if (phase == 1) {
        if (!logf_have) {
            struct FindCtx x = { LOG_NAME83, &logf_file };
            if (rootWalk(findSector, &x) == 1) {
                logf_have = 1;
            } else {
                int e = fileCreate(LOG_NAME83, &logf_file);
                if (e) {
                    giveUp("could not make it (root directory or card full?)", e);
                    return;
                }
                logf_have = 1;
            }
            if (logf_file.clus < 2) {
                giveUp("an empty file of that name is in the way", 0);
                return;
            }
        }
        uint32_t c = logf_file.clus;
        uint32_t n = 1;
        for (uint32_t nx = fatGet(c); nx >= 2 && !endOfChain(nx) && n < 65536; nx = fatGet(c)) {
            c = nx;
            n++;
        }
        logf_tail = c;
        logf_nclus = n;
        phase = 2;
        return;
    }
    if (phase == 2) {
        if (logf_nclus * fs.spc * 512u < logf_len) {
            uint32_t nc = clusterAlloc();               // taken, marked end of chain...
            if (!nc) {
                giveUp("the card is full", 0);
                return;
            }
            if (fatSet(logf_tail, nc)) {                // ...then joined on
                giveUp("FAT write failed", 0);
                return;
            }
            logf_tail = nc;
            logf_nclus++;
            return;
        }
        logf_done = 0;
        logf_clus = logf_file.clus;
        logf_ci = 0;
        phase = 3;
        return;
    }
    if (phase == 3) {
        for (uint32_t j = 0; j < 512; j++) {
            sec[j] = logf_done + j < logf_len ? logf_buf[logf_done + j] : 0;
        }
        if (sdWriteSector(clusterLba(logf_clus) + logf_ci, sec)) {
            giveUp("write failed", (int)sd.errors);
            return;
        }
        logf_done += 512;
        if (++logf_ci == fs.spc && logf_done < logf_len) {
            logf_ci = 0;
            logf_clus = fatGet(logf_clus);
            if (logf_clus < 2 || endOfChain(logf_clus)) {
                giveUp("its chain ended early", 0);
                return;
            }
        }
        if (logf_done >= logf_len) {
            phase = 4;
        }
        return;
    }
    if (sdReadSector(logf_file.dir_lba, sec)) {
        giveUp("directory read failed", 0);
        return;
    }
    PUT32(sec + logf_file.dir_off + 28, logf_len);
    if (sdWriteSector(logf_file.dir_lba, sec)) {
        giveUp("directory write failed", 0);
        return;
    }
    if (saves++ == 0) {
        kprintf("[LOG] alice68.log: %u bytes written (and again every %u s)\n", logf_len, save_every_s);
    }
    phase = 0;
}

// The SE board's heartbeat (alice_se.c), every 5 s on CPU1: if CPU2 hangs on the
// SE's bus, the log still says where.
extern void aliceSeHeartbeat(void);

// CPU1, every turn of alice_net_poll().
void aliceCardService(void)
{
    if (card_on < 0) {
        const char *a = alice_bootargs();
        int amiga = 0;
        for (const char *p = a; *p && !amiga; p++) {
            const char *k = "se.sd=amiga";
            int i = 0;
            while (k[i] && p[i] == k[i]) {
                i++;
            }
            amiga = !k[i];
        }
        card_on = aliceCardWanted() && !amiga;
    }
    if (alice_board_se) {
        static uint64_t next_beat;
        if (ticks() >= next_beat) {
            next_beat = ticks() + tickHz() * 5;
            aliceSeHeartbeat();
        }
    }
    if (card_on) {
        cardStep();
    }
}
