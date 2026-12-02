// SPDX-License-Identifier: GPL-2.0-only
//
// se_adb.h - the SE board's ADB host (se_adb.c): the SE's own keyboard and
// mouse through its VIA. Host-independent; docs/SE-BRINGUP.md, step 14.

#ifndef ALICE_SE_ADB_H
#define ALICE_SE_ADB_H

#include <stdint.h>

#define SE_ADB_KEYBOARD 2
#define SE_ADB_MOUSE    3

// The VIA's registers (0-15) on the SE's bus, and a clock in microseconds.
struct SeAdbIo {
    uint8_t (*read)(int reg);
    void (*write)(int reg, uint8_t value);
    uint64_t (*now_us)(void);
};

struct SeAdbStats {
    uint32_t talks;
    uint32_t mouse_reports;
    uint32_t key_reports;
    uint32_t errors;
    uint32_t raw_logged;
    // the first answers, raw, for the log (NULL: none)
    void (*log)(int addr, int from, int n, const uint8_t *d);
};

// The trace of the last transaction: each flag, what kind ('c' the command's, 'd' a data
// byte's, 't'/'T' a flag that never came), the state, the line (1 low) and the byte.
#define SE_ADB_TRACE_FLAGS 12
struct SeAdbFlag {
    char kind;
    uint8_t state;
    uint8_t low;
    uint8_t byte;
};
struct SeAdbTrace {
    uint8_t cmd;
    int n;
    struct SeAdbFlag flag[SE_ADB_TRACE_FLAGS];
};
const struct SeAdbTrace *seAdbTrace(void);
void seAdbTraceStart(uint8_t cmd);

int seAdbInit(const struct SeAdbIo *ops);
int seAdbReset(void);
// Talk register reg of addr: the bytes into out, how many (0: no answer, -1:
// the transceiver did not clock); *from is the device they came from (the
// autopoll's, if the transceiver had an answer of its own waiting).
int seAdbTalk(int addr, int reg, uint8_t *out, int max, int *from);
int seAdbKeyToHid(uint8_t adb, uint8_t *usage, uint8_t *mod_bit);
// One poll, the mouse and the keyboard in turn: the mouse's movement and button
// to mouse(), the keyboard's state as HID boot reports to report().
void seAdbStep(void (*mouse)(int dx, int dy, unsigned buttons), void (*report)(const uint8_t r[8]),
               struct SeAdbStats *st);

#endif // ALICE_SE_ADB_H
