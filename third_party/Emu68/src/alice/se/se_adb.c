// SPDX-License-Identifier: GPL-2.0-only
//
// se_adb.c - an ADB host for the Macintosh SE's own keyboard and mouse
// (alice68.board=se), through the SE's VIA and its ADB transceiver, as the
// SE's ROM drives them. Host-independent: tools/se-test/adb_test.c runs it
// against a model of the transceiver. docs/SE-BRINGUP.md, step 14.
//
// The protocol (Aurora68's docs/08 item 151, read from the Mac ROM):
//   - VIA port B bits 4-5 are the state: 0 a command, 1 and 2 the data bytes
//     ("even" and "odd"), 3 idle; bit 3 is the transceiver's line, low when
//     asserted; every byte either way ends with the shift register's
//     interrupt flag (IFR bit 2), which the transceiver clocks.
//   - A command: ACR to shift out, the byte into the shift register, state 0,
//     the flag. The line low then: the transceiver had a byte of its own and
//     did not send the command (its data is read instead).
//   - A Talk's data: state 1, flag (line low: nobody answered), the byte;
//     state 2, flag (line low: another device asks for service), the byte;
//     state 1 and so on until the line is low, at least three flags.
//   - In the idle state the transceiver repeats the last Talk by itself (the
//     autopoll) and raises the flag when the device answers: one byte to throw
//     away (on a real transceiver the command itself), then the data as above.
//   - The ROM never returns to idle after data: the next command follows from
//     state 1 or 2. Neither does this host, after its first command: with no
//     idle state there is no autopoll, so no answer of the transceiver's own can
//     cross a command (the SE's first run had the mouse jump down: an autopoll's
//     command byte, $3C, read as data would be "button down, 60 down").
//
// What this touches on the SE: VIA port B bits 4-5 (made outputs; the other
// bits keep their direction and value), the shift register, ACR's shift mode
// bits (2-4; the timer bits kept) and the interrupt flag register's bit 2.

#include <stdint.h>
#include "se_adb.h"

#define REG_ORB     0
#define REG_DDRB    2
#define REG_SR      10
#define REG_ACR     11
#define REG_IFR     13
#define IFR_SR      0x04
#define PB_LINE     0x08                // the transceiver's line, low = asserted
#define PB_STATE    0x30
#define ACR_SHIFT   0x1c
#define ACR_OUT     0x1c                // shift out under the external clock
#define ACR_IN      0x0c                // shift in under the external clock

static const struct SeAdbIo *io;
// the trace: every flag of the first transactions, for the log (seAdbTrace)
static struct SeAdbTrace trace;
static uint8_t kb_mods;
static uint8_t kb_keys[6];
static uint8_t orb_shadow;
static int last_addr = -1;              // the last Talk register 0: the autopoll's device

static void setState(int s)
{
    orb_shadow = (uint8_t)((orb_shadow & ~PB_STATE) | ((s & 3) << 4));
    io->write(REG_ORB, orb_shadow);
}

static void shiftMode(uint8_t mode)
{
    uint8_t acr = io->read(REG_ACR);
    io->write(REG_ACR, (uint8_t)((acr & ~ACR_SHIFT) | mode));
}

// The shift register's flag, at most limit_us; 1 when it came.
static int waitFlag(uint32_t limit_us)
{
    uint64_t t0 = io->now_us();
    while (!(io->read(REG_IFR) & IFR_SR)) {
        if (io->now_us() - t0 > limit_us) {
            return 0;
        }
    }
    return 1;
}

static int lineLow(void)
{
    return !(io->read(REG_ORB) & PB_LINE);
}

static void traceFlag(char kind, int state, int low, uint8_t byte)
{
    if (trace.n < SE_ADB_TRACE_FLAGS) {
        struct SeAdbFlag *f = &trace.flag[trace.n++];
        f->kind = kind;
        f->state = (uint8_t)state;
        f->low = (uint8_t)low;
        f->byte = byte;
    }
}

const struct SeAdbTrace *seAdbTrace(void)
{
    return &trace;
}

void seAdbTraceStart(uint8_t cmd)
{
    trace.n = 0;
    trace.cmd = cmd;
}

#define FLAG_US 20000u                  // a byte's flag: far longer than a real transceiver takes

// A Talk's data, from the data states: the bytes into out; returns how many
// (0: nobody answered), -1 if the transceiver stopped clocking.
static int readData(uint8_t *out, int max, int *srq)
{
    int n = 0;
    int answered = 1;
    *srq = 0;
    for (int k = 0; k < 9; k++) {
        setState(1 + (k & 1));                  // the shift register was read after the last flag: cleared, re-armed
        if (!waitFlag(FLAG_US)) {
            traceFlag('t', 1 + (k & 1), lineLow(), 0);   // no flag: timed out
            return -1;
        }
        int low = lineLow();
        uint8_t b = io->read(REG_SR);           // reading clears the flag
        traceFlag('d', 1 + (k & 1), low, b);
        if (k == 0 && low) {
            answered = 0;                       // nobody answered
        } else if (k == 1 && low && answered) {
            *srq = 1;                           // another device asks for service
        }
        if (answered && !(k >= 2 && low) && n < max) {
            out[n++] = b;
        }
        if (k >= 2 && low) {
            break;                              // the end
        }
    }
    return answered ? n : 0;
}

int seAdbInit(const struct SeAdbIo *ops)
{
    io = ops;
    uint8_t ddrb = io->read(REG_DDRB);
    io->write(REG_DDRB, (uint8_t)(ddrb | PB_STATE));       // only the state lines become outputs
    orb_shadow = (uint8_t)(io->read(REG_ORB) | PB_STATE);  // idle
    io->write(REG_ORB, orb_shadow);
    io->write(REG_IFR, IFR_SR);                             // a stale flag cleared
    last_addr = -1;
    kb_mods = 0;                                            // no key held
    for (int i = 0; i < 6; i++) {
        kb_keys[i] = 0;
    }
    return 0;
}

// A byte the transceiver clocked in by itself in the idle state (the
// autopoll's answer): its data is read as a Talk's. Returns the bytes, 0 none.
static int idleEvent(uint8_t *out, int max, int *addr)
{
    if (!(io->read(REG_IFR) & IFR_SR)) {
        return 0;
    }
    shiftMode(ACR_IN);
    (void)io->read(REG_SR);                     // the byte to throw away
    int srq;
    int n = readData(out, max, &srq);
    setState(3);
    *addr = last_addr;
    return n > 0 ? n : 0;
}

int seAdbTalk(int addr, int reg, uint8_t *out, int max, int *from)
{
    *from = addr;
    // the transceiver's own event first, if one is waiting
    int ev_addr;
    int n = idleEvent(out, max, &ev_addr);
    if (n > 0) {
        *from = ev_addr;
        return n;
    }
    shiftMode(ACR_OUT);
    uint8_t cmd = (uint8_t)((addr & 15) << 4 | 0x0c | (reg & 3));
    seAdbTraceStart(cmd);
    io->write(REG_SR, cmd);
    setState(0);
    if (!waitFlag(FLAG_US)) {
        traceFlag('T', 0, lineLow(), 0);
        setState(3);
        return -1;
    }
    int srq;
    int cmd_low = lineLow();
    traceFlag('c', 0, cmd_low, io->read(REG_IFR));
    // Before the data states: the shift register to shift in, then one read of
    // it, which clears the command's flag and restarts the VIA's bit counter
    // (Linux's via-macii does the same). Left alone, the first data state
    // "finds" the command's flag at once and reads the command as data ($3C,
    // "button down, 60 down", for the mouse: the SE's first trace); cleared
    // through the IFR instead, the counter is not restarted and no byte ever
    // completes (the second trace). docs/SE-BRINGUP.md, steps 16 and 17.
    shiftMode(ACR_IN);
    (void)io->read(REG_SR);
    if (cmd_low) {
        // the transceiver had its own byte: the command was not sent, its data is read
        // instead (only from the idle state, before the first command; the read just
        // above took its first byte, the command)
        n = readData(out, max, &srq);
        *from = last_addr;
        return n < 0 ? -1 : n;
    }
    n = readData(out, max, &srq);               // and the state stays a data state: no idle, no autopoll
    if (reg == 0) {
        last_addr = addr;
    }
    return n;
}

int seAdbReset(void)
{
    shiftMode(ACR_OUT);
    io->write(REG_SR, 0x00);                    // SendReset
    setState(0);
    int ok = waitFlag(FLAG_US);
    int srq;
    uint8_t junk[8];
    if (ok) {
        shiftMode(ACR_IN);
        (void)io->read(REG_SR);
        (void)readData(junk, 8, &srq);
    }
    setState(3);
    last_addr = -1;
    return ok ? 0 : -1;
}

// ---- ADB key codes to USB HID usages ----------------------------------------------------
// The inverse of Aurora68's hid_to_adb (psmac_adb.c, from mac/piinput.s usb_to_mac, with
// ADB's own codes for the arrows): the first usage of each ADB code.

static const uint8_t HID_TO_ADB[0x68] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x0b, 0x08, 0x02, 0x0e, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25,
    0x2e, 0x2d, 0x1f, 0x23, 0x0c, 0x0f, 0x01, 0x11, 0x20, 0x09, 0x0d, 0x07, 0x10, 0x06, 0x12, 0x13,
    0x14, 0x15, 0x17, 0x16, 0x1a, 0x1c, 0x19, 0x1d, 0x24, 0x35, 0x33, 0x30, 0x31, 0x1b, 0x18, 0x21,
    0x1e, 0x2a, 0x2a, 0x29, 0x27, 0x32, 0x2b, 0x2f, 0x2c, 0x39, 0x7a, 0x78, 0x63, 0x76, 0x60, 0x61,
    0x62, 0x64, 0x65, 0x6d, 0x67, 0x6f, 0x69, 0x6b, 0x71, 0x72, 0x73, 0x74, 0x75, 0x77, 0x79, 0x3c,
    0x3b, 0x3d, 0x3e, 0x47, 0x4b, 0x43, 0x4e, 0x45, 0x4c, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5b, 0x5c, 0x52, 0x41, 0x32, 0x6e, 0xff, 0x51,
};

// the modifier keys: ADB code and the HID modifier bit
static const uint8_t MOD_ADB[7] = { 0x36, 0x38, 0x3a, 0x37, 0x7d, 0x7b, 0x7c };
static const uint8_t MOD_BIT[7] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40 };

int seAdbKeyToHid(uint8_t adb, uint8_t *usage, uint8_t *mod_bit)
{
    adb &= 0x7f;
    *usage = 0;
    *mod_bit = 0;
    for (int i = 0; i < 7; i++) {
        if (MOD_ADB[i] == adb) {
            *mod_bit = MOD_BIT[i];
            return 1;
        }
    }
    for (int u = 0; u < (int)sizeof HID_TO_ADB; u++) {
        if (HID_TO_ADB[u] == adb) {
            *usage = (uint8_t)u;
            return 1;
        }
    }
    return 0;
}

// ---- the keyboard's state as a HID boot report ------------------------------------------

static void keyChange(uint8_t adb_byte, void (*report)(const uint8_t r[8]))
{
    if (adb_byte == 0xff) {
        return;                                 // no key
    }
    int up = adb_byte & 0x80;
    uint8_t code = adb_byte & 0x7f;
    uint8_t usage;
    uint8_t mod;
    if (code == 0x7f || !seAdbKeyToHid(code, &usage, &mod)) {
        return;                                 // the power key, or a code without a usage
    }
    if (mod) {
        kb_mods = up ? (uint8_t)(kb_mods & ~mod) : (uint8_t)(kb_mods | mod);
    } else if (code == 0x39) {
        // Caps Lock locks on an ADB keyboard (down when it engages, up when it lets go):
        // a press and a release either way, as a USB keyboard's key
        uint8_t r[8] = { kb_mods, 0, 0x39, 0, 0, 0, 0, 0 };
        report(r);
        r[2] = 0;
        report(r);
        return;
    } else if (up) {
        for (int i = 0; i < 6; i++) {
            if (kb_keys[i] == usage) {
                kb_keys[i] = 0;
            }
        }
    } else {
        int have = 0;
        for (int i = 0; i < 6; i++) {
            have |= kb_keys[i] == usage;
        }
        for (int i = 0; i < 6 && !have; i++) {
            if (!kb_keys[i]) {
                kb_keys[i] = usage;
                have = 1;
            }
        }
    }
    uint8_t r[8] = { kb_mods, 0, kb_keys[0], kb_keys[1], kb_keys[2], kb_keys[3], kb_keys[4], kb_keys[5] };
    report(r);
}

// ---- one step: the mouse and the keyboard in turn ----------------------------------------

static int turn;
static uint32_t errors;

void seAdbStep(void (*mouse)(int dx, int dy, unsigned buttons), void (*report)(const uint8_t r[8]),
               struct SeAdbStats *st)
{
    int addr = (turn++ & 1) ? SE_ADB_KEYBOARD : SE_ADB_MOUSE;
    uint8_t d[8];
    int from;
    int n = seAdbTalk(addr, 0, d, 8, &from);
    if (n >= 2 && st && st->raw_logged < 80 && st->log) {
        st->raw_logged++;
        st->log(addr, from, n, d);
    }
    if (n < 0) {
        errors++;
        if (st) {
            st->errors = errors;
        }
        return;
    }
    if (st) {
        st->talks++;
    }
    if (n != 2) {
        return;                                 // register 0 of a mouse or keyboard is two bytes: anything else is not taken
    }
    if (from == SE_ADB_MOUSE) {
        int dy = d[0] & 0x7f;
        int dx = d[1] & 0x7f;
        dy = dy & 0x40 ? dy - 0x80 : dy;        // 7-bit two's complement
        dx = dx & 0x40 ? dx - 0x80 : dx;
        unsigned buttons = (d[0] & 0x80) ? 0 : 1u;   // bit 7 clear: the button is down
        mouse(dx, dy, buttons);
        if (st) {
            st->mouse_reports++;
        }
    } else if (from == SE_ADB_KEYBOARD) {
        keyChange(d[0], report);
        keyChange(d[1], report);
        if (st) {
            st->key_reports++;
        }
    }
}
