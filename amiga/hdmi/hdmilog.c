/* SPDX-License-Identifier: GPL-2.0-only
 * C:HDMILog - what Alice68's HDMI card is doing, and the kernel's log.
 *
 * The card (third_party/Emu68/src/alice/alice_hdmi.h) keeps the kernel's log in a ring of 28 KB
 * that a 68k reset does not clear. When a screen goes wrong (HDMI garbled, the SE dark), reset
 * (Ctrl-Amiga-Amiga), hold Shift while booting so PrismRTG stays on the chipset screen, and run
 *   HDMILog            the card's state and the whole log
 *   HDMILog TAIL       the card's state and the last 40 lines
 *   HDMILog >RAM:log   into a file
 *   HDMILog SPEED      how fast the 68k reads and writes the card's memory, next to other memory
 *                      (with the memory cached, the default, and with hdmi.cache=off to compare)
 * Ctrl-C stops it. */
#include "../amiga.h"
#include "../../third_party/Emu68/src/alice/alice_hdmi.h"

void *memcpy(void *d, const void *s, unsigned long n) { UBYTE *a = d; const UBYTE *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned long n) { UBYTE *a = d; while (n--) *a++ = (UBYTE)c; return d; }

static APTR dos;
static ULONG out;
static void puts_(const char *s) { LONG n = 0; while (s[n]) n++; Write(dos, out, s, n); }
static void hex(ULONG v) { char b[10]; b[0] = '$'; for (int i = 0; i < 8; i++) b[1 + i] = "0123456789abcdef"[(v >> ((7 - i) * 4)) & 15]; b[9] = 0; puts_(b); }
static void dec(ULONG v) { char b[12]; int n = 11; b[n] = 0; do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v); puts_(b + n); }
static void sdec(LONG v) { if (v < 0) { puts_("-"); v = -v; } dec((ULONG)v); }
static int brk(void) { return (SetSignal(0, 1u << 12) & (1u << 12)) != 0; }
static APTR AllocMem(ULONG n, ULONG flags) { return (APTR)lvo(SYSBASE, -198, n, flags, 0, 0); }
struct DateStamp_ { LONG days, minute, tick; };
static ULONG ticks(void)                     /* 1/50 s since midnight (DateStamp) */
{
    struct DateStamp_ d;
    lvo_d1(dos, -192, (ULONG)&d);
    return (ULONG)(d.minute * 3000 + d.tick);
}

/* SPEED: one test, for about a second, a block of 64 KB at a time (with multitasking stopped
   for each block): how = 0 read, 1 write (the block's own bytes back, so nothing changes),
   2 read and write each longword in place (as copying a window does). */
static volatile ULONG sink;
static void speed(const char *name, volatile ULONG *mem, ULONG bytes, ULONG *spare, int how)
{
    ULONG done = 0, t0 = ticks(), t, off = 0, longs = 0x10000 / 4;
    do {
        volatile ULONG *p = mem + off / 4;
        ULONG sum = 0;
        Forbid();
        if (how == 0) {
            for (ULONG i = 0; i < longs; i += 4) sum += p[i] + p[i + 1] + p[i + 2] + p[i + 3];
        } else if (how == 1) {
            for (ULONG i = 0; i < longs; i++) spare[i] = p[i];
            for (ULONG i = 0; i < longs; i += 4) { p[i] = spare[i]; p[i + 1] = spare[i + 1]; p[i + 2] = spare[i + 2]; p[i + 3] = spare[i + 3]; }
        } else {
            for (ULONG i = 0; i < longs; i++) p[i] = p[i];
        }
        Permit();
        sink += sum;
        done += 0x10000;
        off = (off + 0x10000) % bytes;
        t = ticks();
    } while ((t - t0) < 50 && t >= t0 && !brk());
    if (t < t0 || t == t0) t = t0 + 1;
    puts_(name);
    dec(done / 1024 * 50 / (t - t0)); puts_(" KB/s\n");
}

static void speeds(volatile struct ah_hdr *h, volatile struct ah_req *r)
{
    ULONG bytes = 0x100000;                         /* 1 MB from the shown screen's first pixel */
    ULONG *spare = AllocMem(0x10000, 0x10000);      /* MEMF_CLEAR, anywhere */
    ULONG *fast = AllocMem(bytes, 0x10000);
    volatile ULONG *card = (volatile ULONG *)(r->on ? r->addr : h->vram);
    if (r->on && r->pitch * r->height < bytes) bytes = r->pitch * r->height & ~0xFFFFu;
    if (!spare || !fast || bytes < 0x10000) { puts_("SPEED: not enough memory\n"); goto out; }
    puts_(h->options & AH_OPT_CACHED ? "the card's memory is cached (hdmi.cache=off to compare)\n"
                                     : "the card's memory is write-through, reads uncached (hdmi.cache=off)\n");
    speed("card memory, read:          ", card, bytes, spare, 0);
    speed("card memory, write:         ", card, bytes, spare, 1);
    speed("card memory, read+write:    ", card, bytes, spare, 2);
    speed("other memory, read:         ", fast, bytes, spare, 0);
    speed("other memory, write:        ", fast, bytes, spare, 1);
    speed("other memory, read+write:   ", fast, bytes, spare, 2);
    if (h->options & AH_OPT_CACHED) {
        puts_("writing the shown screen out for HDMI: "); dec(h->clean_us); puts_(" us a frame (longest ");
        dec(h->clean_max_us); puts_(" us)\n");
    }
out:
    if (fast) FreeMem(fast, 0x100000);
    if (spare) FreeMem(spare, 0x10000);
}

static const char *state(ULONG s)
{
    return s == AH_ST_OFF ? "off (the chipset's picture)" : s == AH_ST_SHOWN ? "showing the card's surface"
         : s == AH_ST_REFUSED ? "REFUSED the request" : s == AH_ST_NOHVS ? "no display list (not a Pi 3?)" : "?";
}

static void request(const char *name, volatile struct ah_req *r)
{
    puts_(name);
    puts_(": seq "); dec(r->seq);
    puts_(r->on ? ", on, " : ", off, ");
    dec(r->width); puts_("x"); dec(r->height);
    puts_(" format "); dec(r->format);
    puts_(", "); dec(r->pitch); puts_(" bytes a row, at "); hex(r->addr);
    puts_(", flags "); dec(r->flags);
    puts_("\n   pointer "); puts_(r->cur_on ? "on " : "off "); dec(r->cur_w); puts_("x"); dec(r->cur_h);
    puts_(" at "); sdec(r->cur_x); puts_(","); sdec(r->cur_y); puts_("\n");
}

int hdmilog_main(const char *args, ULONG len)
{
    int tail = 0, fast = 0;
    for (ULONG i = 0; i + 3 < len; i++) {
        if ((args[i] | 32) == 't' && (args[i + 1] | 32) == 'a' && (args[i + 2] | 32) == 'i' && (args[i + 3] | 32) == 'l') tail = 1;
        if (i + 4 < len && (args[i] | 32) == 's' && (args[i + 1] | 32) == 'p' && (args[i + 2] | 32) == 'e' && (args[i + 3] | 32) == 'e' && (args[i + 4] | 32) == 'd') fast = 1;
    }
    dos = OpenLibrary("dos.library", 36);
    if (!dos) return 20;
    out = Output(dos);
    APTR eb = OpenLibrary("expansion.library", 37);
    struct ConfigDev *cd = eb ? FindConfigDev(eb, 0, AH_MANUFACTURER, AH_PRODUCT) : 0;
    if (!cd) {
        puts_("HDMILog: no HDMI card on the bus (Alice68's SE board, a Pi 3, without hdmi.card=off)\n");
        if (eb) CloseLibrary(eb);
        CloseLibrary(dos);
        return 10;
    }
    volatile UBYTE *b = (volatile UBYTE *)cd->cd_BoardAddr;
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)b;
    puts_("Alice68 HDMI card at "); hex((ULONG)b);
    puts_(", version "); dec(h->version); puts_(h->magic == AH_MAGIC ? "\n" : " (no magic!)\n");
    puts_("picture memory "); hex(h->vram); puts_(", "); dec(h->vram_size >> 20); puts_(" MB; HDMI ");
    dec(h->native_w); puts_("x"); dec(h->native_h); puts_("; the SE "); dec(h->se_w); puts_("x"); dec(h->se_h);
    puts_("\nformats "); hex(h->formats); puts_(", options "); hex(h->options);
    puts_(", chipset frames "); dec(h->frames); puts_("\n");
    puts_("HDMI (unit 0): "); puts_(state(h->state)); puts_(", request taken "); dec(h->done_seq); puts_("\n");
    puts_("SE (unit 1):   "); puts_(state(h->se_state)); puts_(", request taken "); dec(h->se_done_seq); puts_("\n");
    puts_("refused: "); dec(h->errors); puts_(" times, last reason "); dec(h->why);
    puts_(" (1 not in the card's memory, 2 size, 3 format, 4 pitch)\n");
    request("HDMI request", (volatile struct ah_req *)(b + AH_OFF_REQ));
    request("SE request", (volatile struct ah_req *)(b + AH_OFF_REQ_SE));
    if (h->options & AH_OPT_CACHED) {
        puts_("memory cached; writing the shown screen out for HDMI took "); dec(h->clean_us);
        puts_(" us last frame, at most "); dec(h->clean_max_us); puts_(" us\n");
    }
    if (fast) {
        speeds(h, (volatile struct ah_req *)(b + AH_OFF_REQ));
        CloseLibrary(eb);
        CloseLibrary(dos);
        return 0;
    }

    ULONG pos = h->log_pos;
    ULONG n = pos < AH_LOG_BYTES ? pos : AH_LOG_BYTES;
    ULONG start = pos - n;
    volatile UBYTE *ring = b + AH_OFF_LOG;
    if (tail) {             /* from the 41st newline back */
        ULONG lines = 0, k = n;
        while (k > 0) {
            if (ring[(start + k - 1) % AH_LOG_BYTES] == '\n' && ++lines > 40) break;
            k--;
        }
        start += k;
        n -= k;
    }
    puts_("---- the kernel's log ("); dec(n); puts_(" of "); dec(pos); puts_(" characters) ----\n");
    char buf[256];
    ULONG f = 0;
    for (ULONG i = 0; i < n; i++) {
        char c = (char)ring[(start + i) % AH_LOG_BYTES];
        buf[f++] = (c == '\n' || (c >= 32 && c < 127)) ? c : '.';
        if (f == sizeof buf || c == '\n') {
            Write(dos, out, buf, (LONG)f);
            f = 0;
            if (brk()) { puts_("***Break\n"); break; }
        }
    }
    if (f) Write(dos, out, buf, (LONG)f);
    puts_("\n");
    CloseLibrary(eb);
    CloseLibrary(dos);
    return 0;
}
