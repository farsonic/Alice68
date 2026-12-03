// SPDX-License-Identifier: GPL-2.0-only
//
// scsi_test.c - se_scsi.c (the SE's 5380 as an initiator) against a model of the
// chip and of SCSI disks on its bus, on the PC. The model is written from the
// 5380 data sheet, apart from the code under test: the bus lines are the OR of
// what the 5380 drives and what the targets drive, the 5380 drives the data lines
// only while selecting or when the target command register matches the bus phase
// (as the real chip), and the targets follow REQ/ACK byte by byte. Every register
// access and every look at the clock moves the clock one microsecond on.
// Expect "ALL OK". docs/SE-BRINGUP.md, step 23.

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "se_scsi.h"
#include "alice_scsi.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---- the bus and the 5380 ------------------------------------------------------------------
static uint64_t clk;
static uint32_t accesses;
static int floating;                // the bus floats: BSY and SEL read asserted, data $FF
static uint8_t odr, icr, mr, tcr;
static int aip;                     // arbitration in progress (our 5380 drives BSY and its ID)
static uint32_t resets;

enum { T_FREE, T_SELECTED, T_PHASE, T_GAP };
struct Target {
    int present, id;
    int not_ready;                  // TEST UNIT READY answers check condition, sense key 2
    int hang_after;                 // >= 0: stop raising REQ after this many data bytes
    int dataout_on_read;            // goes to DATA OUT after a READ's command
    uint32_t blocks;
    // the connection
    int state, phase, req, waiting_release;
    uint8_t cdb[16];
    int cdb_n, cdb_len;
    uint8_t buf[65536 + 64];
    uint32_t buf_n, buf_i, data_bytes;
    uint8_t status, sense_key;
    int selections;
};
static struct Target tg[8];

static uint8_t blockByte(int id, uint32_t lba, uint32_t i)
{
    return (uint8_t)(id * 31 + lba * 7 + i * 13 + (i >> 8));
}

static int busBsy(void)
{
    int b = (icr & 0x08) || aip;
    for (int i = 0; i < 8; i++) {
        if (tg[i].present && tg[i].state != T_FREE) {
            b = 1;
        }
    }
    return b;
}

static struct Target *connected(void)
{
    for (int i = 0; i < 8; i++) {
        if (tg[i].present && tg[i].state != T_FREE && tg[i].state != T_SELECTED) {
            return &tg[i];
        }
    }
    return 0;
}

// the data lines as the bus shows them
static uint8_t busData(void)
{
    uint8_t d = 0;
    struct Target *t = connected();
    int sel = (icr & 0x04) != 0;
    if (aip) {
        d |= odr;
    }
    if ((icr & 0x01) && (sel || (t && (tcr & 7) == t->phase && !(tcr & 1)))) {
        d |= odr;
    }
    if (t && t->state == T_PHASE && t->req && (t->phase & 1)) {   // I/O: the target drives
        d |= t->buf_n && t->phase == 1 ? t->buf[t->buf_i] : t->phase == 3 ? t->status : 0;
    }
    return d;
}

static void execute(struct Target *t)
{
    uint8_t *c = t->cdb;
    t->buf_n = 0;
    t->buf_i = 0;
    t->status = 0;
    memset(t->buf, 0, 64);
    switch (c[0]) {
    case 0x00:
        if (t->not_ready) {
            t->status = 2;
            t->sense_key = 2;
        }
        break;
    case 0x03:
        t->buf[0] = 0x70;
        t->buf[2] = t->sense_key;
        t->buf[7] = 10;
        t->buf_n = c[4] < 18 ? c[4] : 18;
        t->sense_key = 0;
        break;
    case 0x12:
        t->buf[0] = 0;
        t->buf[2] = 2;
        t->buf[4] = 31;
        memcpy(t->buf + 8, "TESTDISK", 8);
        memcpy(t->buf + 16, "Model SE5380    ", 16);
        memcpy(t->buf + 32, "1.0 ", 4);
        t->buf_n = c[4] < 36 ? c[4] : 36;
        break;
    case 0x25:
        t->buf[0] = (uint8_t)((t->blocks - 1) >> 24);
        t->buf[1] = (uint8_t)((t->blocks - 1) >> 16);
        t->buf[2] = (uint8_t)((t->blocks - 1) >> 8);
        t->buf[3] = (uint8_t)(t->blocks - 1);
        t->buf[6] = 2;
        t->buf_n = 8;
        break;
    case 0x08:
    case 0x28: {
        uint32_t lba, n;
        if (c[0] == 0x08) {
            lba = ((uint32_t)(c[1] & 0x1f) << 16) | (uint32_t)c[2] << 8 | c[3];
            n = c[4] ? c[4] : 256;
        } else {
            lba = (uint32_t)c[2] << 24 | (uint32_t)c[3] << 16 | (uint32_t)c[4] << 8 | c[5];
            n = (uint32_t)c[7] << 8 | c[8];
        }
        if (lba + n > t->blocks || n * 512 > 65536) {
            t->status = 2;
            t->sense_key = 5;
            break;
        }
        for (uint32_t b = 0; b < n; b++) {
            for (uint32_t i = 0; i < 512; i++) {
                t->buf[b * 512 + i] = blockByte(t->id, lba + b, i);
            }
        }
        t->buf_n = n * 512;
        break;
    }
    default:
        t->status = 2;
        t->sense_key = 5;
        break;
    }
}

static void nextPhase(struct Target *t)
{
    switch (t->phase) {
    case 2:
        if (t->dataout_on_read && (t->cdb[0] == 0x28 || t->cdb[0] == 0x08)) {
            t->phase = 0;
            t->buf_n = 512;
            t->buf_i = 0;
            break;
        }
        execute(t);
        t->phase = t->buf_n ? 1 : 3;
        break;
    case 0:
    case 1:
        t->phase = 3;
        break;
    case 3:
        t->phase = 7;
        break;
    default:
        t->state = T_FREE;          // message in done: bus free
        return;
    }
    t->req = 1;
}

static void step(void)
{
    if (icr & 0x80) {               // bus reset
        for (int i = 0; i < 8; i++) {
            if (tg[i].present && tg[i].state != T_FREE) {
                tg[i].state = T_FREE;
            }
        }
        resets++;
        return;
    }
    int ack = (icr & 0x10) != 0;
    int sel = (icr & 0x04) != 0;
    for (int i = 0; i < 8; i++) {
        struct Target *t = &tg[i];
        if (!t->present) {
            continue;
        }
        switch (t->state) {
        case T_FREE:
            // selected: SEL, BSY released by the initiator, our ID and one other on the bus
            if (sel && !(icr & 0x08) && !aip && (busData() & (1u << t->id)) && (busData() & 0x80)) {
                t->state = T_SELECTED;
                t->selections++;
            }
            break;
        case T_SELECTED:
            if (!sel) {
                t->state = T_PHASE;
                t->phase = 2;
                t->req = 1;
                t->cdb_n = 0;
                t->data_bytes = 0;
            }
            break;
        case T_PHASE:
            if (t->req && ack) {
                uint8_t d = busData();
                if (t->phase == 2) {
                    if (t->cdb_n == 0) {
                        t->cdb_len = (d >> 5) == 0 ? 6 : (d >> 5) == 5 ? 12 : 10;
                    }
                    t->cdb[t->cdb_n++] = d;
                } else if (t->phase == 1 || t->phase == 0) {
                    t->buf_i++;
                    t->data_bytes++;
                }
                t->req = 0;
                t->waiting_release = 1;
            } else if (!t->req && !ack && t->waiting_release) {
                t->waiting_release = 0;
                if (t->phase == 2 && t->cdb_n < t->cdb_len) {
                    t->req = 1;
                } else if ((t->phase == 1 || t->phase == 0) && t->buf_i < t->buf_n) {
                    if (t->hang_after >= 0 && (int)t->data_bytes >= t->hang_after) {
                        break;      // never asks for the next byte
                    }
                    t->req = 1;
                } else {
                    nextPhase(t);
                }
            }
            break;
        }
    }
}

static uint8_t rd(int reg)
{
    accesses++;
    clk++;
    step();
    struct Target *t = connected();
    uint8_t v = 0;
    switch (reg) {
    case 0:
    case 6:
        v = floating ? 0xff : busData();
        break;
    case 1:
        v = (uint8_t)((icr & 0x9f) | (aip ? 0x40 : 0));
        break;
    case 2:
        v = mr;
        break;
    case 3:
        v = tcr;
        break;
    case 4:
        if (busBsy()) {
            v |= 0x40;
        }
        if (icr & 0x04) {
            v |= 0x02;
        }
        if (t && t->state == T_PHASE) {
            v |= (uint8_t)((t->req ? 0x20 : 0) | (t->phase << 2));
        }
        if (floating) {
            v |= 0x42;
        }
        break;
    case 5:
        if (t && (tcr & 7) == t->phase) {
            v |= 0x08;
        }
        if (icr & 0x10) {
            v |= 0x01;
        }
        break;
    }
    return v;
}

static void wr(int reg, uint8_t value)
{
    accesses++;
    clk++;
    switch (reg) {
    case 0:
        odr = value;
        break;
    case 1:
        icr = value & 0x9f;
        break;
    case 2:
        mr = value;
        if (!(mr & 1)) {
            aip = 0;
        } else if (!busBsy() && !(icr & 0x04) && !floating) {
            aip = 1;
        }
        break;
    case 3:
        tcr = value & 0x0f;
        break;
    }
    step();
}

static uint64_t nowUs(void)
{
    return ++clk;
}

static const struct SeScsiIo IO = { rd, wr, nowUs };

static void addDisk(int id, uint32_t blocks)
{
    memset(&tg[id], 0, sizeof tg[id]);
    tg[id].present = 1;
    tg[id].id = id;
    tg[id].blocks = blocks;
    tg[id].hang_after = -1;
}

static int run(int id, const uint8_t *cdb, int n, int dir, uint8_t *buf, uint32_t len, struct SeScsiCmd *c)
{
    memset(c, 0, sizeof *c);
    c->target = id;
    c->lun = 0;
    c->cdb = cdb;
    c->cdb_len = n;
    c->dir = dir;
    c->data = buf;
    c->len = len;
    c->timeout_ms = 100;
    return seScsiRun(&IO, c);
}

static uint8_t buf[65536];

int main(void)
{
    struct SeScsiCmd c;
    uint8_t cs, bs;

    addDisk(0, 40000);
    addDisk(5, 2000);

    // the probe
    CHECK(!seScsiBusFloats(&IO, &cs, &bs), "a terminated bus with nobody on it read as floating (%02x %02x)", cs, bs);
    floating = 1;
    CHECK(seScsiBusFloats(&IO, &cs, &bs), "a floating bus read as free (%02x %02x)", cs, bs);
    floating = 0;

    // INQUIRY
    static const uint8_t inq[6] = { 0x12, 0, 0, 0, 36, 0 };
    int r = run(0, inq, 6, AS_DIR_IN, buf, 36, &c);
    CHECK(r == AS_OK && c.status == 0 && c.actual == 36 && c.message == 0, "INQUIRY: result %d status %d actual %u message %d", r, c.status, c.actual, c.message);
    CHECK(!memcmp(buf + 8, "TESTDISK", 8) && !memcmp(buf + 16, "Model SE5380", 12), "INQUIRY's vendor and product came back wrong");
    CHECK(!busBsy(), "the bus is not free after INQUIRY");

    // READ CAPACITY
    static const uint8_t cap[10] = { 0x25 };
    r = run(5, cap, 10, AS_DIR_IN, buf, 8, &c);
    uint32_t last = (uint32_t)buf[0] << 24 | buf[1] << 16 | buf[2] << 8 | buf[3];
    CHECK(r == AS_OK && c.status == 0 && last == 1999 && buf[6] == 2, "READ CAPACITY: result %d status %d last %u", r, c.status, last);

    // READ(10): 16 blocks from 5
    static const uint8_t rd10[10] = { 0x28, 0, 0, 0, 0, 5, 0, 0, 16, 0 };
    memset(buf, 0, sizeof buf);
    r = run(0, rd10, 10, AS_DIR_IN, buf, 16 * 512, &c);
    int same = 1;
    for (uint32_t b = 0; b < 16 && same; b++) {
        for (uint32_t i = 0; i < 512; i++) {
            if (buf[b * 512 + i] != blockByte(0, 5 + b, i)) {
                same = 0;
                printf("  block %u byte %u: %02x, not %02x\n", 5 + b, i, buf[b * 512 + i], blockByte(0, 5 + b, i));
                break;
            }
        }
    }
    CHECK(r == AS_OK && c.status == 0 && c.actual == 8192 && same, "READ(10) 16 blocks: result %d status %d actual %u, data %s", r, c.status, c.actual, same ? "right" : "WRONG");
    printf("READ(10) of 8 KB: %u register accesses\n", accesses);

    // READ(6)
    static const uint8_t rd6[6] = { 0x08, 0, 0, 100, 2, 0 };
    r = run(5, rd6, 6, AS_DIR_IN, buf, 1024, &c);
    CHECK(r == AS_OK && c.status == 0 && c.actual == 1024 && buf[700] == blockByte(5, 101, 188), "READ(6): result %d status %d actual %u", r, c.status, c.actual);

    // nothing at ID 3: selection times out after 250 ms
    uint64_t t0 = clk;
    r = run(3, inq, 6, AS_DIR_IN, buf, 36, &c);
    CHECK(r == AS_E_NOTARGET, "no device at ID 3: result %d", r);
    CHECK(clk - t0 >= 250000 && clk - t0 < 300000, "the selection timeout took %llu us", (unsigned long long)(clk - t0));
    CHECK(!busBsy() && !(icr & 0x04), "SEL or BSY still asserted after a selection timeout");

    // refused, without a single access to the chip
    static const uint8_t wr10[10] = { 0x2A, 0, 0, 0, 0, 5, 0, 0, 1, 0 };
    static const uint8_t fmt[6] = { 0x04, 0, 0, 0, 0, 0 };
    static const uint8_t msel[6] = { 0x15, 0x10, 0, 0, 12, 0 };
    static const uint8_t eject[6] = { 0x1B, 0, 0, 0, 2, 0 };
    static const uint8_t start[6] = { 0x1B, 0, 0, 0, 1, 0 };
    uint32_t a0 = accesses;
    CHECK(run(0, wr10, 10, AS_DIR_OUT, buf, 512, &c) == AS_E_REFUSED, "WRITE(10) was not refused");
    CHECK(run(0, wr10, 10, AS_DIR_NONE, buf, 0, &c) == AS_E_REFUSED, "WRITE(10) with no data was not refused");
    CHECK(run(0, fmt, 6, AS_DIR_NONE, buf, 0, &c) == AS_E_REFUSED, "FORMAT UNIT was not refused");
    CHECK(run(0, msel, 6, AS_DIR_OUT, buf, 12, &c) == AS_E_REFUSED, "MODE SELECT was not refused");
    CHECK(run(0, eject, 6, AS_DIR_NONE, buf, 0, &c) == AS_E_REFUSED, "an eject was not refused");
    CHECK(run(0, inq, 6, AS_DIR_OUT, buf, 36, &c) == AS_E_REFUSED, "INQUIRY with data out was not refused");
    CHECK(accesses == a0, "refused commands touched the chip (%u accesses)", accesses - a0);
    CHECK(seScsiAllowed(start, 6, AS_DIR_NONE), "START UNIT (no eject) is not allowed");
    CHECK(run(7, inq, 6, AS_DIR_IN, buf, 36, &c) == AS_E_PARAM, "our own ID was not refused");
    CHECK(run(0, inq, 7, AS_DIR_IN, buf, 36, &c) == AS_E_PARAM, "a 7-byte CDB was not refused");

    // check condition and sense
    tg[5].not_ready = 1;
    static const uint8_t tur[6] = { 0 };
    static const uint8_t rs[6] = { 0x03, 0, 0, 0, 18, 0 };
    r = run(5, tur, 6, AS_DIR_NONE, 0, 0, &c);
    CHECK(r == AS_OK && c.status == 2, "TEST UNIT READY on a disk not ready: result %d status %d", r, c.status);
    r = run(5, rs, 6, AS_DIR_IN, buf, 18, &c);
    CHECK(r == AS_OK && c.status == 0 && c.actual == 18 && buf[0] == 0x70 && buf[2] == 2, "REQUEST SENSE: result %d status %d actual %u key %d", r, c.status, c.actual, buf[2]);
    tg[5].not_ready = 0;

    // a disk that stops in the middle of a read: timeout, bus reset, and the next command works
    tg[0].hang_after = 700;
    uint32_t resets0 = resets;
    r = run(0, rd10, 10, AS_DIR_IN, buf, 16 * 512, &c);
    CHECK(r == AS_E_TIMEOUT && c.reset && resets > resets0 && c.actual == 700, "a disk that stopped: result %d reset %d actual %u", r, c.reset, c.actual);
    CHECK(!busBsy(), "the bus is not free after the reset");
    tg[0].hang_after = -1;
    r = run(0, inq, 6, AS_DIR_IN, buf, 36, &c);
    CHECK(r == AS_OK && c.status == 0, "INQUIRY after the reset: result %d status %d", r, c.status);

    // a disk that asks for data on a read: phase error, bus reset, nothing sent
    tg[5].dataout_on_read = 1;
    r = run(5, rd6, 6, AS_DIR_IN, buf, 1024, &c);
    CHECK(r == AS_E_PHASE && c.reset && tg[5].data_bytes == 0, "data out on a read: result %d reset %d bytes sent %u", r, c.reset, tg[5].data_bytes);
    tg[5].dataout_on_read = 0;
    r = run(5, rd6, 6, AS_DIR_IN, buf, 1024, &c);
    CHECK(r == AS_OK, "READ(6) after the phase error: result %d", r);

    // a shorter buffer than the device sends: what fits is kept, the rest taken and dropped
    r = run(0, rd10, 10, AS_DIR_IN, buf, 1000, &c);
    CHECK(r == AS_OK && c.actual == 1000 && c.status == 0, "a short buffer: result %d actual %u status %d", r, c.actual, c.status);

    // a floating bus: arbitration never starts
    floating = 1;
    r = run(0, inq, 6, AS_DIR_IN, buf, 36, &c);
    CHECK(r == AS_E_BUSY, "a floating bus: result %d", r);
    floating = 0;

    printf("%d checks, %d failed\n%s\n", checks, fails, fails ? "FAILED" : "ALL OK");
    return fails != 0;
}
