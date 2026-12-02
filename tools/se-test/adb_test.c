/* SPDX-License-Identifier: MPL-2.0
 *
 * adb_test.c - the SE board's ADB host (src/alice/se/se_adb.c) on a PC, against a
 * model of the SE's VIA and its ADB transceiver with a real keyboard (address 2) and
 * a real mouse (address 3) behind it. The model is Aurora68's (tools/adb_test.c,
 * MPL-2.0, the same owner), taken unchanged; docs/SE-BRINGUP.md, step 14.
 * Each scene runs with a transceiver like MAME's model (its line low through a
 * time-out) and like a real one (its idle event with the line low and the command
 * as its first byte). Expect "ALL OK".
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "se_adb.h"

static uint64_t clk;
static int fails, checks;
static void ok(int c, const char *what) { checks++; if (!c) { fails++; printf("FAIL: %s\n", what); } }

/* ---- the wire: the SE's VIA, its transceiver, a real keyboard and mouse ---- */
static struct { uint8_t orb, sr, acr, ier, ifr; } rv;
struct rdev { int addr, handler, has; uint8_t d[2]; };
static struct rdev rk, rm;
static struct {
    int st, mame_like;
    int hw;                                  /* a real transceiver's idle event: the line low, the autopolled command first (Linux, docs/27) */
    int hw_timeout, timed_out;               /* and a time-out of its autopoll shown once per idle spell, the line high (Linux's "bus timeout") */
    uint8_t data[8]; int n, pos, line_low, srq;
    int listening, laddr, lreg, ln; uint8_t lb[8];
    int pending;                             /* a byte clocked in the idle state: its data waits for state 1 */
    uint8_t last_cmd;
    uint64_t next_poll;
    uint32_t unexpected, preempted, cmds, events;
} tr;
static struct rdev *rdev_at(int a) { return rk.addr == a ? &rk : rm.addr == a ? &rm : 0; }
static int real_talk(int addr, int reg, uint8_t *o)
{
    struct rdev *d = rdev_at(addr);
    if (!d) return 0;
    if (reg == 3) { o[0] = (uint8_t)(0x60 | d->addr); o[1] = (uint8_t)d->handler; return 2; }
    if (reg == 0 && d->has) { o[0] = d->d[0]; o[1] = d->d[1]; d->has = 0; return 2; }
    return 0;
}
static int real_srq(int addr) { return (rk.has && rk.addr != addr) || (rm.has && rm.addr != addr); }
static uint32_t stale_flags;                 /* a data state entered with the flag still set (this test's addition) */
static void tr_state(int s)
{
    int old = tr.st;
    if ((s == 1 || s == 2) && (rv.ifr & 4) && !tr.pending) stale_flags++;   /* a real VIA would show the old flag at once */
    tr.st = s;
    tr.timed_out = 0;
    if (s == 0) {
        if (tr.pending) { tr.line_low = 1; tr.preempted++; rv.ifr |= 4; return; }   /* its own byte first: the command is not sent */
        uint8_t c = rv.sr;
        int addr = c >> 4, kind = (c >> 2) & 3;
        tr.cmds++; tr.last_cmd = c; tr.line_low = 0; tr.n = tr.pos = 0; tr.listening = 0; tr.srq = 0;
        if (kind == 3) { tr.n = real_talk(addr, c & 3, tr.data); tr.srq = real_srq(addr); }
        else if (kind == 2) { tr.listening = 1; tr.laddr = addr; tr.lreg = c & 3; tr.ln = 0; }
        else if ((c & 15) == 0) { if (rk.addr >= 0) rk.addr = 2; if (rm.addr >= 0) rm.addr = 3; }   /* SendReset: the devices there back home */
        rv.ifr |= 4;
    } else if (s == 3) {
        tr.line_low = 0; tr.next_poll = clk + 11000;
        if (old == 0 && !tr.listening && (tr.n || tr.srq)) { tr.pos = 0; tr.pending = 1; tr.events++; rv.sr = tr.hw ? tr.last_cmd : 0; tr.line_low = tr.hw; rv.ifr |= 4; }   /* the Talk's answer, as an event */
    } else {
        if (tr.pending) tr.pending = 0;      /* the data of its own event */
        else if (old == 3) tr.unexpected++;  /* the data states out of idle, and nothing to give */
        if (tr.listening) { if (tr.ln < 8) tr.lb[tr.ln++] = rv.sr; }
        else if (tr.pos < tr.n) { rv.sr = tr.data[tr.pos++]; tr.line_low = tr.pos == 2 && tr.srq; }   /* a service request shows at the second byte */
        else {
            int k = tr.pos++ - tr.n;         /* bytes past the data: the end; with no data, the time-out, the service request, the end */
            rv.sr = 0xff;
            tr.line_low = tr.n || k != 1 || tr.srq || tr.mame_like;
        }
        rv.ifr |= 4;
    }
}
/* the transceiver's autopoll in the idle state: the device last talked to answers, or another one asks for service */
static void tr_time(void)
{
    if (tr.st != 3 || tr.pending || clk < tr.next_poll) return;
    tr.next_poll = clk + 11000;
    if ((tr.last_cmd & 15) != 0x0c) return;
    int addr = tr.last_cmd >> 4;
    int n = real_talk(addr, 0, tr.data), srq = real_srq(addr);
    if (!n && !srq) {
        if (tr.hw_timeout && !tr.timed_out) { tr.timed_out = 1; rv.sr = 0xff; tr.line_low = 0; rv.ifr |= 4; }   /* no event to read: Linux stays idle */
        return;
    }
    tr.n = n; tr.pos = 0; tr.srq = srq; tr.pending = 1; tr.events++;
    rv.sr = tr.hw ? tr.last_cmd : 0; tr.line_low = tr.hw; rv.ifr |= 4;
}
static void wire_write(uint32_t reg, uint8_t v)
{
    switch (reg) {
    case 0: {
        int old = (rv.orb >> 4) & 3, s = (v >> 4) & 3;
        if (tr.listening && (s == 0 || s == 3) && old != 0) {            /* a Listen's bytes are out: register 3 moves a real device */
            struct rdev *d = rdev_at(tr.laddr);
            if (d && tr.ln >= 2 && tr.lreg == 3 && (tr.lb[1] == 0xfe || tr.lb[1] == 0)) d->addr = tr.lb[0] & 15;
            tr.listening = 0;
        }
        rv.orb = v;
        if (s != old) tr_state(s);
        break;
    }
    case 10: rv.sr = v; rv.ifr &= ~4; break;
    case 11: rv.acr = v; break;
    case 13: rv.ifr &= (uint8_t)~(v & 0x7f); break;
    case 14: if (v & 0x80) rv.ier |= v & 0x7f; else rv.ier &= (uint8_t)~(v & 0x7f); break;
    default: break;
    }
}
static uint8_t wire_read(uint32_t reg)
{
    switch (reg) {
    case 0: return (uint8_t)((rv.orb & 0xf7) | (tr.line_low ? 0 : 8));
    case 10: rv.ifr &= ~4; return rv.sr;
    case 11: return rv.acr;
    case 13: return (uint8_t)(rv.ifr | ((rv.ifr & rv.ier & 0x7f) ? 0x80 : 0));
    case 14: return (uint8_t)(rv.ier | 0x80);
    default: return 0;
    }
}

/* ---- the host's view: the VIA's registers, a microsecond clock ---- */
static uint8_t io_read(int reg) { clk += 1; tr_time(); return wire_read((uint32_t)reg); }
static void io_write(int reg, uint8_t v) { clk += 1; wire_write((uint32_t)reg, v); tr_time(); }
static uint64_t io_now(void) { return clk; }
static const struct SeAdbIo IO = { io_read, io_write, io_now };

static int m_dx, m_dy, m_calls; static unsigned m_b;
static void on_mouse(int dx, int dy, unsigned b) { m_dx = dx; m_dy = dy; m_b = b; m_calls++; }
static uint8_t last_report[8]; static int reports;
static void on_report(const uint8_t r[8]) { memcpy(last_report, r, 8); reports++; }
static int has_key(uint8_t u) { for (int i = 2; i < 8; i++) if (last_report[i] == u) return 1; return 0; }

static void reset_world(int mame_like, int hw)
{
    memset(&rv, 0, sizeof rv); memset(&tr, 0, sizeof tr);
    rv.orb = 0x30; tr.st = 3; tr.mame_like = mame_like; tr.hw = hw;
    memset(&rk, 0, sizeof rk); memset(&rm, 0, sizeof rm);
    rk.addr = 2; rk.handler = 1; rm.addr = 3; rm.handler = 1;
    m_calls = 0; reports = 0; memset(last_report, 0, 8);
    seAdbInit(&IO);
}

static void steps(int n) { struct SeAdbStats st = { 0 }; for (int i = 0; i < n; i++) { seAdbStep(on_mouse, on_report, &st); clk += 5000; } }

static void scenes(int mame_like, int hw)
{
    char what[160];
    const char *v = hw ? "real-like" : mame_like ? "MAME-like" : "plain";
#define CHECK(c, s) do { snprintf(what, sizeof what, "%s: %s", v, s); ok(c, what); } while (0)

    reset_world(mame_like, hw);
    stale_flags = 0;
    steps(6);
    CHECK(m_calls == 0 && reports == 0, "nothing to say: no reports");
    CHECK(stale_flags == 0, "never a data state with the last byte's flag still set (the SE's first run: the command read back as data)");
    CHECK(tr.unexpected == 0, "nothing to say: never a data state out of idle without an event");

    reset_world(mame_like, hw);
    rm.has = 1; rm.d[0] = 0x7d; rm.d[1] = 0x05;       /* button down (bit 7 clear), dy -3, dx +5 */
    steps(4);
    CHECK(m_calls == 1 && m_dx == 5 && m_dy == -3 && m_b == 1, "the mouse: dx +5, dy -3, button down");

    reset_world(mame_like, hw);
    rm.has = 1; rm.d[0] = 0x81; rm.d[1] = 0x7f;       /* button up, dy +1, dx -1 */
    steps(4);
    CHECK(m_calls == 1 && m_dx == -1 && m_dy == 1 && m_b == 0, "the mouse: dx -1, dy +1, button up");

    reset_world(mame_like, hw);
    rk.has = 1; rk.d[0] = 0x00; rk.d[1] = 0xff;       /* A down */
    steps(4);
    CHECK(reports >= 1 && has_key(0x04) && last_report[0] == 0, "the keyboard: A down is HID usage 4");
    rk.has = 1; rk.d[0] = 0x80; rk.d[1] = 0xff;       /* A up */
    steps(4);
    CHECK(!has_key(0x04), "the keyboard: A up releases it");

    reset_world(mame_like, hw);
    rk.has = 1; rk.d[0] = 0x37; rk.d[1] = 0x38;       /* Command and Shift down */
    steps(4);
    CHECK(last_report[0] == (0x08 | 0x02), "the keyboard: Command and Shift as the GUI and Shift modifiers");
    rk.has = 1; rk.d[0] = 0x0c; rk.d[1] = 0xb7;       /* Q down, Command up */
    steps(4);
    CHECK(has_key(0x14) && last_report[0] == 0x02, "the keyboard: Q down (usage 20) with Shift held");

    /* the autopoll: the mouse was the last talked to; its data arrives while idle */
    reset_world(mame_like, hw);
    steps(2);                                         /* mouse, keyboard: the keyboard is last */
    steps(1);                                         /* the mouse again: now it is last */
    rm.has = 1; rm.d[0] = 0x7e; rm.d[1] = 0x02;       /* button down, dy -2, dx +2 */
    clk += 30000;                                     /* time for an autopoll, if the host were idle */
    tr_time();
    steps(2);                                         /* the keyboard's turn, then the mouse's */
    CHECK(m_calls >= 1 && m_dx == 2 && m_dy == -2, "no idle: the mouse's data is read at its own turn");
    CHECK(tr.unexpected == 0, "never a data state out of idle without an event");
    CHECK(tr.events == 0 && tr.preempted == 0, "no idle after the first command: no autopoll event, no command crossed");

    /* a service request: the keyboard has data while the mouse is talked to */
    reset_world(mame_like, hw);
    steps(1);                                         /* the mouse */
    rk.has = 1; rk.d[0] = 0x01; rk.d[1] = 0xff;       /* S down */
    steps(4);
    CHECK(has_key(0x16), "a service request: the keyboard's S is read at its turn");
#undef CHECK
}

int main(void)
{
    scenes(0, 0);
    scenes(1, 0);
    scenes(0, 1);
    /* the key table: every letter and digit has a usage */
    int missing = 0;
    for (int u = 4; u <= 0x27; u++) {
        int found = 0;
        for (int a = 0; a < 0x80 && !found; a++) {
            uint8_t uu, m;
            if (seAdbKeyToHid((uint8_t)a, &uu, &m) && uu == u) found = 1;
        }
        missing += !found;
    }
    ok(missing == 0, "the key table: every letter and digit (usages 4-39) reachable");
    printf("%d checks, %d failed\n%s\n", checks, fails, fails ? "FAILED" : "ALL OK");
    return fails != 0;
}
