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
#define REVISION    0
#define IDSTRING    "videocoreiv.buffer 1.0 (02.12.2026) Alice68 HDMI card\r\n"

#define NT_LIBRARY  9

/* ---- framebuffer.h, as the interface describes it (version 3) ---- */
#define FB_INTERFACE_VERSION 3
#define FBCAP_SCALE      (1UL << 0)
#define FBCAP_INTSCALE   (1UL << 1)
#define FBCAP_CURSOR     (1UL << 2)
#define FBCAP_PASSTHRU   (1UL << 7)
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
struct VCBase {
    struct Library lib;
    UWORD   pad0;
    APTR    seglist;
    APTR    expansion;
    volatile UBYTE *board;
    void   *log;                    /* the host's log function, or 0 */
    ULONG   opened;
    struct FBDevice dev;
    struct FBMode modes[MAXMODES];
    struct ah_req req;              /* what the board is told, whole */
    WORD    hot_x, hot_y;
    WORD    ptr_x, ptr_y;           /* where the pointer's hot spot is */
    ULONG   surf_lo, surf_hi;       /* the card's memory */
    ULONG   mirror;                 /* hdmi.mirror: FBShow(NULL) gives HDMI to the chipset's picture */
    char    name[64];
};
ACHECK(AOFF(struct VCBase, seglist) == 36);

static void *mcpy(void *d, const void *s, ULONG n) { UBYTE *a = d; const UBYTE *b = s; while (n--) *a++ = *b++; return d; }
static void mzero(void *d, ULONG n) { UBYTE *a = d; while (n--) *a++ = 0; }
void *memcpy(void *d, const void *s, unsigned long n) { return mcpy(d, s, n); }
void *memset(void *d, int c, unsigned long n) { UBYTE *a = d; while (n--) *a++ = (UBYTE)c; return d; }

static inline void RawPutChar_(char c) { lvo(SYSBASE, -516, (ULONG)(UBYTE)c, 0, 0, 0); }
static void scpy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }

/* a line to the kernel's log ("[alice68" lines go to the splash and the serial log:
   arm/aga_glue.c) and to the host's */
static void say(struct VCBase *b, const char *s, ULONG v, int hex)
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
    (void)b;        /* not to the host's FBT_Log: called from here its code would run with this
                       library's registers (a4, its small-data base, among them) and crash it */
}

/* the first calls, for the log: how far a host gets */
static ULONG traced;
#define TRACE(b, what, v) do { if (traced < 48) { traced++; say((b), (what), (ULONG)(v), 1); } } while (0)

/* ---- the board ---- */
static volatile struct ah_hdr *hdr(struct VCBase *b) { return (volatile struct ah_hdr *)b->board; }

/* the request to the board: seq odd while the words change, even (and new) after */
static void send(struct VCBase *b)
{
    volatile ULONG *q = (volatile ULONG *)(b->board + AH_OFF_REQ);
    ULONG seq = q[0];
    if (seq & 1) seq++;
    q[0] = seq + 1;
    b->req.seq = seq + 2;
    const ULONG *r = (const ULONG *)&b->req;
    for (unsigned i = 1; i < sizeof b->req / 4; i++) q[i] = r[i];
    q[0] = seq + 2;
}

/* until the kernel has taken the last request (it looks once a chipset frame): 1 taken */
static int taken(struct VCBase *b)
{
    volatile struct ah_hdr *h = hdr(b);
    ULONG f0 = h->frames;
    for (ULONG i = 0; i < 4000000u; i++) {
        if (h->done_seq == b->req.seq) return 1;
        if (h->frames - f0 > 6) break;          /* six frames: it is not coming */
    }
    return 0;
}

static void cursor_pos(struct VCBase *b)
{
    b->req.cur_x = b->ptr_x - b->hot_x;
    b->req.cur_y = b->ptr_y - b->hot_y;
}

static const UWORD SIZES[][2] = {
    { 640, 480 }, { 640, 512 }, { 800, 600 }, { 1024, 768 }, { 1152, 864 }, { 1280, 720 }, { 1280, 800 },
    { 1280, 1024 }, { 1360, 768 }, { 1440, 900 }, { 1600, 900 }, { 1600, 1200 }, { 1680, 1050 },
    { 1920, 1080 }, { 1920, 1200 }, { 2560, 1440 }, { 2560, 1600 }, { 3840, 2160 }
};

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
    if (unit != 0) return 0;
    if (b->opened) { b->opened++; return (ULONG)&b->dev; }
    if (!b->expansion) b->expansion = OpenLibrary("expansion.library", 37);
    if (!b->expansion) return 0;
    struct ConfigDev *cd = FindConfigDev(b->expansion, 0, AH_MANUFACTURER, AH_PRODUCT);
    if (!cd) {
        say(b, "no HDMI card on the bus (Alice68's SE board with hdmi.card on, a Pi 3)", 0, -1);
        return 0;
    }
    b->board = (volatile UBYTE *)cd->cd_BoardAddr;
    volatile struct ah_hdr *h = hdr(b);
    if (h->magic != AH_MAGIC || h->version != AH_VERSION) {
        say(b, "HDMI card of another version: kernel and driver do not match", h->version, 0);
        return 0;
    }
    if (!h->vram_size || !h->native_w || !h->native_h) {
        say(b, "HDMI card without picture memory or display", h->vram_size, 0);
        return 0;
    }
    b->surf_lo = h->vram;
    b->surf_hi = h->vram + h->vram_size;
    struct FBDevice *d = &b->dev;
    mzero(d, sizeof *d);
    d->fd_Driver = &b->lib;
    d->fd_Version = FB_INTERFACE_VERSION;
    d->fd_Name = b->name;
    /* short: PrismRTG 0.3.1 formats "framebuffer <library> (<this>), interface ..." into a
       160-byte buffer on its stack, and a longer name overran it (the Line-F alert on the bench) */
    scpy(b->name, "VideoCore IV (Pi 3)", sizeof b->name);
    /* FBCAP_PASSTHRU only with hdmi.mirror: on the SE board the chipset's picture has a screen
       of its own, so by default HDMI keeps the card's screen when a chipset screen comes to the
       front (FBShow(NULL) below) - two screens, as a graphics card and a monitor of its own */
    b->mirror = (h->options & AH_OPT_MIRROR) != 0;
    d->fd_Caps = FBCAP_SCALE | FBCAP_INTSCALE;
    if (!(h->options & AH_OPT_NOCURSOR)) d->fd_Caps |= FBCAP_CURSOR;
    if (b->mirror) d->fd_Caps |= FBCAP_PASSTHRU;
    d->fd_Formats = h->formats;
    d->fd_Memory = (APTR)h->vram;
    d->fd_MemorySize = h->vram_size;
    d->fd_NativeWidth = (UWORD)h->native_w;
    d->fd_NativeHeight = (UWORD)h->native_h;
    d->fd_NativeRefresh = h->refresh ? (UWORD)h->refresh : 6000;
    d->fd_MaxWidth = (UWORD)(h->max_w > 4095 ? 4095 : h->max_w);
    d->fd_MaxHeight = (UWORD)(h->max_h > 4095 ? 4095 : h->max_h);
    d->fd_RowAlign = 16;
    d->fd_CursorSize = AH_CURSOR_MAX;
    d->fd_DisplayCount = 1;
    /* the modes: the display's own first, then the usual sizes that fit, scaled to it */
    UWORD n = 0;
    b->modes[n].fm_Width = d->fd_NativeWidth;
    b->modes[n].fm_Height = d->fd_NativeHeight;
    b->modes[n].fm_Refresh = d->fd_NativeRefresh;
    b->modes[n].fm_Flags = FBMF_NATIVE;
    n++;
    for (unsigned i = 0; i < sizeof SIZES / sizeof SIZES[0] && n < MAXMODES; i++) {
        if (SIZES[i][0] > d->fd_NativeWidth || SIZES[i][1] > d->fd_NativeHeight) continue;
        if (SIZES[i][0] == d->fd_NativeWidth && SIZES[i][1] == d->fd_NativeHeight) continue;
        b->modes[n].fm_Width = SIZES[i][0];
        b->modes[n].fm_Height = SIZES[i][1];
        b->modes[n].fm_Refresh = d->fd_NativeRefresh;
        b->modes[n].fm_Flags = FBMF_SCALED;
        n++;
    }
    d->fd_ModeCount = n;
    mzero(&b->req, sizeof b->req);
    b->hot_x = b->hot_y = b->ptr_x = b->ptr_y = 0;
    b->opened = 1;
    say(b, "HDMI card found at", (ULONG)cd->cd_BoardAddr, 1);
    say(b, "picture memory", h->vram, 1);
    say(b, "display width", h->native_w, 0);
    say(b, "display height", h->native_h, 0);
    return (ULONG)d;
}

ULONG fb_close(struct VCBase *b, struct FBDevice *d)
{
    TRACE(b, "FBclose", d);
    if (d != &b->dev || !b->opened) return 0;
    if (--b->opened) return 0;
    b->req.on = 0;
    b->req.cur_on = 0;
    send(b);
    (void)taken(b);                 /* not scanning the card's memory any more before it is freed */
    return 0;
}

ULONG fb_getmode(struct VCBase *b, struct FBDevice *d, ULONG index, ULONG d1, struct FBMode *m)
{
    TRACE(b, "FBgetmode", index);
    (void)d1;
    if (d != &b->dev || index >= b->dev.fd_ModeCount || !m) return 0;
    *m = b->modes[index];
    return 1;
}

static int bpp_of(ULONG f) { return f == AH_FMT_R5G6B5PC ? 2 : 4; }

ULONG fb_show(struct VCBase *b, struct FBDevice *d, ULONG d0, ULONG d1, struct FBSurface *s)
{
    TRACE(b, "FBshow", s);
    (void)d0; (void)d1;
    if (d != &b->dev || !b->opened) return 0;
    if (!s) {
        if (!b->mirror) return 1;           /* two screens: HDMI keeps the card's, the SE has the chipset's */
        b->req.on = 0;                      /* the chipset's picture (FBCAP_PASSTHRU) */
        send(b);
        (void)taken(b);
        return 1;
    }
    if (s->fs_Format >= 32 || !(b->dev.fd_Formats & AH_FMT_MASK(s->fs_Format))) {
        say(b, "FBShow: format not shown by the card", s->fs_Format, 0);
        return 0;
    }
    ULONG bpp = (ULONG)bpp_of(s->fs_Format);
    ULONG ox = s->fs_OffsetX > 0 ? (ULONG)s->fs_OffsetX : 0;
    ULONG oy = s->fs_OffsetY > 0 ? (ULONG)s->fs_OffsetY : 0;
    ULONG w = s->fs_Width, h = s->fs_Height;
    if (ox || oy) {                         /* panning: the part of a larger surface the display holds */
        w = w > ox ? w - ox : 0;
        h = h > oy ? h - oy : 0;
        if (w > b->dev.fd_NativeWidth) w = b->dev.fd_NativeWidth;
        if (h > b->dev.fd_NativeHeight) h = b->dev.fd_NativeHeight;
    }
    ULONG addr = (ULONG)s->fs_Memory + oy * s->fs_BytesPerRow + ox * bpp;
    ULONG end = addr + s->fs_BytesPerRow * (h ? h - 1 : 0) + w * bpp;
    if (addr < b->surf_lo || end > b->surf_hi) {
        say(b, "FBShow: surface not in the card's memory", (ULONG)s->fs_Memory, 1);
        return 0;
    }
    b->req.on = 1;
    b->req.addr = addr;
    b->req.pitch = s->fs_BytesPerRow;
    b->req.width = w;
    b->req.height = h;
    b->req.format = s->fs_Format;
    b->req.flags = s->fs_Flags & 7;
    TRACE(b, "FBShow width", w);
    TRACE(b, "FBShow height", h);
    TRACE(b, "FBShow format", s->fs_Format);
    TRACE(b, "FBShow address", addr);
    send(b);
    if (!taken(b)) return 1;                /* the kernel looks once a frame: it will */
    ULONG st = hdr(b)->state;
    if (st == AH_ST_REFUSED) {
        say(b, "FBShow: the kernel refused the surface, reason", hdr(b)->why, 0);
        return 0;
    }
    if (st == AH_ST_NOHVS) {
        say(b, "FBShow: the kernel has no VideoCore IV display list (not a Pi 3?)", 0, -1);
        return 0;
    }
    return 1;
}

ULONG fb_setpalette(struct VCBase *b) { TRACE(b, "FBSetPalette", 0); return 0; }      /* no FBFMT_CLUT */
ULONG fb_setvblank(struct VCBase *b) { TRACE(b, "FBSetVBlank", 0); return 0; }       /* no FBCAP_VBLANK */

ULONG fb_waitvblank(struct VCBase *b, struct FBDevice *d)
{
    TRACE(b, "FBwaitvblank", 0);
    if (d != &b->dev || !b->opened) return 0;
    volatile struct ah_hdr *h = hdr(b);
    ULONG f0 = h->frames;
    for (ULONG i = 0; i < 2000000u && h->frames == f0; i++) {
    }
    return 0;
}

ULONG fb_setcursor(struct VCBase *b, struct FBDevice *d, ULONG d0, ULONG d1, struct FBCursor *c)
{
    TRACE(b, "FBsetcursor", c);
    (void)d0; (void)d1;
    if (d != &b->dev || !b->opened) return 0;
    if (!c || !c->fc_Pixels || !c->fc_Width || !c->fc_Height) {
        b->req.cur_on = 0;
        send(b);
        return 1;
    }
    if (!(b->dev.fd_Caps & FBCAP_CURSOR)) return 0;
    if (c->fc_Width > AH_CURSOR_MAX || c->fc_Height > AH_CURSOR_MAX) return 0;   /* the host draws it */
    volatile ULONG *img = (volatile ULONG *)(b->board + AH_OFF_CURSOR);
    const ULONG *px = c->fc_Pixels;
    for (UWORD y = 0; y < c->fc_Height; y++) {
        for (UWORD x = 0; x < c->fc_Width; x++) img[y * (AH_CURSOR_PITCH / 4) + x] = px[y * c->fc_Width + x];
    }
    b->hot_x = c->fc_HotX;
    b->hot_y = c->fc_HotY;
    b->req.cur_w = c->fc_Width;
    b->req.cur_h = c->fc_Height;
    b->req.cur_gen++;
    b->req.cur_on = 1;
    cursor_pos(b);
    send(b);
    return 1;
}

ULONG fb_movecursor(struct VCBase *b, struct FBDevice *d, ULONG x, ULONG y)
{
    if (d != &b->dev || !b->opened) return 0;
    b->ptr_x = (WORD)x;
    b->ptr_y = (WORD)y;
    LONG ox = b->req.cur_x, oy = b->req.cur_y;
    cursor_pos(b);
    if (b->req.cur_x != ox || b->req.cur_y != oy) send(b);
    return 0;
}

ULONG fb_flush(struct VCBase *b) { (void)b; return 0; }   /* the memory is write-through: the HVS sees it */
ULONG fb_setpower(struct VCBase *b) { TRACE(b, "FBSetPower", 0); return 0; }

ULONG fb_getdisplay(struct VCBase *b, struct FBDevice *d, ULONG unit, ULONG d1, struct FBDisplayInfo *di)
{
    TRACE(b, "FBgetdisplay", unit);
    (void)d1;
    if (d != &b->dev || !b->opened || unit != 0 || !di) return 0;
    mzero(di, sizeof *di);
    di->di_Unit = 0;
    di->di_Flags = FBDF_CONNECTED | FBDF_INUSE;
    scpy(di->di_Connector, "HDMI-0", sizeof di->di_Connector);
    di->di_NativeWidth = b->dev.fd_NativeWidth;
    di->di_NativeHeight = b->dev.fd_NativeHeight;
    di->di_NativeRefresh = b->dev.fd_NativeRefresh;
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

ULONG lib_null(struct VCBase *b) { TRACE(b, "a function this driver does not offer", 0); return 0; }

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
            stub_fbmovecursor(void), stub_fbflush(void), stub_fbgetdisplay(void), stub_fbsetpower(void);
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
    (ULONG)stub_null,           /*  -84 FBFill: the host draws */
    (ULONG)stub_null,           /*  -90 FBCopy: the host copies */
    (ULONG)stub_null,           /*  -96 FBSync */
    (ULONG)stub_fbsetpower,     /* -102 FBSetPower */
    (ULONG)stub_fbflush,        /* -108 FBFlush */
    (ULONG)stub_null,           /* -114 FBShowPlanes: no FBCAP_PLANES */
    (ULONG)stub_fbgetdisplay,   /* -120 FBGetDisplay */
    (ULONG)stub_null,           /* -126 FBBlend */
    (ULONG)stub_null,           /* -132 FBBlur */
    (ULONG)stub_null, (ULONG)stub_null, (ULONG)stub_null,   /* -138..-150 reserved */
    (ULONG)-1
};
const ULONG lib_inittab[4] = { sizeof(struct VCBase), (ULONG)lib_functab, 0, (ULONG)stub_init };
