/* SPDX-License-Identifier: GPL-2.0-only
 * Alice68 SCSI - the Macintosh SE's own SCSI bus, as alice68scsi.device sees it.
 *
 *   Alice68 SCSI                  the bus's state and every device on it (IDs 0-6)
 *   Alice68 SCSI ID n READ block  the first 64 bytes of that block of device n
 *
 * The bus's state comes from the kernel's SCSI card (alice_scsi.h); the devices are
 * asked through alice68scsi.device (DEVS:), INQUIRY and READ CAPACITY by HD_SCSICMD,
 * the block by CMD_READ. Read-only, as the driver is in its first stage.
 * docs/SE-BRINGUP.md, step 23. */
#include "../amiga.h"
#include "../../third_party/Emu68/src/alice/alice_scsi.h"

void *memcpy(void *d, const void *s, unsigned long n) { UBYTE *a = d; const UBYTE *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned long n) { UBYTE *a = d; while (n--) *a++ = (UBYTE)c; return d; }

struct IOStdReq { struct IORequest io; ULONG io_Actual, io_Length; APTR io_Data; ULONG io_Offset; };
struct SCSICmd {
    UWORD *scsi_Data;
    ULONG  scsi_Length, scsi_Actual;
    UBYTE *scsi_Command;
    UWORD  scsi_CmdLength, scsi_CmdActual;
    UBYTE  scsi_Flags, scsi_Status;
    UBYTE *scsi_SenseData;
    UWORD  scsi_SenseLength, scsi_SenseActual;
} __attribute__((packed));
ACHECK(sizeof(struct SCSICmd) == 30);
#define CMD_READ    2
#define HD_SCSICMD  28
#define SCSIF_READ  1
#define SCSIF_AUTOSENSE 2

static APTR dos;
static ULONG out;
static void puts_(const char *s) { LONG n = 0; while (s[n]) n++; Write(dos, out, s, n); }
static void putn(const char *s, int n) { Write(dos, out, s, n); }
static void dec(ULONG v) { char b[12]; int n = 11; b[n] = 0; do { b[--n] = (char)('0' + v % 10); v /= 10; } while (v); puts_(b + n); }
static void hex2(UBYTE v) { char b[3] = { "0123456789abcdef"[v >> 4], "0123456789abcdef"[v & 15], 0 }; puts_(b); }

static APTR CreateMsgPort(void)                     { return (APTR)lvo(SYSBASE, -666, 0, 0, 0, 0); }
static void DeleteMsgPort(APTR p)                   { lvo(SYSBASE, -672, 0, 0, (ULONG)p, 0); }
static APTR CreateIORequest(APTR p, ULONG n)        { return (APTR)lvo(SYSBASE, -654, n, 0, (ULONG)p, 0); }
static void DeleteIORequest(APTR io)                { lvo(SYSBASE, -660, 0, 0, (ULONG)io, 0); }
static BYTE DoIO(APTR io)                           { return (BYTE)lvo(SYSBASE, -456, 0, 0, 0, (ULONG)io); }

static const char *const BUS[] = { "not tested yet (the first command tests it)", "terminated and free",
                                   "floating: nothing on it, or no terminator (the 5380 is left alone)",
                                   "off (se.scsi=off in cmdline.txt)", "none (the QEMU bench has no SE bus)" };
static const char *const TYPES[] = { "disk", "tape", "printer", "processor", "WORM", "CD-ROM", "scanner",
                                     "optical", "changer", "comms" };

static int word(const char **a, ULONG *n, char *w, int max)
{
    while (*n && (**a == ' ' || **a == '\t' || **a == '\n' || **a == '=')) { (*a)++; (*n)--; }
    int k = 0;
    while (*n && **a != ' ' && **a != '\t' && **a != '\n' && **a != '=') {
        char c = **a;
        if (c >= 'a' && c <= 'z') c -= 32;
        if (k < max - 1) w[k++] = c;
        (*a)++;
        (*n)--;
    }
    w[k] = 0;
    return k;
}
static int eq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int num(const char *s, ULONG *v)
{
    ULONG x = 0;
    if (!*s) return 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return 0; x = x * 10 + (ULONG)(*s - '0'); }
    *v = x;
    return 1;
}

static BYTE scsi(struct IOStdReq *io, const UBYTE *cdb, UWORD cdblen, UBYTE *buf, ULONG len, UBYTE *status)
{
    struct SCSICmd c;
    UBYTE sense[18];
    memset(&c, 0, sizeof c);
    c.scsi_Data = (UWORD *)buf;
    c.scsi_Length = len;
    c.scsi_Command = (UBYTE *)cdb;
    c.scsi_CmdLength = cdblen;
    c.scsi_Flags = SCSIF_READ | SCSIF_AUTOSENSE;
    c.scsi_SenseData = sense;
    c.scsi_SenseLength = sizeof sense;
    io->io.io_Command = HD_SCSICMD;
    io->io_Data = &c;
    io->io_Length = sizeof c;
    BYTE e = DoIO(io);
    *status = c.scsi_Status;
    return e;
}

static void field(const UBYTE *s, int n)
{
    while (n && s[n - 1] == ' ') n--;
    for (int i = 0; i < n; i++) putn(s[i] >= 32 && s[i] < 127 ? (const char *)s + i : ".", 1);
}

static void one(APTR port, ULONG id)
{
    struct IOStdReq *io = CreateIORequest(port, sizeof *io);
    puts_("  ID "); dec(id); puts_("  ");
    if (!io) { puts_("no memory\n"); return; }
    if (OpenDevice("alice68scsi.device", id, io, 0)) {
        puts_("alice68scsi.device would not open (is it in DEVS:?)\n");
        DeleteIORequest(io);
        return;
    }
    static const UBYTE inq[6] = { 0x12, 0, 0, 0, 36, 0 };
    static const UBYTE cap[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    UBYTE d[36], st;
    memset(d, 0, sizeof d);
    BYTE e = scsi(io, inq, 6, d, 36, &st);
    if (e == 44) {
        puts_("-\n");
    } else if (e) {
        puts_("error "); dec((ULONG)(LONG)e); puts_(" (INQUIRY)\n");
    } else {
        field(d + 8, 8); puts_(" "); field(d + 16, 16); puts_(" "); field(d + 32, 4);
        UBYTE t = d[0] & 31;
        puts_(", "); puts_(t < 10 ? TYPES[t] : "other");
        if (d[1] & 0x80) puts_(", removable");
        UBYTE c8[8];
        memset(c8, 0, sizeof c8);
        if (!scsi(io, cap, 10, c8, 8, &st) && !st) {
            ULONG blocks = ((ULONG)c8[0] << 24 | (ULONG)c8[1] << 16 | (ULONG)c8[2] << 8 | c8[3]) + 1;
            ULONG bs = (ULONG)c8[4] << 24 | (ULONG)c8[5] << 16 | (ULONG)c8[6] << 8 | c8[7];
            ULONG kb = bs >= 1024 ? blocks * (bs / 1024) : blocks / (1024 / (bs ? bs : 512));
            puts_(", "); dec(kb / 1024); puts_("."); dec((kb % 1024) * 10 / 1024); puts_(" MB (");
            dec(blocks); puts_(" blocks of "); dec(bs); puts_(")");
        } else {
            puts_(", no capacity (no disk?)");
        }
        puts_("\n");
    }
    CloseDevice(io);
    DeleteIORequest(io);
}

static LONG readBlock(APTR port, ULONG id, ULONG block)
{
    struct IOStdReq *io = CreateIORequest(port, sizeof *io);
    if (!io) return 20;
    if (OpenDevice("alice68scsi.device", id, io, 0)) {
        puts_("Alice68 SCSI: alice68scsi.device would not open unit "); dec(id); puts_("\n");
        DeleteIORequest(io);
        return 20;
    }
    static UBYTE buf[4096];
    static const UBYTE cap[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    UBYTE c8[8], st;
    memset(c8, 0, sizeof c8);
    ULONG bs = 512;
    if (!scsi(io, cap, 10, c8, 8, &st) && !st) {
        bs = (ULONG)c8[4] << 24 | (ULONG)c8[5] << 16 | (ULONG)c8[6] << 8 | c8[7];
        if (bs == 0 || bs > sizeof buf) bs = 512;
    }
    io->io.io_Command = CMD_READ;
    io->io_Data = buf;
    io->io_Length = bs;
    io->io_Offset = block * bs;
    BYTE e = DoIO(io);
    LONG rc = 0;
    if (e) {
        puts_("Alice68 SCSI: ID "); dec(id); puts_(" block "); dec(block); puts_(": error "); dec((ULONG)(LONG)e); puts_("\n");
        rc = 10;
    } else {
        puts_("ID "); dec(id); puts_(", block "); dec(block); puts_(" ("); dec(bs); puts_(" bytes), the first 64:\n");
        for (int r = 0; r < 64; r += 16) {
            puts_("  "); hex2((UBYTE)(r >> 8)); hex2((UBYTE)r); puts_("  ");
            for (int i = 0; i < 16; i++) { hex2(buf[r + i]); puts_(i == 7 ? "  " : " "); }
            puts_(" ");
            for (int i = 0; i < 16; i++) putn(buf[r + i] >= 32 && buf[r + i] < 127 ? (const char *)buf + r + i : ".", 1);
            puts_("\n");
        }
        if (block == 0 && buf[0] == 'E' && buf[1] == 'R') puts_("  'ER': an Apple partition map's driver descriptor\n");
        if (block == 0 && buf[0] == 'R' && buf[1] == 'D' && buf[2] == 'S' && buf[3] == 'K') puts_("  'RDSK': an Amiga Rigid Disk Block\n");
    }
    CloseDevice(io);
    DeleteIORequest(io);
    return rc;
}

LONG scsi_main(const char *a, ULONG n)
{
    dos = OpenLibrary("dos.library", 36);
    if (!dos) return 20;
    out = Output(dos);
    ULONG id = 99, block = 0;
    int want_read = 0, bad = 0;
    char w[16];
    while (word(&a, &n, w, sizeof w)) {
        if (eq(w, "ID")) {
            if (!word(&a, &n, w, sizeof w) || !num(w, &id)) bad = 1;
        } else if (eq(w, "READ")) {
            want_read = 1;
            if (!word(&a, &n, w, sizeof w) || !num(w, &block)) bad = 1;
        } else {
            bad = 1;
        }
    }
    if (bad || (want_read && id > 6)) {
        puts_("Alice68 SCSI                  the SE's SCSI bus and its devices (read-only)\n"
              "Alice68 SCSI ID n READ block  the first 64 bytes of a block of device n\n");
        CloseLibrary(dos);
        return 10;
    }
    APTR eb = OpenLibrary("expansion.library", 36);
    struct ConfigDev *cd = eb ? FindConfigDev(eb, 0, AS_MANUFACTURER, AS_PRODUCT) : 0;
    if (eb) CloseLibrary(eb);
    volatile struct as_hdr *h = cd ? cd->cd_BoardAddr : 0;
    if (!h || h->magic != AS_MAGIC) {
        puts_("Alice68 SCSI: no SCSI card: this is not an Alice68 kernel on the SE board (alice68.board=se)\n");
        CloseLibrary(dos);
        return 10;
    }
    APTR port = CreateMsgPort();
    if (!port) { CloseLibrary(dos); return 20; }
    LONG rc = 0;
    if (want_read) {
        rc = readBlock(port, id, block);
    } else {
        puts_("The SE's SCSI bus: ");
        ULONG b = h->bus;
        puts_(b < 5 ? BUS[b] : "?");
        puts_(h->write_ok ? "\n" : "; read-only\n");
        ULONG busable = b == AS_BUS_FREE || b == AS_BUS_UNKNOWN;
        if (busable) {
            for (ULONG i = 0; i < 7; i++) {
                if (i != h->our_id) one(port, i);
            }
        }
        puts_("  ID "); dec(h->our_id); puts_("  the SE (Alice68)\n");
        if (busable && h->bus != AS_BUS_FREE) { puts_("The bus: "); puts_(h->bus < 5 ? BUS[h->bus] : "?"); puts_("\n"); }
        puts_("Commands "); dec(h->commands); puts_(", errors "); dec(h->errors); puts_(", bus resets "); dec(h->resets);
        puts_(", up to "); dec(h->xfer_max); puts_(" bytes a command\n");
    }
    DeleteMsgPort(port);
    CloseLibrary(dos);
    return rc;
}
