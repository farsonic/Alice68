// SPDX-License-Identifier: GPL-2.0-only
//
// se_scsicard.c - Alice68's SCSI card on the SE board: the Macintosh SE's own
// NCR 5380 and the disks on its bus, for AmigaOS's alice68scsi.device
// (alice_scsi.h, amiga/scsi/alice68scsi.c).
//
// The board is a 64 KB Zorro II I/O board, configured by Kickstart like any
// other, uncached on both sides. It carries one request at a time. Core 2, the
// only core on the SE's bus, looks at it every pass of its loop (aliceScsiService,
// from alice_se.c after the ADB poll) and runs the command on the bus by
// programmed I/O (se_scsi.c). Before the first command, and again while it
// floats, the bus is tested as Aurora68 tests it: with nothing on it, or without
// a terminator, BSY and SEL read asserted and the 5380 is then left alone.
//
// Read-only for now (stage 1): se_scsi.c runs only commands that cannot change
// a disk. se.scsi=off leaves the 5380 alone altogether. docs/SE-BRINGUP.md,
// step 23.

#include <stdint.h>
#include "support.h"
#include "boards.h"
#include "alice_scsi.h"
#include "se_scsi.h"

extern void *tlsf;
extern void *tlsf_malloc_aligned(void *t, uintptr_t size, uintptr_t align);
extern void mmu_map(uintptr_t phys, uintptr_t virt, uintptr_t length, uint32_t attr_low, uint32_t attr_high);
extern uintptr_t mmu_virt2phys(uintptr_t addr);
extern void arm_flush_cache(uintptr_t addr, uint32_t len);

#define MMU_ACCESS_ 0x400u
#define MMU_ISHARE_ 0x300u
#define MMU_EL0_    0x040u
#define MMU_NC_     (2u << 2)

#define XFER_MAX    0x2000u                     // 8 KB a request: about 60 ms of core 2's time

#define AC_NIB(n)   ((uint16_t)(((n) & 15u) << 12))
#define AC_BYTE(b)  AC_NIB((b) >> 4), AC_NIB(b)
#define AC_INV(b)   AC_NIB((~(b)) >> 4), AC_NIB(~(b))
static const uint16_t as_rom[32] = {
    AC_BYTE(0xC1),                                      // 64 KB Zorro II, I/O, not memory
    AC_INV(AS_PRODUCT),
    AC_INV(0x00), AC_INV(0x00),
    AC_INV(AS_MANUFACTURER >> 8), AC_INV(AS_MANUFACTURER & 0xff),
    AC_INV(0x53), AC_INV(0x43), AC_INV(0x53), AC_INV(0x49),   // "SCSI"
    AC_INV(0x00), AC_INV(0x00), AC_INV(0x00), AC_INV(0x00),
    AC_INV(0x00), AC_INV(0x00)
};

static volatile uint8_t *as_mem;                        // the board, as the kernel sees it
static uintptr_t as_phys;
static volatile uint8_t *asb;                           // set once the board is up
static int scsi_off;                                    // se.scsi=off
static int probed;                                      // the bus has been tested
static uint32_t floats_seen;                            // tests that found it floating
static uint8_t data[XFER_MAX];                          // core 2's copy of the data
static struct { uint32_t target, opcode, result; } said[8];
static uint32_t said_next;
static uint32_t cmds, errs, resets, notarget, refused, bytes;

static void boardMap(struct ExpansionBoard *board)
{
    if (!as_mem) {
        as_mem = tlsf_malloc_aligned(tlsf, AS_BOARD_BYTES, AS_BOARD_BYTES);
        if (!as_mem) {
            kprintf("[SE] SCSI card: no memory for the board\n");
            return;
        }
        as_phys = mmu_virt2phys((uintptr_t)as_mem);
        arm_flush_cache((uintptr_t)as_mem, AS_BOARD_BYTES);
        mmu_map(as_phys, (uintptr_t)as_mem, AS_BOARD_BYTES, MMU_ACCESS_ | MMU_ISHARE_ | MMU_NC_, 0);
        __asm__ volatile("dsb ish; isb" ::: "memory");
    }
    // a first start or a 68k RESET: the board where Kickstart put it, everything cleared but the bus
    // state (a floating bus stays floating until it is tested again)
    __atomic_store_n(&asb, (volatile uint8_t *)0, __ATOMIC_RELEASE);
    volatile struct as_hdr *h = (volatile struct as_hdr *)as_mem;
    uint32_t bus = h->magic == AS_MAGIC ? h->bus : AS_BUS_UNKNOWN;
    for (uint32_t i = 0; i < AS_OFF_DATA / 4; i++) {
        ((volatile uint32_t *)as_mem)[i] = 0;
    }
    mmu_map(as_phys, board->map_base, AS_BOARD_BYTES, MMU_ACCESS_ | MMU_ISHARE_ | MMU_EL0_ | MMU_NC_, 0);
    __asm__ volatile("dsb ish; isb" ::: "memory");
    h->version = AS_VERSION;
#ifdef ALICE68_BENCH
    (void)bus;
    h->bus = AS_BUS_NONE;
#else
    h->bus = scsi_off ? AS_BUS_OFF : bus;
#endif
    h->xfer_max = XFER_MAX;
    h->write_ok = 0;
    h->our_id = 7;
    __asm__ volatile("dmb ish" ::: "memory");
    h->magic = AS_MAGIC;
    __atomic_store_n(&asb, as_mem, __ATOMIC_RELEASE);
    kprintf("[SE] SCSI card at $%08x: the SE's 5380, read-only, %u bytes a request%s\n", board->map_base, XFER_MAX,
            scsi_off ? " (se.scsi=off: the 5380 is left alone)" : "");
}

static struct ExpansionBoard as_board = { as_rom, AS_BOARD_BYTES, 0, 0, 0, boardMap };
static void * __attribute__((used, section(".boards.z2"))) as_board_ref = &as_board;

static int startsWith(const char *s, const char *p)
{
    while (*p) {
        if (*s++ != *p++) {
            return 0;
        }
    }
    return 1;
}

// From aliceSeOptions (the SE board only): the card is always offered, so that the driver can say
// why there are no disks; se.scsi=off keeps the 5380 untouched.
void aliceScsiOptions(const char *cmdline)
{
    for (const char *s = cmdline; s && *s; s++) {
        if (s != cmdline && s[-1] != ' ') {
            continue;
        }
        if (startsWith(s, "se.scsi=off")) {
            scsi_off = 1;
            kprintf("[SE] se.scsi=off: the SE's 5380 is never touched\n");
        }
    }
    as_board.enabled = 1;
}

static const char *resultName(uint32_t r)
{
    static const char *const NAMES[] = { "ok", "no device", "bus busy", "device stopped (bus reset)",
                                         "wrong phase (bus reset)", "refused (read-only)", "bus not usable",
                                         "bad request" };
    return r < sizeof NAMES / sizeof NAMES[0] ? NAMES[r] : "?";
}

// each kind of failure once (target, command, result), so a driver scanning or retrying cannot flood the log
static void sayError(uint32_t target, uint32_t opcode, uint32_t result, uint32_t status)
{
    for (int i = 0; i < 8; i++) {
        if (said[i].target == target + 1 && said[i].opcode == opcode && said[i].result == result) {
            return;
        }
    }
    said[said_next & 7].target = target + 1;
    said[said_next & 7].opcode = opcode;
    said[said_next & 7].result = result;
    said_next++;
    if (result == AS_OK) {
        kprintf("[SE] scsi: ID %u command $%02x: status $%02x\n", target, opcode, status);
    } else {
        kprintf("[SE] scsi: ID %u command $%02x: %s\n", target, opcode, resultName(result));
    }
}

static void probe(const struct SeScsiIo *io, volatile struct as_hdr *h)
{
    uint8_t csbs = 0;
    uint8_t bsr = 0;
    int floats = seScsiBusFloats(io, &csbs, &bsr);
    uint32_t was = h->bus;
    h->bus = floats ? AS_BUS_FLOATING : AS_BUS_FREE;
    if (floats) {
        floats_seen++;
    }
    if (!probed || was != h->bus) {
        if (floats) {
            kprintf("[SE] scsi: the SE's SCSI bus has nothing on it, or no terminator (bus status $%02x, bus and "
                    "status $%02x): the 5380 is left alone\n", csbs, bsr);
        } else {
            kprintf("[SE] scsi: the SE's SCSI bus is terminated and free (bus status $%02x, bus and status $%02x): "
                    "the 5380 is used, read-only\n", csbs, bsr);
        }
    }
    probed = 1;
}

// Core 2, every pass of its loop: io is the SE's 5380, or 0 when there is no bus to use (the bench,
// se.bus=off, the bus not up yet).
void aliceScsiService(const struct SeScsiIo *io)
{
    volatile uint8_t *b = __atomic_load_n(&asb, __ATOMIC_ACQUIRE);
    if (!b) {
        return;
    }
    volatile struct as_hdr *h = (volatile struct as_hdr *)b;
    uint32_t seq = h->req_seq;
    if (seq == h->done_seq) {
        return;
    }
    // the driver's stores may still be on their way: a moment, then the request copied whole
    uint64_t t;
    uint64_t hz;
    __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t));
    __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(hz));
    uint64_t until = t + hz / 500000u;
    do {
        __asm__ volatile("mrs %0, CNTVCT_EL0" : "=r"(t));
    } while (t < until);
    __asm__ volatile("dmb ish" ::: "memory");
    volatile struct as_req *rq = (volatile struct as_req *)(b + AS_OFF_REQ);
    struct as_req r;
    for (unsigned i = 0; i < sizeof r / 4; i++) {
        ((uint32_t *)&r)[i] = ((volatile uint32_t *)rq)[i];
    }
    struct SeScsiCmd c = { 0 };
    uint32_t result;
    if (scsi_off || !io) {
        result = AS_E_BUS;
    } else if (r.len > XFER_MAX || r.len > AS_DATA_MAX || r.cdb_len > 16) {
        result = AS_E_PARAM;
    } else {
        if (!probed || h->bus == AS_BUS_FLOATING) {
            probe(io, h);
        }
        if (h->bus != AS_BUS_FREE) {
            result = AS_E_BUS;
        } else {
            if (r.dir == AS_DIR_OUT) {
                for (uint32_t i = 0; i < r.len; i++) {
                    data[i] = b[AS_OFF_DATA + i];
                }
            }
            c.target = (int)r.target;
            c.lun = (int)r.lun;
            c.cdb = r.cdb;
            c.cdb_len = (int)r.cdb_len;
            c.dir = (int)r.dir;
            c.data = data;
            c.len = r.len;
            c.timeout_ms = r.timeout_ms;
            result = (uint32_t)seScsiRun(io, &c);
            if (result != AS_E_REFUSED && result != AS_E_PARAM) {
                cmds++;
                h->commands = cmds;
            }
            if (c.reset) {
                resets++;
                h->resets = resets;
            }
            if (r.dir == AS_DIR_IN) {
                for (uint32_t i = 0; i < c.actual; i++) {
                    b[AS_OFF_DATA + i] = data[i];
                }
                bytes += c.actual;
            }
        }
    }
    if (result == AS_E_NOTARGET) {
        notarget++;
    } else if (result == AS_E_REFUSED) {
        refused++;
    } else if (result != AS_OK) {
        errs++;
        h->errors = errs;
    }
    if (result != AS_E_NOTARGET && (result != AS_OK || (c.status != 0 && c.status != 2))) {
        sayError(r.target, r.cdb[0], result, (uint32_t)c.status);
    }
    rq->result = result;
    rq->status = c.status < 0 ? 0xffu : (uint32_t)c.status;
    rq->actual = c.actual;
    rq->message = c.message < 0 ? 0xffu : (uint32_t)c.message;
    rq->us = c.us;
    __asm__ volatile("dmb ish" ::: "memory");
    h->done_seq = seq;
}

// CPU1's heartbeat (alice_se.c aliceSeHeartbeat)
void aliceScsiHeartbeat(void)
{
    volatile uint8_t *b = __atomic_load_n(&asb, __ATOMIC_ACQUIRE);
    static const char *const BUS[] = { "not tested yet", "free", "floating (nothing on it, or no terminator)",
                                       "off (se.scsi=off)", "none (bench)" };
    uint32_t bus = b ? ((volatile struct as_hdr *)b)->bus : 0;
    kprintf("[SE] scsi: %s, bus %s (floating at %u tests), commands %u, KB read %u, no device %u, refused %u, "
            "errors %u, bus resets %u\n", b ? "card up" : "card not configured", bus < 5 ? BUS[bus] : "?",
            floats_seen, cmds, bytes >> 10, notarget, refused, errs, resets);
}
