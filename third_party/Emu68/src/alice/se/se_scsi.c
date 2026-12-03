// SPDX-License-Identifier: GPL-2.0-only
//
// se_scsi.c - the Macintosh SE's NCR 5380 as a SCSI initiator: arbitration,
// selection and the information phases by programmed I/O, one byte at a time
// with the REQ/ACK handshake in the initiator command register. No pseudo-DMA:
// on the SE the BBU holds DTACK on the DMA window until the 5380 raises DRQ
// (Aurora68's psmac_board_se.c), so a DMA access at the wrong moment would hang
// the bus, and core 2's bus calls have no time limit. No interrupts either: VIA
// port B bit 6 and the 5380's IRQ are left alone, everything is polled, and
// every wait has a deadline.
//
// The register addresses, the floating-bus test and the 250 ms selection time
// follow Aurora68, which runs this SE's 5380 under the Mac ROM; the sequences
// are the 5380 data sheet's (NCR 5380 Family SCSI Protocol Controller, 1985)
// as Linux's NCR5380.c and NetBSD's ncr5380sbc.c use them. docs/SE-BRINGUP.md,
// step 23.

#include "se_scsi.h"
#include "alice_scsi.h"

// registers: read / write
#define R_DATA      0       // current SCSI data / output data
#define R_ICR       1       // initiator command
#define R_MR        2       // mode
#define R_TCR       3       // target command
#define R_CSBS      4       // current SCSI bus status / select enable
#define R_BSR       5       // bus and status / start DMA send

// current SCSI bus status (register 4)
#define CS_RST      0x80
#define CS_BSY      0x40
#define CS_REQ      0x20
#define CS_SEL      0x02
#define CS_PHASE(v) (((v) >> 2) & 7)    // MSG, C/D, I/O: the target command register's bits 2-0

// initiator command register
#define IC_RST      0x80
#define IC_AIP      0x40    // read: arbitration in progress
#define IC_LA       0x20    // read: lost arbitration
#define IC_ACK      0x10
#define IC_BSY      0x08
#define IC_SEL      0x04
#define IC_DATA     0x01    // assert the data bus

#define MR_ARB      0x01

// phases
#define PH_DATA_OUT 0
#define PH_DATA_IN  1
#define PH_COMMAND  2
#define PH_STATUS   3
#define PH_MSG_OUT  6
#define PH_MSG_IN   7

#define OUR_ID      7
#define ARB_US      250000u     // the bus must come free within this
#define SEL_US      250000u     // selection timeout (the SCSI standard's 250 ms, Aurora68's mac.sescsiwait)
#define RESET_HOLD  30u         // bus reset: at least 25 us
#define RESET_WAIT  250000u     // then the reset-to-selection time

static void delayUs(const struct SeScsiIo *io, uint32_t us)
{
    uint64_t end = io->now_us() + us;
    while (io->now_us() < end) {
    }
}

// waits until (register & mask) == want; 0 at the deadline
static int waitFor(const struct SeScsiIo *io, int reg, uint8_t mask, uint8_t want, uint64_t deadline)
{
    for (;;) {
        if ((io->rd(reg) & mask) == want) {
            return 1;
        }
        if (io->now_us() >= deadline) {
            return 0;
        }
    }
}

static void idle(const struct SeScsiIo *io)
{
    io->wr(R_TCR, 0);
    io->wr(R_ICR, 0);
    io->wr(R_MR, 0);
}

static void busReset(const struct SeScsiIo *io, struct SeScsiCmd *c)
{
    io->wr(R_ICR, IC_RST);
    delayUs(io, RESET_HOLD);
    idle(io);
    delayUs(io, RESET_WAIT);
    c->reset = 1;
}

int seScsiBusFloats(const struct SeScsiIo *io, uint8_t *csbs, uint8_t *bsr)
{
    io->wr(R_MR, 0);
    io->wr(R_ICR, 0);
    int floating = 1;
    for (int i = 0; i < 8; i++) {
        *csbs = io->rd(R_CSBS);
        *bsr = io->rd(R_BSR);
        if (!(*csbs & (CS_BSY | CS_SEL))) {
            floating = 0;
        }
        delayUs(io, 250);
    }
    return floating;
}

int seScsiAllowed(const uint8_t *cdb, int cdb_len, int dir)
{
    if (dir == AS_DIR_OUT) {
        return 0;
    }
    switch (cdb[0]) {
    case 0x00:              // TEST UNIT READY
        return cdb_len == 6 && dir == AS_DIR_NONE;
    case 0x03:              // REQUEST SENSE
    case 0x08:              // READ(6)
    case 0x12:              // INQUIRY
    case 0x1A:              // MODE SENSE(6)
        return cdb_len == 6;
    case 0x1B:              // START STOP UNIT: start only, no eject
        return cdb_len == 6 && dir == AS_DIR_NONE && (cdb[4] & 3) == 1;
    case 0x25:              // READ CAPACITY
    case 0x28:              // READ(10)
    case 0x43:              // READ TOC
    case 0x5A:              // MODE SENSE(10)
        return cdb_len == 10;
    case 0xA8:              // READ(12)
        return cdb_len == 12;
    default:
        return 0;
    }
}

// the handshake: one byte in (the target drives the bus) or out
static int recvByte(const struct SeScsiIo *io, uint8_t *b, uint64_t deadline)
{
    *b = io->rd(R_DATA);
    io->wr(R_ICR, IC_ACK);
    int ok = waitFor(io, R_CSBS, CS_REQ, 0, deadline);
    io->wr(R_ICR, 0);
    return ok;
}

static int sendByte(const struct SeScsiIo *io, uint8_t b, uint64_t deadline)
{
    io->wr(R_DATA, b);
    io->wr(R_ICR, IC_DATA);
    io->wr(R_ICR, IC_DATA | IC_ACK);
    int ok = waitFor(io, R_CSBS, CS_REQ, 0, deadline);
    io->wr(R_ICR, 0);
    return ok;
}

static int arbitrateAndSelect(const struct SeScsiIo *io, int target)
{
    idle(io);
    io->wr(R_CSBS, 0);                              // select enable: answer no selection
    for (int tries = 0; tries < 8; tries++) {
        io->wr(R_DATA, 1u << OUR_ID);
        io->wr(R_MR, MR_ARB);
        if (!waitFor(io, R_ICR, IC_AIP, IC_AIP, io->now_us() + ARB_US)) {
            io->wr(R_MR, 0);
            return AS_E_BUSY;
        }
        delayUs(io, 3);                             // arbitration delay (2.4 us)
        if (io->rd(R_ICR) & IC_LA) {
            io->wr(R_MR, 0);
            continue;
        }
        io->wr(R_ICR, IC_SEL);
        if (io->rd(R_ICR) & IC_LA) {
            idle(io);
            continue;
        }
        delayUs(io, 2);                             // bus clear and bus settle
        io->wr(R_DATA, (uint8_t)((1u << OUR_ID) | (1u << target)));
        io->wr(R_ICR, IC_SEL | IC_BSY | IC_DATA);
        io->wr(R_MR, 0);
        delayUs(io, 1);
        io->wr(R_ICR, IC_SEL | IC_DATA);            // BSY released: the target answers with its own
        delayUs(io, 1);
        if (!waitFor(io, R_CSBS, CS_BSY, CS_BSY, io->now_us() + SEL_US)) {
            io->wr(R_DATA, 0);
            idle(io);
            return AS_E_NOTARGET;
        }
        io->wr(R_ICR, 0);                           // SEL and the data lines released: the target goes on
        return AS_OK;
    }
    idle(io);
    return AS_E_BUSY;
}

int seScsiRun(const struct SeScsiIo *io, struct SeScsiCmd *c)
{
    c->actual = 0;
    c->status = -1;
    c->message = -1;
    c->us = 0;
    c->reset = 0;
    if (c->target < 0 || c->target > 7 || c->target == OUR_ID || c->lun < 0 || c->lun > 7 ||
        (c->cdb_len != 6 && c->cdb_len != 10 && c->cdb_len != 12) ||
        (c->dir != AS_DIR_NONE && c->dir != AS_DIR_IN && c->dir != AS_DIR_OUT) ||
        (c->dir == AS_DIR_NONE && c->len)) {
        return AS_E_PARAM;
    }
    if (!seScsiAllowed(c->cdb, c->cdb_len, c->dir)) {
        return AS_E_REFUSED;
    }
    uint64_t t0 = io->now_us();
    int r = arbitrateAndSelect(io, c->target);
    if (r != AS_OK) {
        c->us = (uint32_t)(io->now_us() - t0);
        return r;
    }
    uint32_t wait_us = (c->timeout_ms ? c->timeout_ms : 10000u) * 1000u;
    int sent = 0;
    for (;;) {
        // the next REQ, or bus free
        uint64_t deadline = io->now_us() + wait_us;
        uint8_t cs;
        for (;;) {
            cs = io->rd(R_CSBS);
            if (!(cs & CS_BSY) || (cs & CS_REQ) || io->now_us() >= deadline) {
                break;
            }
        }
        if (!(cs & CS_BSY)) {
            break;                                  // bus free: the command is over
        }
        if (!(cs & CS_REQ)) {
            busReset(io, c);
            r = AS_E_TIMEOUT;
            break;
        }
        int ph = CS_PHASE(cs);
        io->wr(R_TCR, (uint8_t)ph);
        uint8_t b = 0;
        int ok;
        deadline = io->now_us() + wait_us;
        switch (ph) {
        case PH_DATA_OUT:
            if (c->dir != AS_DIR_OUT) {
                ok = 0;
                r = AS_E_PHASE;
                break;
            }
            ok = sendByte(io, c->actual < c->len ? c->data[c->actual] : 0, deadline);
            if (c->actual < c->len) {
                c->actual++;
            }
            break;
        case PH_DATA_IN:
            if (c->dir != AS_DIR_IN) {
                ok = 0;
                r = AS_E_PHASE;
                break;
            }
            ok = recvByte(io, &b, deadline);
            if (c->actual < c->len) {
                c->data[c->actual++] = b;
            }
            break;
        case PH_COMMAND:
            ok = sendByte(io, sent < c->cdb_len ? c->cdb[sent] : 0, deadline);
            sent++;
            break;
        case PH_STATUS:
            ok = recvByte(io, &b, deadline);
            c->status = b;
            break;
        case PH_MSG_IN:
            ok = recvByte(io, &b, deadline);
            c->message = b;
            break;
        case PH_MSG_OUT:
            ok = sendByte(io, 0x08, deadline);      // NO OPERATION: we never raised ATN
            break;
        default:
            ok = 0;
            r = AS_E_PHASE;
            break;
        }
        if (!ok) {
            busReset(io, c);
            if (r == AS_OK) {
                r = AS_E_TIMEOUT;
            }
            break;
        }
    }
    idle(io);
    c->us = (uint32_t)(io->now_us() - t0);
    return r;
}
