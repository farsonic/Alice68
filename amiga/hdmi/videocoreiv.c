/* SPDX-License-Identifier: GPL-2.0-only
 * videocoreiv.buffer - Alice68's HDMI card for PrismRTG: the Raspberry Pi 3's
 * HDMI output (VideoCore IV) as a framebuffer driver (PrismRTG's ".buffer"
 * interface, SDK/include/framebuffer.h), on Alice68's SE board.
 *
 * The card is a Zorro II board the kernel makes up (third_party/Emu68/src/alice/
 * alice_hdmi.h): it says where the picture memory is and how big the display is;
 * this driver writes into it which surface to show, and the pointer. The kernel
 * builds the display list (arm/aga_hvs.c aga_video_card): no VideoCore register
 * is touched from the 68k, and no mailbox call is made.
 *
 * PrismRTG's own videocore.buffer drives the Pi 4's VideoCore VI; on a Pi 3 it
 * steps aside, and this one takes the HDMI card. ENV:PrismRTG/CardDriver names
 * it (LIBS:VideoBuffers/videocoreiv.buffer). docs/SE-BRINGUP.md, step 18. */
#include "../amiga.h"
#include "../../third_party/Emu68/src/alice/alice_hdmi.h"

#define LIBNAME     "videocoreiv.buffer"
#define VERSION     1
#define REVISION    1
#define IDSTRING    "videocoreiv.buffer 1.1 (02.12.2026) Alice68 HDMI card\r\n"

#define NT_LIBRARY  9

/* ---- framebuffer.h, as the interface describes it (version 3) ---- */
#define FB_INTERFACE_VERSION 3
#define FBCAP_SCALE      (1UL << 0)
#define FBCAP_INTSCALE   (1UL << 1)
#define FBCAP_CURSOR     (1UL << 2)
#define FBCAP_PASSTHRU   (1UL << 7)
#define FBCAP_MONO       (1UL << 17)    /* black and white only: NewIntuition draws Macintosh windows there */
#define FBMF_NATIVE      (1 << 0)
#define FBMF_SCALED      (1 << 1)
#define FBDF_CONNECTED   (1 << 0)
#define FBDF_INUSE       (1 << 2)
#define FBT_Dummy        (TAG_USER + 0x46420000)
#define FBT_ToolTypes    (FBT_Dummy + 1)
#define FBT_Unit         (FBT_Dummy + 2)
#define FBT_Log          (FBT_Dummy + 3)


struct FBDevice {
    struct Library *fd_Driver;
    ULONG  fd_Version;
    char  *fd_Name;
    ULONG  fd_Caps;
    ULONG  fd_Formats;
    APTR   fd_Memory;
    ULONG  fd_MemorySize;
    UWORD  fd_NativeWidth, fd_NativeHeight, fd_NativeRefresh;
    UWORD  fd_MaxWidth, fd_MaxHeight;
    UWORD  fd_RowAlign;
    UWORD  fd_ModeCount;
    UWORD  fd_CursorSize;
    APTR   fd_DriverData;
    UWORD  fd_DisplayCount, fd_Unit;
    char  *fd_Accelerator;
    UWORD  fd_MaxBlur, fd_Latency;
    ULONG  fd_Reserved[5];
};
ACHECK(AOFF(struct FBDevice, fd_NativeWidth) == 28);
ACHECK(AOFF(struct FBDevice, fd_DriverData) == 44);
ACHECK(sizeof(struct FBDevice) == 80);

struct FBMode { UWORD fm_Width, fm_Height, fm_Refresh, fm_Flags; ULONG fm_Reserved[2]; };
ACHECK(sizeof(struct FBMode) == 16);

struct FBSurface {
    APTR  fs_Memory;
    ULONG fs_BytesPerRow;
    UWORD fs_Width, fs_Height;
    ULONG fs_Format;
    UWORD fs_Flags;
    WORD  fs_OffsetX, fs_OffsetY;
    UWORD fs_Pad;
    APTR  fs_Screen;
    ULONG fs_Reserved[3];
};
ACHECK(AOFF(struct FBSurface, fs_Format) == 12);
ACHECK(AOFF(struct FBSurface, fs_Flags) == 16);
ACHECK(sizeof(struct FBSurface) == 40);

struct FBCursor { ULONG *fc_Pixels; UWORD fc_Width, fc_Height; WORD fc_HotX, fc_HotY; };

struct FBDisplayInfo {
    UWORD di_Unit, di_Flags;
    char  di_Connector[16];
    char  di_Name[16];
    char  di_Maker[4];
    UWORD di_Product;
    ULONG di_Serial;
    UWORD di_WidthMM, di_HeightMM;
    UWORD di_NativeWidth, di_NativeHeight, di_NativeRefresh;
    UWORD di_Year;
    ULONG di_Reserved[4];
};
ACHECK(AOFF(struct FBDisplayInfo, di_Serial) == 42);
ACHECK(sizeof(struct FBDisplayInfo) == 74);

/* ---- the library ---- */
#define MAXMODES 24
#define UNITS    2                  /* 0 HDMI, 1 the SE's own screen (a second display) */
struct VCBase;
struct VCUnit {
    struct FBDevice dev;            /* first: a device pointer is a unit pointer */
    struct VCBase *b;
    UWORD   idx;
    UWORD   pad;
    ULONG   opened;
    ULONG   req_off, cursor_off;    /* its request and pointer image on the board */
    struct ah_req req;              /* what the board is told, whole */
    WORD    hot_x, hot_y;
    WORD    ptr_x, ptr_y;           /* where the pointer's hot spot is */
    ULONG   passthru;               /* FBShow(NULL) gives the screen to the chipset's picture */
    struct FBMode modes[MAXMODES];
    char    name[32];
};
struct VCBase {
    struct Library lib;
    UWORD   pad0;
    APTR    seglist;
    APTR    expansion;
    volatile UBYTE *board;
    ULONG   surf_lo, surf_hi;       /* the card's memory */
    struct VCUnit u[UNITS];
};
ACHECK(AOFF(struct VCBase, seglist) == 36);
ACHECK(AOFF(struct VCUnit, dev) == 0);

static void *mcpy(void *d, const void *s, ULONG n) { UBYTE *a = d; const UBYTE *b = s; while (n--) *a++ = *b++; return d; }
static void mzero(void *d, ULONG n) { UBYTE *a = d; while (n--) *a++ = 0; }
void *memcpy(void *d, const void *s, unsigned long n) { return mcpy(d, s, n); }
void *memset(void *d, int c, unsigned long n) { UBYTE *a = d; while (n--) *a++ = (UBYTE)c; return d; }

static inline void RawPutChar_(char c) { lvo(SYSBASE, -516, (ULONG)(UBYTE)c, 0, 0, 0); }
static void scpy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }

/* a line to the kernel's log ("[alice68" lines go to the splash and the serial log:
   arm/aga_glue.c). Not to the host's FBT_Log: called from here its code would run with this
   library's registers (a4, its small-data base, among them) and crash it. */
static void say(const char *s, ULONG v, int hex)
{
    char line[120];
    int n = 0;
    for (const char *p = "[alice68hdmi] "; *p; p++) line[n++] = *p;
    for (; *s && n < 100; s++) line[n++] = *s;
    if (hex >= 0) {
        line[n++] = ' ';
        if (hex) {
            static const char hx[] = "0123456789abcdef";
            line[n++] = '$';
            for (int i = 28; i >= 0; i -= 4) line[n++] = hx[(v >> i) & 15];
        } else {
            char d[12];
            int k = 0;
            do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            while (k) line[n++] = d[--k];
        }
    }
    line[n] = 0;
    for (int i = 0; i < n; i++) RawPutChar_(line[i]);
    RawPutChar_('\n');
}

/* the first calls, for the log: how far a host gets */
static ULONG traced;
#define TRACE(what, v) do { if (traced < 64) { traced++; say((what), (ULONG)(v), 1); } } while (0)

/* ---- the board ---- */
static volatile struct ah_hdr *hdr(struct VCBase *b) { return (volatile struct ah_hdr *)b->board; }

/* the device given, as one of this library's open units, or 0 */
static struct VCUnit *unit_of(struct VCBase *b, struct FBDevice *d)
{
    for (int i = 0; i < UNITS; i++) {
        if (d == &b->u[i].dev && b->u[i].opened) return &b->u[i];
    }
    return 0;
}

/* the request to the board: seq odd while the words change, even (and new) after */
static void send(struct VCUnit *u)
{
    volatile ULONG *q = (volatile ULONG *)(u->b->board + u->req_off);
    ULONG seq = q[0];
    if (seq & 1) seq++;
    q[0] = seq + 1;
    u->req.seq = seq + 2;
    const ULONG *r = (const ULONG *)&u->req;
    for (unsigned i = 1; i < sizeof u->req / 4; i++) q[i] = r[i];
    q[0] = seq + 2;
}

/* until the kernel has taken the last request (it looks once a chipset frame): 1 taken */
static int taken(struct VCUnit *u)
{
    volatile struct ah_hdr *h = hdr(u->b);
    volatile ULONG *done = u->idx ? &h->se_done_seq : &h->done_seq;
    ULONG f0 = h->frames;
    for (ULONG i = 0; i < 4000000u; i++) {
        if (*done == u->req.seq) return 1;
        if (h->frames - f0 > 6) break;          /* six frames: it is not coming */
    }
    return 0;
}

static void cursor_pos(struct VCUnit *u)
{
    u->req.cur_x = u->ptr_x - u->hot_x;
    u->req.cur_y = u->ptr_y - u->hot_y;
}

static const UWORD SIZES[][2] = {
    { 640, 480 }, { 640, 512 }, { 800, 600 }, { 1024, 768 }, { 1152, 864 }, { 1280, 720 }, { 1280, 800 },
    { 1280, 1024 }, { 1360, 768 }, { 1440, 900 }, { 1600, 900 }, { 1600, 1200 }, { 1680, 1050 },
    { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 }, { 2560, 1600 }, { 3840, 2160 }
};

/* the card, found once */
static int find_card(struct VCBase *b)
{
    if (b->board) return 1;
    if (!b->expansion) b->expansion = OpenLibrary("expansion.library", 37);
    if (!b->expansion) return 0;
    struct ConfigDev *cd = FindConfigDev(b->expansion, 0, AH_MANUFACTURER, AH_PRODUCT);
    if (!cd) {
        say("no HDMI card on the bus (Alice68's SE board with hdmi.card on, a Pi 3)", 0, -1);
        return 0;
    }
    volatile struct ah_hdr *h = (volatile struct ah_hdr *)cd->cd_BoardAddr;
    if (h->magic != AH_MAGIC || h->version != AH_VERSION) {
        say("HDMI card of another version: kernel and driver do not match", h->version, 0);
        return 0;
    }
    if (!h->vram_size || !h->native_w || !h->native_h) {
        say("HDMI card without picture memory or display", h->vram_size, 0);
        return 0;
    }
    b->board = (volatile UBYTE *)cd->cd_BoardAddr;
    b->surf_lo = h->vram;
    b->surf_hi = h->vram + h->vram_size;
    say("HDMI card found at", (ULONG)cd->cd_BoardAddr, 1);
    say("picture memory", h->vram, 1);
    say("display width", h->native_w, 0);
    say("display height", h->native_h, 0);
    return 1;
}

/* ---- the functions ---- */
ULONG fb_open(struct VCBase *b, struct TagItem *tags)
{
    ULONG unit = 0;
    for (struct TagItem *t = tags; t;) {
        if (t->ti_Tag == TAG_DONE) break;
        if (t->ti_Tag == TAG_MORE) { t = (struct TagItem *)t->ti_Data; continue; }
        if (t->ti_Tag == TAG_SKIP) { t += 1 + t->ti_Data; continue; }
        if (t->ti_Tag == FBT_Unit) unit = t->ti_Data;
        t++;
    }
    TRACE("FBOpen unit", unit);
    if (unit >= UNITS || !find_card(b)) return 0;
    volatile struct ah_hdr *h = hdr(b);
    if (unit == 1 && (!h->se_w || !h->se_h)) {
        say("FBOpen: unit 1 (the SE's screen) is not on this card", 0, -1);
        return 0;
    }
    struct VCUnit *u = &b->u[unit];
    if (u->opened) { u->opened++; return (ULONG)&u->dev; }
    struct FBDevice *d = &u->dev;
    mzero(d, sizeof *d);
    u->b = b;
    u->idx = (UWORD)unit;
    u->req_off = unit ? AH_OFF_REQ_SE : AH_OFF_REQ;
    u->cursor_off = unit ? AH_OFF_CURSOR_SE : AH_OFF_CURSOR;
    d->fd_Driver = &b->lib;
    d->fd_Version = FB_INTERFACE_VERSION;
    d->fd_Name = u->name;
    d->fd_Memory = (APTR)h->vram;           /* both units: the same memory, so PrismRTG can span them */
    d->fd_MemorySize = h->vram_size;
    d->fd_RowAlign = 16;
    d->fd_CursorSize = AH_CURSOR_MAX;
    d->fd_DisplayCount = UNITS;
    d->fd_Unit = (UWORD)unit;
    UWORD n = 0;
    if (unit == 0) {
        /* short: PrismRTG 0.3.1 formats "framebuffer <library> (<this>), interface ..." into a
           160-byte buffer on its stack, and a longer name overran it (the Line-F alert on the bench) */
        scpy(u->name, "VideoCore IV (Pi 3)", sizeof u->name);
        /* FBCAP_PASSTHRU only with hdmi.mirror: on the SE board the chipset's picture has a screen
           of its own, so by default HDMI keeps the card's screen when a chipset screen comes to the
           front (FBShow(NULL) below) - two screens, as a graphics card and a monitor of its own */
        u->passthru = (h->options & AH_OPT_MIRROR) != 0;
        d->fd_Caps = FBCAP_SCALE | FBCAP_INTSCALE;
        if (!(h->options & AH_OPT_NOCURSOR)) d->fd_Caps |= FBCAP_CURSOR;
        if (u->passthru) d->fd_Caps |= FBCAP_PASSTHRU;
        d->fd_Formats = h->formats;
        d->fd_NativeWidth = (UWORD)h->native_w;
        d->fd_NativeHeight = (UWORD)h->native_h;
        d->fd_NativeRefresh = h->refresh ? (UWORD)h->refresh : 6000;
        d->fd_MaxWidth = (UWORD)(h->max_w > 4095 ? 4095 : h->max_w);
        d->fd_MaxHeight = (UWORD)(h->max_h > 4095 ? 4095 : h->max_h);
        /* the modes: the display's own first, then the usual sizes that fit, scaled to it */
        u->modes[n].fm_Width = d->fd_NativeWidth;
        u->modes[n].fm_Height = d->fd_NativeHeight;
        u->modes[n].fm_Refresh = d->fd_NativeRefresh;
        u->modes[n].fm_Flags = FBMF_NATIVE;
        n++;
        for (unsigned i = 0; i < sizeof SIZES / sizeof SIZES[0] && n < MAXMODES; i++) {
            if (SIZES[i][0] > d->fd_NativeWidth || SIZES[i][1] > d->fd_NativeHeight) continue;
            if (SIZES[i][0] == d->fd_NativeWidth && SIZES[i][1] == d->fd_NativeHeight) continue;
            u->modes[n].fm_Width = SIZES[i][0];
            u->modes[n].fm_Height = SIZES[i][1];
            u->modes[n].fm_Refresh = d->fd_NativeRefresh;
            u->modes[n].fm_Flags = FBMF_SCALED;
            n++;
        }
    } else {
        /* the SE's own screen: 512 x 342, black and white, made from true-colour pixels by the
           kernel; the chipset's picture again when nothing is shown there (FBCAP_PASSTHRU), so a
           game's screen still comes up on the SE */
        scpy(u->name, "Macintosh SE", sizeof u->name);
        u->passthru = 1;
        d->fd_Caps = FBCAP_PASSTHRU | FBCAP_CURSOR | FBCAP_MONO;
        d->fd_Formats = AH_FMT_MASK(AH_FMT_A8R8G8B8) | AH_FMT_MASK(AH_FMT_B8G8R8A8);
        d->fd_NativeWidth = (UWORD)h->se_w;
        d->fd_NativeHeight = (UWORD)h->se_h;
        d->fd_NativeRefresh = 6015;
        d->fd_MaxWidth = d->fd_NativeWidth;
        d->fd_MaxHeight = d->fd_NativeHeight;
        u->modes[n].fm_Width = d->fd_NativeWidth;
        u->modes[n].fm_Height = d->fd_NativeHeight;
        u->modes[n].fm_Refresh = d->fd_NativeRefresh;
        u->modes[n].fm_Flags = FBMF_NATIVE;
        n++;
    }
    d->fd_ModeCount = n;
    mzero(&u->req, sizeof u->req);
    u->hot_x = u->hot_y = u->ptr_x = u->ptr_y = 0;
    u->opened = 1;
    return (ULONG)d;
}

ULONG fb_close(struct VCBase *b, struct FBDevice *d)
{
    TRACE("FBClose", d);
    struct VCUnit *u = unit_of(b, d);
    if (!u) return 0;
    if (--u->opened) return 0;
    u->req.on = 0;
    u->req.cur_on = 0;
    send(u);
    (void)taken(u);                 /* not scanning the card's memory any more before it is freed */
    return 0;
}

ULONG fb_getmode(struct VCBase *b, struct FBDevice *d, ULONG index, ULONG d1, struct FBMode *m)
{
    TRACE("FBGetMode", index);
    (void)d1;
    struct VCUnit *u = unit_of(b, d);
    if (!u || index >= u->dev.fd_ModeCount || !m) return 0;
    *m = u->modes[index];
    return 1;
}

static int bpp_of(ULONG f) { return f == AH_FMT_R5G6B5PC ? 2 : 4; }

static ULONG show(struct VCBase *b, struct VCUnit *u, struct FBSurface *s, ULONG px, ULONG py);

ULONG fb_show(struct VCBase *b, struct FBDevice *d, ULONG d0, ULONG d1, struct FBSurface *s)
{
    (void)d0; (void)d1;
    struct VCUnit *u = unit_of(b, d);
    TRACE(u && u->idx ? "FBShow on the SE, surface" : "FBShow on HDMI, surface", s);
    if (!u) return 0;
    return show(b, u, s, 0, 0);
}

/* FBShowPlanes: PrismRTG shows its extra displays this way, one plane, the base. Only the base is
   shown (no FBCAP_PLANES). NewIntuition and PrismRTG say which part of a spanning screen the SE
   shows (fs_OffsetX/Y, with fs_Screen set). For a caller that gives no offset and no screen, a
   surface wider than the SE that is the screen HDMI shows is taken as a screen spanning both: the
   SE shows the part beside HDMI's (to the right of it, or to the left when HDMI shows a part
   further right). Not with fs_Screen set: there an offset of 0,0 is meant (the SE above HDMI). */
struct FBPlane {
    struct FBSurface *fp_Surface;
    WORD  fp_X, fp_Y;
    UWORD fp_Width, fp_Height;
    UWORD fp_Flags, fp_Pad;
    UWORD fp_DestWidth, fp_DestHeight;
    APTR  fp_Effect;
};
ACHECK(sizeof(struct FBPlane) == 24);

ULONG fb_showplanes(struct VCBase *b, struct FBDevice *d, ULONG count, ULONG d1, struct FBPlane *pl)
{
    (void)d1;
    struct VCUnit *u = unit_of(b, d);
    TRACE(u && u->idx ? "FBShowPlanes on the SE, planes" : "FBShowPlanes on HDMI, planes", count);
    if (!u) return 0;
    if (!count || !pl || !pl[0].fp_Surface) return show(b, u, 0, 0, 0);
    struct FBSurface *s = pl[0].fp_Surface;
    TRACE("plane surface width", s->fs_Width);
    TRACE("plane surface offset x", (UWORD)s->fs_OffsetX);
    TRACE("plane x", (UWORD)pl[0].fp_X);
    TRACE("plane width", pl[0].fp_Width);
    ULONG px = pl[0].fp_X < 0 ? (ULONG)-pl[0].fp_X : 0;
    ULONG py = pl[0].fp_Y < 0 ? (ULONG)-pl[0].fp_Y : 0;
    struct VCUnit *hd = &b->u[0];
    if (u->idx == 1 && !px && !s->fs_OffsetX && !s->fs_OffsetY && !s->fs_Screen &&
        hd->opened && hd->req.on && s->fs_Width > u->dev.fd_NativeWidth) {
        ULONG bpp = s->fs_Format == AH_FMT_R5G6B5PC ? 2 : 4;
        ULONG base = (ULONG)s->fs_Memory;
        ULONG hx = hd->req.addr >= base ? ((hd->req.addr - base) % s->fs_BytesPerRow) / bpp : 0;
        if (hd->req.addr >= base && hd->req.addr < base + s->fs_BytesPerRow * s->fs_Height) {
            if (hx == 0) px = hd->req.width;                         /* HDMI on the left: the SE right of it */
            else px = hx >= u->dev.fd_NativeWidth ? hx - u->dev.fd_NativeWidth : 0;   /* or left of it */
        }
    }
    return show(b, u, s, px, py);
}

static ULONG show(struct VCBase *b, struct VCUnit *u, struct FBSurface *s, ULONG px, ULONG py)
{
    if (!s) {
        if (!u->passthru) return 1;         /* two screens: HDMI keeps the card's, the SE has the chipset's */
        u->req.on = 0;                      /* the chipset's picture (FBCAP_PASSTHRU) */
        send(u);
        (void)taken(u);
        return 1;
    }
    if (s->fs_Format >= 32 || !(u->dev.fd_Formats & AH_FMT_MASK(s->fs_Format))) {
        say("FBShow: format not shown on this display", s->fs_Format, 0);
        return 0;
    }
    ULONG bpp = (ULONG)bpp_of(s->fs_Format);
    ULONG ox = (s->fs_OffsetX > 0 ? (ULONG)s->fs_OffsetX : 0) + px;
    ULONG oy = (s->fs_OffsetY > 0 ? (ULONG)s->fs_OffsetY : 0) + py;
    ULONG w = s->fs_Width, h = s->fs_Height;
    if (ox || oy || u->idx) {               /* panning, or a part of a spanning screen: what the display holds */
        w = w > ox ? w - ox : 0;
        h = h > oy ? h - oy : 0;
        if (w > u->dev.fd_NativeWidth) w = u->dev.fd_NativeWidth;
        if (h > u->dev.fd_NativeHeight) h = u->dev.fd_NativeHeight;
    }
    ULONG addr = (ULONG)s->fs_Memory + oy * s->fs_BytesPerRow + ox * bpp;
    ULONG end = addr + s->fs_BytesPerRow * (h ? h - 1 : 0) + w * bpp;
    if (addr < b->surf_lo || end > b->surf_hi) {
        say("FBShow: surface not in the card's memory", (ULONG)s->fs_Memory, 1);
        return 0;
    }
    u->req.on = 1;
    u->req.addr = addr;
    u->req.pitch = s->fs_BytesPerRow;
    u->req.width = w;
    u->req.height = h;
    u->req.format = s->fs_Format;
    u->req.flags = s->fs_Flags & 7;
    TRACE("FBShow width", w);
    TRACE("FBShow height", h);
    TRACE("FBShow offset x", ox);
    TRACE("FBShow address", addr);
    TRACE("FBShow bytes per row", s->fs_BytesPerRow);
    send(u);
    if (!taken(u)) return 1;                /* the kernel looks once a frame: it will */
    volatile struct ah_hdr *hd = hdr(b);
    ULONG st = u->idx ? hd->se_state : hd->state;
    if (st == AH_ST_REFUSED) {
        say("FBShow: the kernel refused the surface, reason", hd->why, 0);
        return 0;
    }
    if (st == AH_ST_NOHVS) {
        say("FBShow: the kernel has no VideoCore IV display list (not a Pi 3?)", 0, -1);
        return 0;
    }
    return 1;
}

ULONG fb_setpalette(struct VCBase *b) { (void)b; TRACE("FBSetPalette", 0); return 0; }      /* no FBFMT_CLUT */
ULONG fb_setvblank(struct VCBase *b) { (void)b; TRACE("FBSetVBlank", 0); return 0; }       /* no FBCAP_VBLANK */

ULONG fb_waitvblank(struct VCBase *b, struct FBDevice *d)
{
    if (!unit_of(b, d)) return 0;
    volatile struct ah_hdr *h = hdr(b);
    ULONG f0 = h->frames;
    for (ULONG i = 0; i < 2000000u && h->frames == f0; i++) {
    }
    return 0;
}

ULONG fb_setcursor(struct VCBase *b, struct FBDevice *d, ULONG d0, ULONG d1, struct FBCursor *c)
{
    (void)d0; (void)d1;
    struct VCUnit *u = unit_of(b, d);
    TRACE(u && u->idx ? "FBSetCursor on the SE" : "FBSetCursor on HDMI", c);
    if (!u) return 0;
    if (!c || !c->fc_Pixels || !c->fc_Width || !c->fc_Height) {
        u->req.cur_on = 0;
        send(u);
        return 1;
    }
    if (!(u->dev.fd_Caps & FBCAP_CURSOR)) return 0;
    if (c->fc_Width > AH_CURSOR_MAX || c->fc_Height > AH_CURSOR_MAX) return 0;   /* the host draws it */
    volatile ULONG *img = (volatile ULONG *)(b->board + u->cursor_off);
    const ULONG *px = c->fc_Pixels;
    for (UWORD y = 0; y < c->fc_Height; y++) {
        for (UWORD x = 0; x < c->fc_Width; x++) img[y * (AH_CURSOR_PITCH / 4) + x] = px[y * c->fc_Width + x];
    }
    u->hot_x = c->fc_HotX;
    u->hot_y = c->fc_HotY;
    u->req.cur_w = c->fc_Width;
    u->req.cur_h = c->fc_Height;
    u->req.cur_gen++;
    u->req.cur_on = 1;
    cursor_pos(u);
    send(u);
    return 1;
}

ULONG fb_movecursor(struct VCBase *b, struct FBDevice *d, ULONG x, ULONG y)
{
    struct VCUnit *u = unit_of(b, d);
    if (!u) return 0;
    u->ptr_x = (WORD)x;
    u->ptr_y = (WORD)y;
    LONG ox = u->req.cur_x, oy = u->req.cur_y;
    cursor_pos(u);
    if (u->req.cur_x != ox || u->req.cur_y != oy) send(u);
    return 0;
}

ULONG fb_flush(struct VCBase *b) { (void)b; return 0; }   /* the memory is write-through: the HVS sees it */
ULONG fb_setpower(struct VCBase *b) { (void)b; return 0; }
/* not offered: FALSE, and the host does the work (framebuffer.h); traced, to see what a host asks */
ULONG fb_fill(struct VCBase *b) { (void)b; return 0; }
ULONG fb_copy(struct VCBase *b) { (void)b; return 0; }
ULONG fb_sync(struct VCBase *b) { (void)b; return 0; }
ULONG fb_blend(struct VCBase *b) { (void)b; TRACE("FBBlend (not offered)", 0); return 0; }
ULONG fb_blur(struct VCBase *b) { (void)b; TRACE("FBBlur (not offered)", 0); return 0; }
ULONG fb_res(struct VCBase *b) { (void)b; TRACE("a reserved function", 0); return 0; }

ULONG fb_getdisplay(struct VCBase *b, struct FBDevice *d, ULONG unit, ULONG d1, struct FBDisplayInfo *di)
{
    TRACE("FBGetDisplay", unit);
    (void)d1;
    if (!unit_of(b, d) || unit >= UNITS || !di || !b->u[unit].opened) {
        if (!di || unit >= UNITS) return 0;
    }
    volatile struct ah_hdr *h = hdr(b);
    mzero(di, sizeof *di);
    di->di_Unit = (UWORD)unit;
    di->di_Flags = FBDF_CONNECTED | (d == &b->u[unit].dev ? FBDF_INUSE : 0);
    if (unit == 0) {
        scpy(di->di_Connector, "HDMI-0", sizeof di->di_Connector);
        di->di_NativeWidth = (UWORD)h->native_w;
        di->di_NativeHeight = (UWORD)h->native_h;
        di->di_NativeRefresh = h->refresh ? (UWORD)h->refresh : 6000;
    } else {
        scpy(di->di_Connector, "SE-internal", sizeof di->di_Connector);
        scpy(di->di_Name, "Macintosh SE", sizeof di->di_Name);
        scpy(di->di_Maker, "APP", sizeof di->di_Maker);
        di->di_WidthMM = 171;               /* the SE's 9-inch screen at 72 dpi, near enough */
        di->di_HeightMM = 114;
        di->di_NativeWidth = (UWORD)h->se_w;
        di->di_NativeHeight = (UWORD)h->se_h;
        di->di_NativeRefresh = 6015;
        di->di_Year = 1987;
    }
    return 1;
}

/* ---- the library's own ---- */
ULONG lib_open(struct VCBase *b)
{
    b->lib.lib_OpenCnt++;
    b->lib.lib_Flags &= (UBYTE)~LIBF_DELEXP;
    return (ULONG)b;
}

ULONG lib_expunge(struct VCBase *b)
{
    if (b->lib.lib_OpenCnt) {
        b->lib.lib_Flags |= LIBF_DELEXP;
        return 0;
    }
    APTR seg = b->seglist;
    Remove(&b->lib.lib_Node);
    if (b->expansion) CloseLibrary(b->expansion);
    FreeMem((UBYTE *)b - b->lib.lib_NegSize, b->lib.lib_NegSize + b->lib.lib_PosSize);
    return (ULONG)seg;
}

ULONG lib_close(struct VCBase *b)
{
    if (b->lib.lib_OpenCnt) b->lib.lib_OpenCnt--;
    if (!b->lib.lib_OpenCnt && (b->lib.lib_Flags & LIBF_DELEXP)) return lib_expunge(b);
    return 0;
}

ULONG lib_null(struct VCBase *b) { (void)b; TRACE("a function this driver does not offer", 0); return 0; }

ULONG lib_init(struct VCBase *b, APTR seglist)
{
    b->seglist = seglist;
    b->lib.lib_Node.ln_Type = NT_LIBRARY;
    b->lib.lib_Node.ln_Name = (char *)LIBNAME;
    b->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    b->lib.lib_Version = VERSION;
    b->lib.lib_Revision = REVISION;
    b->lib.lib_IdString = (APTR)IDSTRING;
    return (ULONG)b;
}

const char lib_name[] = LIBNAME;
const char lib_idstring[] = IDSTRING;
extern void stub_init(void), stub_open(void), stub_close(void), stub_expunge(void), stub_null(void),
            stub_fbopen(void), stub_fbclose(void), stub_fbgetmode(void), stub_fbshow(void),
            stub_fbsetpalette(void), stub_fbsetvblank(void), stub_fbwaitvblank(void), stub_fbsetcursor(void),
            stub_fbmovecursor(void), stub_fbflush(void), stub_fbgetdisplay(void), stub_fbsetpower(void),
            stub_fbfill(void), stub_fbcopy(void), stub_fbsync(void), stub_fbshowplanes(void), stub_fbblend(void),
            stub_fbblur(void), stub_fbres(void);
static const ULONG lib_functab[] = {
    (ULONG)stub_open, (ULONG)stub_close, (ULONG)stub_expunge, (ULONG)stub_null,
    (ULONG)stub_fbopen,         /*  -30 FBOpen */
    (ULONG)stub_fbclose,        /*  -36 FBClose */
    (ULONG)stub_fbgetmode,      /*  -42 FBGetMode */
    (ULONG)stub_fbshow,         /*  -48 FBShow */
    (ULONG)stub_fbsetpalette,   /*  -54 FBSetPalette */
    (ULONG)stub_fbsetvblank,    /*  -60 FBSetVBlank */
    (ULONG)stub_fbwaitvblank,   /*  -66 FBWaitVBlank */
    (ULONG)stub_fbsetcursor,    /*  -72 FBSetCursor */
    (ULONG)stub_fbmovecursor,   /*  -78 FBMoveCursor */
    (ULONG)stub_fbfill,         /*  -84 FBFill: the host draws */
    (ULONG)stub_fbcopy,         /*  -90 FBCopy: the host copies */
    (ULONG)stub_fbsync,         /*  -96 FBSync */
    (ULONG)stub_fbsetpower,     /* -102 FBSetPower */
    (ULONG)stub_fbflush,        /* -108 FBFlush */
    (ULONG)stub_fbshowplanes,   /* -114 FBShowPlanes: no FBCAP_PLANES */
    (ULONG)stub_fbgetdisplay,   /* -120 FBGetDisplay */
    (ULONG)stub_fbblend,        /* -126 FBBlend */
    (ULONG)stub_fbblur,         /* -132 FBBlur */
    (ULONG)stub_fbres, (ULONG)stub_fbres, (ULONG)stub_fbres,   /* -138..-150 reserved */
    (ULONG)-1
};
const ULONG lib_inittab[4] = { sizeof(struct VCBase), (ULONG)lib_functab, 0, (ULONG)stub_init };
