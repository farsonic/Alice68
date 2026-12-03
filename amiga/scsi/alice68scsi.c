/* SPDX-License-Identifier: GPL-2.0-only
 * alice68scsi.device - the Macintosh SE's own SCSI bus for AmigaOS, on Alice68's
 * SE board: units 0-6 are the SCSI IDs of the disks on the SE's bus.
 *
 * The SE's NCR 5380 is on the SE's bus, which only the kernel's core 2 drives. The
 * kernel offers a 64 KB Zorro II board (alice_scsi.h, se_scsicard.c) that carries
 * one SCSI command at a time; this device puts each AmigaOS request on it, in a
 * process of its own, and waits for the answer with short timer waits.
 *
 * Stage 1 is read-only (the owner's decision, 3 December 2026): the kernel runs
 * only commands that cannot change a disk. CMD_WRITE, TD_WRITE64 and TD_FORMAT
 * answer TDERR_WriteProt here, TD_PROTSTATUS says write-protected, and an
 * HD_SCSICMD that would write comes back refused (HFERR_BadStatus).
 *
 * Commands: CMD_READ, TD_READ64, NSCMD_TD_READ64, TD_GETGEOMETRY, HD_SCSICMD,
 * TD_PROTSTATUS, TD_CHANGESTATE, TD_CHANGENUM, TD_MOTOR, CMD_UPDATE, CMD_CLEAR,
 * NSCMD_DEVICEQUERY. docs/SE-BRINGUP.md, step 23. */
#include "../wifi/wifios.h"
#include "../../third_party/Emu68/src/alice/alice_scsi.h"

#define DEVNAME     "alice68scsi.device"
#define VERSION     1
#define REVISION    0
#define IDSTRING    "alice68scsi 1.0 (03.12.2026)\r\n"

#define NUNITS      7
#define SIGF_SINGLE (1u << 4)

/* trackdisk.device and scsidisk.h */
#define CMD_READ        2
#define CMD_WRITE       3
#define CMD_UPDATE      4
#define CMD_CLEAR       5
#define TD_MOTOR        9
#define TD_SEEK         10
#define TD_FORMAT       11
#define TD_REMOVE       12
#define TD_CHANGENUM    13
#define TD_CHANGESTATE  14
#define TD_PROTSTATUS   15
#define TD_GETDRIVETYPE 18
#define TD_GETGEOMETRY  22
#define TD_READ64       24
#define TD_WRITE64      25
#define TD_SEEK64       26
#define TD_FORMAT64     27
#define HD_SCSICMD      28
#define NSCMD_TD_READ64   0xC000
#define NSCMD_TD_WRITE64  0xC001
#define NSCMD_TD_SEEK64   0xC002
#define NSCMD_TD_FORMAT64 0xC003
#define NSDEVTYPE_TRACKDISK 5
#define IOERR_BADLENGTH (-4)
#define TDERR_NotSpecified 20
#define TDERR_WriteProt    28
#define TDERR_SeekError    30
#define TDERR_BadUnitNum   32
#define HFERR_DMA          41
#define HFERR_Phase        42
#define HFERR_SelTimeout   44
#define HFERR_BadStatus    45
#define HFERR_NoBoard      50
#define SCSIF_READ         1
#define SCSIF_AUTOSENSE    2
#define DG_DIRECT_ACCESS   0
#define DG_CDROM           5
#define DGF_REMOVABLE      1
#define DRIVE3_5           1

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
struct DriveGeometry {
    ULONG dg_SectorSize, dg_TotalSectors, dg_Cylinders, dg_CylSectors, dg_Heads, dg_TrackSectors, dg_BufMemType;
    UBYTE dg_DeviceType, dg_Flags;
    UWORD dg_Reserved;
};
ACHECK(sizeof(struct DriveGeometry) == 32);
ACHECK(sizeof(struct as_hdr) == 64 && sizeof(struct as_req) == 72);

struct SBase;
struct SUnit {
    struct Unit unit;               /* io_Unit points here */
    struct SBase *sb;
    UWORD   id;                     /* the SCSI ID */
    ULONG   block;                  /* bytes a block, from READ CAPACITY (0: not asked yet) */
    ULONG   blocks;
    UBYTE   type, removable;        /* INQUIRY's peripheral type, RMB */
};

struct SBase {
    struct Library lib;
    UWORD   pad0;
    APTR    seglist;
    struct MsgPort port;            /* every unit's requests, for the process */
    volatile UBYTE *b;              /* the board */
    struct Task *task, *waiter;
    volatile UBYTE running, pad1, pad2, pad3;
    ULONG   sem[12];                /* SignalSemaphore: one opener starts the process */
    struct timerequest *tr;         /* the process's: short waits for the kernel */
    ULONG   stuck;                  /* the kernel has not answered req_seq yet: nothing more posted */
    ULONG   seq;
    struct SUnit u[NUNITS];
};

static struct SBase *g_sb;
void *memcpy(void *d, const void *s, unsigned long n) { UBYTE *a = d; const UBYTE *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned long n) { UBYTE *a = d; while (n--) *a++ = (UBYTE)c; return d; }
static inline volatile struct as_hdr *H(struct SBase *s) { return (volatile struct as_hdr *)s->b; }
static inline volatile struct as_req *R(struct SBase *s) { return (volatile struct as_req *)(s->b + AS_OFF_REQ); }

static void pstr(const char *s) { while (*s) RawPutChar(*s++); }
static void pdec(ULONG v) { char t[12]; int k = 0; do t[k++] = (char)('0' + v % 10); while ((v /= 10) && k < 11); while (k) RawPutChar(t[--k]); }

/* ---- the kernel: one command on the SE's bus ---------------------------------------------- */
static void shortWait(struct SBase *s, ULONG us)
{
    if (!s->tr) return;
    s->tr->io.io_Command = TR_ADDREQUEST;
    s->tr->tv_secs = 0;
    s->tr->tv_micro = us;
    DoIO(s->tr);
}

/* Runs cdb at the unit's ID. Returns AS_OK or AS_E_*; *status the SCSI status byte, *actual the
   bytes moved (at most len, which must be <= xfer_max). Waits up to the command's own timeout and
   five seconds more for the kernel; a kernel that has not answered then is "stuck" until it does. */
static ULONG kcall(struct SBase *s, struct SUnit *u, const UBYTE *cdb, ULONG cdblen, ULONG dir, void *buf, ULONG len,
                   ULONG timeout_ms, ULONG *actual, UBYTE *status)
{
    volatile struct as_hdr *h = H(s);
    volatile struct as_req *r = R(s);
    *actual = 0;
    *status = 0xff;
    if (s->stuck) {
        if (h->done_seq != s->seq) return AS_E_TIMEOUT;
        s->stuck = 0;
    }
    if (len > h->xfer_max || len > AS_DATA_MAX || cdblen > 16) return AS_E_PARAM;
    r->target = u->id;
    r->lun = 0;
    r->cdb_len = cdblen;
    for (ULONG i = 0; i < 16; i++) r->cdb[i] = i < cdblen ? cdb[i] : 0;
    r->dir = dir;
    r->len = len;
    r->timeout_ms = timeout_ms;
    r->result = 0xffffffffu;
    if (dir == AS_DIR_OUT) for (ULONG i = 0; i < len; i++) s->b[AS_OFF_DATA + i] = ((UBYTE *)buf)[i];
    s->seq = h->req_seq + 1;
    __asm__ volatile("nop" ::: "memory");
    h->req_seq = s->seq;
    /* most commands are over in a few milliseconds: look often first, then every 2 ms */
    ULONG waited = 0, limit = (timeout_ms + 5000) * 1000;
    for (int spin = 0; h->done_seq != s->seq; spin++) {
        if (spin < 200) continue;
        shortWait(s, 2000);
        waited += 2000;
        if (waited > limit) { s->stuck = 1; return AS_E_TIMEOUT; }
    }
    __asm__ volatile("nop" ::: "memory");
    ULONG res = r->result;
    *status = (UBYTE)r->status;
    *actual = r->actual > len ? len : r->actual;
    if (dir == AS_DIR_IN) {
        const volatile UBYTE *d = s->b + AS_OFF_DATA;
        UBYTE *o = buf;
        for (ULONG i = 0; i < *actual; i++) o[i] = d[i];
    }
    return res;
}

/* a command with its sense: a check condition is answered with REQUEST SENSE; a unit attention (a
   reset, a changed disk) or a not-ready disk coming up is tried again, up to three times */
static ULONG kcmd(struct SBase *s, struct SUnit *u, const UBYTE *cdb, ULONG cdblen, ULONG dir, void *buf, ULONG len,
                  ULONG *actual, UBYTE *status, UBYTE *sense)
{
    ULONG res = AS_OK;
    for (int tries = 0; tries < 3; tries++) {
        res = kcall(s, u, cdb, cdblen, dir, buf, len, 10000, actual, status);
        if (res != AS_OK || *status != 2) return res;
        static const UBYTE rs[6] = { 0x03, 0, 0, 0, 18, 0 };
        UBYTE sd[18];
        ULONG sa;
        UBYTE st;
        memset(sd, 0, sizeof sd);
        if (kcall(s, u, rs, 6, AS_DIR_IN, sd, 18, 2000, &sa, &st) != AS_OK || st != 0) return res;
        if (sense) memcpy(sense, sd, 18);
        UBYTE key = sd[2] & 15;
        if (key != 6 && key != 2) return res;   /* only unit attention and not ready are tried again */
        if (key == 2) shortWait(s, 500000);
    }
    return res;
}

static int tdError(ULONG res, UBYTE status)
{
    if (res == AS_OK) return status == 0 ? 0 : TDERR_NotSpecified;
    if (res == AS_E_NOTARGET) return TDERR_BadUnitNum;
    if (res == AS_E_REFUSED) return TDERR_WriteProt;
    if (res == AS_E_PARAM) return IOERR_BADLENGTH;
    return TDERR_NotSpecified;
}

static int capacity(struct SBase *s, struct SUnit *u)
{
    static const UBYTE inq[6] = { 0x12, 0, 0, 0, 36, 0 };
    static const UBYTE cap[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    UBYTE d[36];
    ULONG a;
    UBYTE st;
    memset(d, 0, sizeof d);
    ULONG res = kcmd(s, u, inq, 6, AS_DIR_IN, d, 36, &a, &st, 0);
    if (res != AS_OK || st != 0) return tdError(res, st);
    u->type = d[0] & 31;
    u->removable = (d[1] & 0x80) != 0;
    res = kcmd(s, u, cap, 10, AS_DIR_IN, d, 8, &a, &st, 0);
    if (res != AS_OK || st != 0 || a < 8) return tdError(res, st ? st : 1);
    u->blocks = ((ULONG)d[0] << 24 | (ULONG)d[1] << 16 | (ULONG)d[2] << 8 | d[3]) + 1;
    u->block = (ULONG)d[4] << 24 | (ULONG)d[5] << 16 | (ULONG)d[6] << 8 | d[7];
    if (u->block == 0 || u->block > 4096 || (u->block & (u->block - 1))) u->block = 512;
    return 0;
}

/* a read of whole blocks at a 64-bit byte offset, in pieces of at most xfer_max */
static int doRead(struct SBase *s, struct SUnit *u, struct IOStdReq *io, ULONG off_hi)
{
    io->io_Actual = 0;
    if (!u->block) {
        int e = capacity(s, u);
        if (e) return e;
    }
    ULONG bs = u->block, shift = 0;
    while ((1u << shift) < bs) shift++;
    ULONG off = io->io_Offset, len = io->io_Length;
    if ((off & (bs - 1)) || (len & (bs - 1))) return IOERR_BADLENGTH;
    if (off_hi >> shift) return TDERR_SeekError;
    ULONG lba = (off >> shift) | (shift ? off_hi << (32 - shift) : 0);
    ULONG n = len >> shift;
    if (lba > u->blocks || n > u->blocks - lba) return TDERR_SeekError;
    ULONG per = H(s)->xfer_max >> shift;
    if (!per) return IOERR_BADLENGTH;
    UBYTE *p = io->io_Data;
    while (n) {
        ULONG k = n < per ? n : per;
        UBYTE cdb[10] = { 0x28, 0, (UBYTE)(lba >> 24), (UBYTE)(lba >> 16), (UBYTE)(lba >> 8), (UBYTE)lba,
                          0, (UBYTE)(k >> 8), (UBYTE)k, 0 };
        ULONG a;
        UBYTE st;
        ULONG res = kcmd(s, u, cdb, 10, AS_DIR_IN, p, k << shift, &a, &st, 0);
        if (res != AS_OK || st != 0) return tdError(res, st);
        if (a != k << shift) return TDERR_NotSpecified;
        io->io_Actual += a;
        p += a;
        lba += k;
        n -= k;
    }
    return 0;
}

static int doScsi(struct SBase *s, struct SUnit *u, struct IOStdReq *io)
{
    struct SCSICmd *c = io->io_Data;
    if (!c || io->io_Length < sizeof *c || !c->scsi_Command) return IOERR_BADLENGTH;
    c->scsi_Actual = 0;
    c->scsi_CmdActual = 0;
    c->scsi_SenseActual = 0;
    c->scsi_Status = 0;
    ULONG dir = !c->scsi_Length ? AS_DIR_NONE : (c->scsi_Flags & SCSIF_READ) ? AS_DIR_IN : AS_DIR_OUT;
    ULONG a;
    UBYTE st;
    ULONG res = kcall(s, u, c->scsi_Command, c->scsi_CmdLength, dir, c->scsi_Data, c->scsi_Length, 10000, &a, &st);
    if (res == AS_E_PARAM) return IOERR_BADLENGTH;
    if (res == AS_E_NOTARGET) return HFERR_SelTimeout;
    if (res == AS_E_REFUSED) { c->scsi_Status = 2; return HFERR_BadStatus; }   /* read-only: refused, never sent */
    if (res == AS_E_BUS || res == AS_E_BUSY) return HFERR_NoBoard;
    if (res != AS_OK) return HFERR_Phase;
    c->scsi_Actual = a;
    c->scsi_CmdActual = c->scsi_CmdLength;
    c->scsi_Status = st;
    io->io_Actual = sizeof *c;
    if (st == 2 && (c->scsi_Flags & SCSIF_AUTOSENSE) && c->scsi_SenseData && c->scsi_SenseLength) {
        UBYTE rs[6] = { 0x03, 0, 0, 0, (UBYTE)(c->scsi_SenseLength > 252 ? 252 : c->scsi_SenseLength), 0 };
        ULONG sa;
        UBYTE sst;
        if (kcall(s, u, rs, 6, AS_DIR_IN, c->scsi_SenseData, rs[4], 2000, &sa, &sst) == AS_OK && sst == 0)
            c->scsi_SenseActual = (UWORD)sa;
    }
    return st ? HFERR_BadStatus : 0;
}

static int doGeometry(struct SBase *s, struct SUnit *u, struct IOStdReq *io)
{
    struct DriveGeometry *g = io->io_Data;
    if (!g || io->io_Length < sizeof *g) return IOERR_BADLENGTH;
    u->block = 0;                   /* asked again: a removable disk may have changed */
    int e = capacity(s, u);
    if (e) return e;
    memset(g, 0, sizeof *g);
    g->dg_SectorSize = u->block;
    g->dg_TotalSectors = u->blocks;
    g->dg_Heads = 1;
    g->dg_TrackSectors = 32;
    g->dg_CylSectors = 32;
    g->dg_Cylinders = u->blocks / 32;
    g->dg_BufMemType = MEMF_PUBLIC;
    g->dg_DeviceType = u->type == 5 ? DG_CDROM : DG_DIRECT_ACCESS;
    g->dg_Flags = u->removable ? DGF_REMOVABLE : 0;
    io->io_Actual = sizeof *g;
    return 0;
}

static void scsi_proc(void)
{
    struct SBase *s = g_sb;
    s->task = FindTask(0);
    LONG sb_port = AllocSignal(-1);
    struct MsgPort *tp = CreateMsgPort();
    struct timerequest *tr = tp ? CreateIORequest(tp, sizeof *tr) : 0;
    if (tr && OpenDevice("timer.device", 0, tr, 0)) {          /* UNIT_MICROHZ */
        DeleteIORequest(tr);
        tr = 0;
    }
    s->tr = tr;
    Forbid();
    s->port.mp_SigBit = (UBYTE)sb_port;
    s->port.mp_SigTask = s->task;
    s->port.mp_Flags = PA_SIGNAL;
    s->running = 1;
    Signal(s->waiter, SIGF_SINGLE);
    s->waiter = 0;
    Permit();
    for (;;) {
        Wait(1u << sb_port);
        struct IOStdReq *io;
        while ((io = GetMsg(&s->port))) {
            struct SUnit *u = (struct SUnit *)io->io.io_Unit;
            int e;
            switch (io->io.io_Command) {
            case CMD_READ:          e = doRead(s, u, io, 0); break;
            case TD_READ64:
            case NSCMD_TD_READ64:   e = doRead(s, u, io, io->io_Actual); break;
            case TD_GETGEOMETRY:    e = doGeometry(s, u, io); break;
            case HD_SCSICMD:        e = doScsi(s, u, io); break;
            default:                e = IOERR_NOCMD; break;
            }
            io->io.io_Error = (BYTE)e;
            ReplyMsg(io);
        }
    }
}

/* ---- the device ------------------------------------------------------------------------- */
static void find_board(struct SBase *s)
{
    if (s->b) return;
    APTR eb = OpenLibrary("expansion.library", 36);
    if (!eb) return;
    struct ConfigDev *cd = FindConfigDev(eb, 0, AS_MANUFACTURER, AS_PRODUCT);
    CloseLibrary(eb);
    if (!cd) return;
    volatile struct as_hdr *h = cd->cd_BoardAddr;
    if (h->magic != AS_MAGIC || h->version != AS_VERSION) return;
    s->b = (volatile UBYTE *)h;
}

ULONG dev_init(struct SBase *s, APTR seglist)
{
    s->seglist = seglist;
    s->lib.lib_Node.ln_Type = NT_DEVICE;
    s->lib.lib_Node.ln_Name = (char *)DEVNAME;
    s->lib.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    s->lib.lib_Version = VERSION;
    s->lib.lib_Revision = REVISION;
    s->lib.lib_IdString = (APTR)IDSTRING;
    s->port.mp_Node.ln_Type = NT_MSGPORT;
    s->port.mp_Flags = PA_IGNORE;
    NewList(&s->port.mp_MsgList);
    for (int i = 0; i < NUNITS; i++) {
        s->u[i].sb = s;
        s->u[i].id = (UWORD)i;
        s->u[i].unit.unit_MsgPort.mp_Node.ln_Type = NT_MSGPORT;
        s->u[i].unit.unit_MsgPort.mp_Flags = PA_IGNORE;
        NewList(&s->u[i].unit.unit_MsgPort.mp_MsgList);
    }
    InitSemaphore(s->sem);
    g_sb = s;
    return (ULONG)s;
}

static int refuse(struct IOStdReq *io, ULONG unit, const char *why)
{
    pstr("[alice68scsi] unit "); pdec(unit); pstr(": "); pstr(why); pstr(": open refused\n");
    io->io.io_Error = IOERR_OPENFAIL;
    io->io.io_Unit = 0;
    return -1;
}

LONG dev_open(struct SBase *s, struct IOStdReq *io, ULONG unit, ULONG flags)
{
    (void)flags;
    io->io.io_Error = IOERR_OPENFAIL;
    io->io.io_Unit = 0;
    find_board(s);
    if (!s->b) return refuse(io, unit, "no Alice68 SCSI card (not an Alice68 kernel on the SE board)");
    if (unit >= NUNITS || unit == H(s)->our_id) return refuse(io, unit, "no such unit (0-6: the SCSI ID)");
    s->lib.lib_OpenCnt++;
    ObtainSemaphore(s->sem);
    if (!s->running) {
        APTR dos = OpenLibrary("dos.library", 37);
        if (dos) {
            static const char pname[] = "alice68scsi";
            struct TagItem t[] = { { NP_Entry, (ULONG)scsi_proc }, { NP_Name, (ULONG)pname },
                                   { NP_StackSize, 4096 }, { NP_Priority, 5 },
                                   { NP_CurrentDir, 0 }, { NP_HomeDir, 0 }, { NP_CopyVars, 0 }, { TAG_DONE, 0 } };
            s->waiter = FindTask(0);
            SetSignal(0, SIGF_SINGLE);
            if (CreateNewProc(dos, t)) while (!s->running) Wait(SIGF_SINGLE);
            CloseLibrary(dos);
        }
    }
    ReleaseSemaphore(s->sem);
    if (!s->running) { s->lib.lib_OpenCnt--; return refuse(io, unit, "the driver's process could not start"); }
    struct SUnit *u = &s->u[unit];
    io->io.io_Unit = &u->unit;
    io->io.io_Error = 0;
    u->unit.unit_OpenCnt++;
    s->lib.lib_Flags &= (UBYTE)~LIBF_DELEXP;
    return 0;
}

ULONG dev_close(struct SBase *s, struct IOStdReq *io)
{
    struct SUnit *u = (struct SUnit *)io->io.io_Unit;
    io->io.io_Unit = (struct Unit *)-1;
    io->io.io_Device = (APTR)-1;
    int ours = 0;
    for (int i = 0; i < NUNITS; i++) if (u == &s->u[i]) ours = 1;
    if (!ours) return 0;
    if (u->unit.unit_OpenCnt) u->unit.unit_OpenCnt--;
    if (s->lib.lib_OpenCnt) s->lib.lib_OpenCnt--;
    return 0;                       /* the process stays */
}

ULONG dev_expunge(struct SBase *s) { s->lib.lib_Flags |= LIBF_DELEXP; return 0; }

void dev_irq(struct SBase *s) { (void)s; }

void dev_beginio(struct SBase *s, struct IOStdReq *io)
{
    io->io.io_Message.mn_Node.ln_Type = NT_MESSAGE;
    io->io.io_Error = 0;
    UWORD c = io->io.io_Command;
    switch (c) {
    case CMD_READ: case TD_READ64: case NSCMD_TD_READ64: case TD_GETGEOMETRY: case HD_SCSICMD:
        io->io.io_Flags &= (UBYTE)~IOF_QUICK;
        PutMsg(&s->port, io);
        return;
    case CMD_WRITE: case TD_WRITE64: case NSCMD_TD_WRITE64: case TD_FORMAT: case TD_FORMAT64: case NSCMD_TD_FORMAT64:
        io->io_Actual = 0;
        io->io.io_Error = TDERR_WriteProt;      /* read-only (stage 1) */
        break;
    case TD_PROTSTATUS:
        io->io_Actual = 1;
        break;
    case TD_CHANGESTATE:
    case TD_CHANGENUM:
    case TD_MOTOR:
        io->io_Actual = 0;
        break;
    case TD_GETDRIVETYPE:
        io->io_Actual = DRIVE3_5;
        break;
    case CMD_UPDATE: case CMD_CLEAR: case TD_SEEK: case TD_SEEK64: case NSCMD_TD_SEEK64: case TD_REMOVE:
        break;
    case NSCMD_DEVICEQUERY: {
        static const UWORD cmds[] = {
            CMD_READ, CMD_WRITE, CMD_UPDATE, CMD_CLEAR, TD_MOTOR, TD_SEEK, TD_FORMAT, TD_REMOVE, TD_CHANGENUM,
            TD_CHANGESTATE, TD_PROTSTATUS, TD_GETDRIVETYPE, TD_GETGEOMETRY, TD_READ64, TD_WRITE64, TD_SEEK64,
            TD_FORMAT64, HD_SCSICMD, NSCMD_DEVICEQUERY, NSCMD_TD_READ64, NSCMD_TD_WRITE64, NSCMD_TD_SEEK64,
            NSCMD_TD_FORMAT64, 0 };
        struct NSDeviceQueryResult *q = io->io_Data;
        if (!q || io->io_Length < sizeof *q) { io->io.io_Error = IOERR_BADLENGTH; break; }
        q->DevQueryFormat = 0;
        q->SizeAvailable = sizeof *q;
        q->DeviceType = NSDEVTYPE_TRACKDISK;
        q->DeviceSubType = 0;
        q->SupportedCommands = cmds;
        io->io_Actual = sizeof *q;
        break;
    }
    default:
        io->io.io_Error = IOERR_NOCMD;
        break;
    }
    if (!(io->io.io_Flags & IOF_QUICK)) ReplyMsg(io);
}

ULONG dev_abortio(struct SBase *s, struct IOStdReq *io)
{
    Forbid();
    for (struct Node *x = s->port.mp_MsgList.lh_Head; x->ln_Succ; x = x->ln_Succ)
        if (x == (struct Node *)io) {
            Remove(x);
            io->io.io_Error = IOERR_ABORTED;
            ReplyMsg(io);
            break;
        }
    Permit();                       /* a request the process has taken finishes on its own */
    return 0;
}

const char dev_name[] = DEVNAME;
const char dev_idstring[] = IDSTRING;
extern void stub_init(void), stub_open(void), stub_close(void), stub_expunge(void),
            stub_null(void), stub_beginio(void), stub_abortio(void);
const ULONG dev_functab[] = {
    (ULONG)stub_open, (ULONG)stub_close, (ULONG)stub_expunge, (ULONG)stub_null,
    (ULONG)stub_beginio, (ULONG)stub_abortio, (ULONG)-1
};
const ULONG dev_inittab[4] = { sizeof(struct SBase), (ULONG)dev_functab, 0, (ULONG)stub_init };
