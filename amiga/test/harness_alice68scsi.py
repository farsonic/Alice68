#!/usr/bin/env python3
"""alice68scsi.device on a 68k emulator (machine68k / Musashi), with a fake exec,
expansion.library, dos.library and SCSI card (alice_scsi.h): no card, refused; a unit that is
no SCSI ID or the SE's own (7), refused, nothing kept; unit 0 accepted (it starts the process,
which this fake refuses); the commands answered at once: writes and formats refused as
write-protected (read-only, stage 1), TD_PROTSTATUS 1, NSCMD_DEVICEQUERY a trackdisk-like
device with HD_SCSICMD, an unknown command IOERR_NOCMD. The SCSI commands themselves run in
the process against the kernel: tools/se-test/scsi_test.c tests that side.

    harness_alice68scsi.py amiga/out/alice68scsi.device
SPDX-License-Identifier: GPL-2.0-only"""
import os, struct, subprocess, sys, tempfile
import machine68k as M

R = M.Register
mach = M.Machine(M.CPUType.M68020, 4096)
cpu, mem, traps = mach.cpu, mach.mem, mach.traps
SYSBASE, EXPBASE, DOSBASE = 0x8000, 0xA000, 0xC000
LOAD, DEVBASE, BOARD, CONFIGDEV, IOS, HEAP = 0x20000, 0x40000, 0x60000, 0x7F000, 0x80000, 0x100000
STACK = 0x200000
AMIGA = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def die(m): print('FAIL:', m); sys.exit(1)

# ---- the fake system ----
done = {'f': False}; exc = {'hit': None}
def t_exit(op, pc): done['f'] = True; cpu.end()
EXIT = 0x1000; mem.w16(EXIT, 0xA000 | traps.setup(t_exit))
def t_exc(op, pc):
    sp = cpu.r_reg(R.A7); exc['hit'] = ((mem.r16(sp + 6) & 0xfff) // 4, mem.r32(sp + 2)); done['f'] = True; cpu.end()
EXC = 0x1010; mem.w16(EXC, 0xA000 | traps.setup(t_exc))
for v in range(2, 64): mem.w32(v * 4, EXC)
mem.w32(4, SYSBASE)
def d(r): return cpu.r_reg(r)
def setd0(v): cpu.w_reg(R.D0, v & 0xffffffff)
def lvo(b, off, fn): mem.w16(b + off, 0xA000 | traps.setup(fn, auto_rts=True))
def unk(op, pc): die('library call the harness does not have, at $%x (hunk offset $%x)' % (pc, pc - LOAD))
U = traps.setup(unk, auto_rts=True)
for b in (SYSBASE, EXPBASE, DOSBASE):
    for off in range(6, 900, 6): mem.w16(b - off, 0xA000 | U)
st = {'allocs': 0, 'procs': 0, 'dos': 0, 'board': True}
serial = []
heap = {'p': HEAP}
def allocmem(o, p):
    a = (heap['p'] + 7) & ~7; heap['p'] = a + d(R.D0); st['allocs'] += 1; setd0(a)
lvo(SYSBASE, -198, allocmem)
lvo(SYSBASE, -210, lambda o, p: st.__setitem__('allocs', st['allocs'] - 1))
for off in (-120, -126, -132, -138, -558, -564, -570, -414): lvo(SYSBASE, off, lambda o, p: None)
lvo(SYSBASE, -516, lambda o, p: serial.append(chr(d(R.D0) & 0xff)))
lvo(SYSBASE, -294, lambda o, p: setd0(0x5000))                      # FindTask
lvo(SYSBASE, -306, lambda o, p: setd0(0))                           # SetSignal
def openlib(o, p):
    name = mem.r_cstr(d(R.A1))
    if name == 'dos.library': st['dos'] += 1
    setd0({'expansion.library': EXPBASE, 'dos.library': DOSBASE}.get(name, 0))
lvo(SYSBASE, -552, openlib)
lvo(EXPBASE, -72, lambda o, p: setd0(CONFIGDEV if st['board'] and d(R.A0) == 0 else 0))   # FindConfigDev
def newproc(o, p): st['procs'] += 1; setd0(0)                       # CreateNewProc: fails
lvo(DOSBASE, -498, newproc)
mem.w32(CONFIGDEV + 32, BOARD)                                      # cd_BoardAddr
replies = []
lvo(SYSBASE, -378, lambda o, p: replies.append(d(R.A1)))           # ReplyMsg

# ---- load the device (one code hunk + RELOC32), InitResident ----
h = open(sys.argv[1], 'rb').read()
w = lambda o: struct.unpack('>I', h[o:o + 4])[0]
n = w(28) * 4; code = bytearray(h[32:32 + n]); q = 32 + n
if w(q) == 0x3ec:
    for i in range(w(q + 4)):
        r = w(q + 12 + 4 * i); v = struct.unpack('>I', code[r:r + 4])[0]; code[r:r + 4] = struct.pack('>I', v + LOAD)
mem.w_block(LOAD, bytes(code))
def call(addr, regs, name):
    done['f'] = False
    cpu.w_reg(R.A7, STACK - 16); mem.w32(STACK - 16, EXIT)
    for r_, v in regs.items(): cpu.w_reg(r_, v & 0xffffffff)
    cpu.w_pc(addr); cpu.w_sr(0x2000)
    for _ in range(200):
        if done['f']: break
        cpu.execute(100000)
    if exc['hit']: die('%s: CPU exception %d at hunk offset $%x' % (name, exc['hit'][0], exc['hit'][1] - LOAD))
    if not done['f']: die('%s: did not return' % name)
    return cpu.r_reg(R.D0)
rt = LOAD + 4
if mem.r16(rt) != 0x4afc: die('no RomTag at offset 4')
inittab = mem.r32(rt + 22)
datasize, functab, _, initfn = (mem.r32(inittab + 4 * i) for i in range(4))
mem.w16(DEVBASE + 16, 36); mem.w16(DEVBASE + 18, datasize)
if call(initfn, {R.D0: DEVBASE, R.A0: 0x1234, R.A6: SYSBASE}, 'Init') != DEVBASE: die('Init')
print('Init OK:', mem.r_cstr(mem.r32(DEVBASE + 24)).strip())
OPEN, CLOSE, BEGINIO = mem.r32(functab), mem.r32(functab + 4), mem.r32(functab + 16)

def card(present):
    mem.w_block(BOARD, bytes(0x100))
    if present:
        for off, v in ((0, 0x53435349), (4, 1), (8, 1), (12, 0x2000), (16, 0), (20, 7)): mem.w32(BOARD + off, v)
def opendev(unit, io):
    mem.w_block(io, bytes(48)); mem.w32(io + 24, 0xDEAD0000)
    del serial[:]
    call(OPEN, {R.A6: DEVBASE, R.A1: io, R.D0: unit, R.D1: 0}, 'Open')
    return mem.r8(io + 31), mem.r32(io + 24), ''.join(serial)
def opencnt(): return mem.r16(DEVBASE + 32)
checks = [0]
def chk(c, m):
    if not c: die(m)
    checks[0] += 1
IO = IOS

# 1. no card
st['board'] = False; card(False)
err, unit, log = opendev(0, IO)
chk(err == 0xff and unit == 0 and 'no Alice68 SCSI card' in log, 'no card: err %d unit %x log %r' % (err, unit, log))
chk(opencnt() == 0 and st['procs'] == 0, 'no card: something kept')
print('no card: refused')
# 2. the SE's own ID and no SCSI ID
st['board'] = True; card(True)
for u in (7, 8, 100):
    err, unit, log = opendev(u, IO)
    chk(err == 0xff and unit == 0 and 'unit %d: no such unit' % u in log, 'unit %d: err %d log %r' % (u, err, log))
chk(opencnt() == 0 and st['procs'] == 0 and st['allocs'] == 0, 'a refused unit kept something')
print('units 7, 8, 100: refused, nothing kept')
# 3. unit 0: accepted, the process started (refused by this fake)
err, unit, log = opendev(0, IO)
chk(st['procs'] == 1 and err == 0xff and "the driver's process could not start" in log and opencnt() == 0,
    'unit 0: procs %d err %d log %r' % (st['procs'], err, log))
print('unit 0: accepted (it starts the process)')
# 4. the commands answered at once (IOF_QUICK: no ReplyMsg)
QR = 0x81000
def quick(cmd, data=0, length=0):
    mem.w_block(IO, bytes(48)); mem.w16(IO + 28, cmd); mem.w8(IO + 30, 1); mem.w32(IO + 40, data); mem.w32(IO + 36, length)
    mem.w32(IO + 32, 0xffffffff)
    del replies[:]
    call(BEGINIO, {R.A6: DEVBASE, R.A1: IO}, 'BeginIO')
    chk(not replies, 'command %d: replied although quick' % cmd)
    return struct.unpack('b', bytes([mem.r8(IO + 31)]))[0], mem.r32(IO + 32)
for cmd, name in ((3, 'CMD_WRITE'), (25, 'TD_WRITE64'), (0xC001, 'NSCMD_TD_WRITE64'), (11, 'TD_FORMAT'), (0xC003, 'NSCMD_TD_FORMAT64')):
    e, a = quick(cmd, 0x90000, 512)
    chk(e == 28 and a == 0, '%s: io_Error %d (not TDERR_WriteProt) actual %d' % (name, e, a))
e, a = quick(15); chk(e == 0 and a == 1, 'TD_PROTSTATUS: %d %d' % (e, a))
e, a = quick(14); chk(e == 0 and a == 0, 'TD_CHANGESTATE: %d %d' % (e, a))
e, a = quick(4); chk(e == 0, 'CMD_UPDATE: %d' % e)
e, a = quick(0x4000, QR, 16)
cmds, p = [], mem.r32(QR + 12)
while p and mem.r16(p) and len(cmds) < 64: cmds.append(mem.r16(p)); p += 2
chk(e == 0 and a == 16 and mem.r16(QR + 8) == 5 and 28 in cmds and 2 in cmds and 0xC000 in cmds,
    'NSCMD_DEVICEQUERY: err %d actual %d type %d commands %r' % (e, a, mem.r16(QR + 8), cmds))
e, a = quick(0x4000, QR, 4); chk(e == -4, 'NSCMD_DEVICEQUERY with a short buffer: %d' % e)
e, a = quick(99); chk(e == -3, 'command 99: %d (not IOERR_NOCMD)' % e)
mem.w8(IO + 30, 0); del replies[:]
mem.w16(IO + 28, 3); call(BEGINIO, {R.A6: DEVBASE, R.A1: IO}, 'BeginIO')
chk(replies == [IO], 'a CMD_WRITE without IOF_QUICK was not replied')
print('writes refused (write-protected), TD_PROTSTATUS 1, NSCMD_DEVICEQUERY, IOERR_NOCMD; %d checks' % checks[0])
print('ALL OK')
