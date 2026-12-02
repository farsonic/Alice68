#!/usr/bin/env python3
"""mkhdf.py - a single-partition FFS hardfile (DOS\\1, no RDB) filled from Amiga floppy images.

    python3 tools/mkhdf.py OUT.hdf SIZE_MB VOLUME_NAME [items...]

items:
    --adf IMAGE.adf[:DEST]            the floppy's whole tree into DEST (default: the root); folders
                                      merge, and a file already there stays (so items given first win)
    --get IMAGE.adf:PATH:DEST         one file from a floppy to DEST
    --file LOCAL:DEST                 one file from the PC to DEST
    --dir LOCAL:DEST                  a folder from the PC, with everything in it, into DEST
    --check                           afterwards read every file back and compare it

The geometry is WinUAE's single-partition one, which alice68hdf.device (amiga/hdf/hdf_core.c,
hdf_single) expects: 1 surface, 32 sectors, 2 reserved blocks, the root block at
(2 + blocks - 1) / 2. Files keep their protection bits and dates. Written from the AmigaDOS
file system's documented layout, like tools/adf.py (which reads the floppies). Standard library
only; the images are yours and stay outside the repository. SPDX-License-Identifier: GPL-2.0-only"""
import os, struct, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import adf  # noqa: E402

BS = 512
HT = 72
T_HEADER, T_LIST = 2, 16
ST_ROOT, ST_DIR, ST_FILE = 1, 2, -3
RESERVED = 2
BM_LONGS = 127


def csum(b, at=20):
    struct.pack_into('>I', b, at, 0)
    s = sum(struct.unpack('>128I', bytes(b))) & 0xffffffff
    struct.pack_into('>I', b, at, (-s) & 0xffffffff)


def name_hash(name):
    h = len(name)
    for c in name.encode('latin-1'):
        c = c - 32 if 97 <= c <= 122 else c
        h = (h * 13 + c) & 0x7ff
    return h % HT


def now_stamp():
    t = int(time.time()) - 252460800        # since 1 January 1978
    days, rest = divmod(t, 86400)
    return days, rest // 60, (rest % 60) * 50


class Hardfile:
    def __init__(self, path, size_mb, volname):
        self.path = path
        cyl = size_mb * 1024 * 1024 // BS // 32
        self.blocks = cyl * 32
        self.d = bytearray(self.blocks * BS)
        self.root = (RESERVED + self.blocks - 1) // 2
        self.skipped = []                   # files a tree copy left out: one of that name was there
        nbm = (self.blocks - RESERVED + BM_LONGS * 32 - 1) // (BM_LONGS * 32)
        if nbm > 25:
            raise SystemExit('too big for a root without bitmap extension blocks (%d bitmap blocks)' % nbm)
        self.free = bytearray(b'\x01') * self.blocks       # 1 free
        for n in range(RESERVED):
            self.free[n] = 0
        self.free[self.root] = 0
        self.bm = [self.root + 1 + i for i in range(nbm)]
        for n in self.bm:
            self.free[n] = 0
        self.next = self.bm[-1] + 1
        # boot block: the DOS type, as alice68hdf.device and AmigaDOS read it
        self.d[0:4] = b'DOS\x01'
        struct.pack_into('>I', self.d, 8, self.root)
        r = bytearray(BS)
        struct.pack_into('>I', r, 0, T_HEADER)
        struct.pack_into('>I', r, 12, HT)
        struct.pack_into('>i', r, BS - 200, -1)               # bitmap valid
        for i, n in enumerate(self.bm):
            struct.pack_into('>I', r, BS - 196 + 4 * i, n)
        st = now_stamp()
        for off in (BS - 92, BS - 40, BS - 28):              # root changed, disk changed, made
            struct.pack_into('>III', r, off, *st)
        nb = volname.encode('latin-1')[:30]
        r[BS - 80] = len(nb)
        r[BS - 79:BS - 79 + len(nb)] = nb
        struct.pack_into('>i', r, BS - 4, ST_ROOT)
        self.put_blk(self.root, r)

    def blk(self, n):
        return bytearray(self.d[n * BS:(n + 1) * BS])

    def put_blk(self, n, b):
        self.d[n * BS:(n + 1) * BS] = b

    def alloc(self):
        for k in range(self.blocks):
            n = (self.next + k) % self.blocks
            if self.free[n]:
                self.free[n] = 0
                self.next = n + 1
                return n
        raise SystemExit('the hardfile is full')

    def lookup(self, dirblock, name):
        b = self.blk(dirblock)
        n = struct.unpack_from('>I', b, 24 + 4 * name_hash(name))[0]
        while n:
            e = self.blk(n)
            if adf.Adf.name_of(e).lower() == name.lower():
                return n
            n = struct.unpack_from('>I', e, BS - 16)[0]
        return 0

    def link(self, dirblock, block, name):
        d = self.blk(dirblock)
        h = name_hash(name)
        e = self.blk(block)
        struct.pack_into('>I', e, BS - 16, struct.unpack_from('>I', d, 24 + 4 * h)[0])
        csum(e)
        self.put_blk(block, e)
        struct.pack_into('>I', d, 24 + 4 * h, block)
        csum(d)
        self.put_blk(dirblock, d)

    def header(self, name, parent, sectype, protect, stamp):
        b = bytearray(BS)
        struct.pack_into('>I', b, 0, T_HEADER)
        struct.pack_into('>I', b, BS - 192, protect)
        struct.pack_into('>III', b, BS - 92, *stamp)
        nb = name.encode('latin-1')[:30]
        b[BS - 80] = len(nb)
        b[BS - 79:BS - 79 + len(nb)] = nb
        struct.pack_into('>I', b, BS - 12, parent)
        struct.pack_into('>i', b, BS - 4, sectype)
        return b

    def mkdir(self, parent, name, protect=0, stamp=None):
        n = self.lookup(parent, name)
        if n:
            return n
        n = self.alloc()
        b = self.header(name, parent, ST_DIR, protect, stamp or now_stamp())
        struct.pack_into('>I', b, 4, n)
        csum(b)
        self.put_blk(n, b)
        self.link(parent, n, name)
        return n

    def dir_of(self, path):
        cur = self.root
        for part in [p for p in path.split('/') if p]:
            cur = self.mkdir(cur, part)
        return cur

    def put(self, parent, name, data, protect=0, stamp=None):
        if self.lookup(parent, name):
            raise SystemExit('%s is there already' % name)
        hdr = self.alloc()
        chunks = [data[i:i + BS] for i in range(0, len(data), BS)]
        data_blocks = [self.alloc() for _ in chunks]
        groups = [data_blocks[i:i + HT] for i in range(0, len(data_blocks), HT)] or [[]]
        exts = [self.alloc() for _ in groups[1:]]
        for k, p in enumerate(data_blocks):
            self.put_blk(p, bytearray(chunks[k].ljust(BS, b'\0')))
        for g, grp in enumerate(groups):
            own = hdr if g == 0 else exts[g - 1]
            if g == 0:
                b = self.header(name, parent, ST_FILE, protect, stamp or now_stamp())
                struct.pack_into('>I', b, BS - 188, len(data))
            else:
                b = bytearray(BS)
                struct.pack_into('>I', b, 0, T_LIST)
                struct.pack_into('>I', b, BS - 12, hdr)
                struct.pack_into('>i', b, BS - 4, ST_FILE)
            struct.pack_into('>I', b, 4, own)
            struct.pack_into('>I', b, 8, len(grp))
            struct.pack_into('>I', b, 16, grp[0] if grp else 0)
            for i, p in enumerate(grp):
                struct.pack_into('>I', b, 24 + 4 * (HT - 1 - i), p)
            struct.pack_into('>I', b, BS - 8, exts[g] if g < len(exts) else 0)
            csum(b)
            self.put_blk(own, b)
        self.link(parent, hdr, name)

    def copy_tree(self, src, srcdir, dstdir):
        for name, n, st in sorted(src.entries(srcdir)):
            e = src.blk(n)
            protect = struct.unpack_from('>I', e, BS - 192)[0]
            stamp = struct.unpack_from('>III', e, BS - 92)
            if st == ST_DIR:
                sub = self.mkdir(dstdir, name, protect, stamp)
                self.copy_tree(src, n, sub)
            elif st == ST_FILE:
                if self.lookup(dstdir, name):
                    # merging disks (Workbench and Extras both have Disk.info, Prefs.info, ...):
                    # the first file of a name stays, as when the Installer is told not to replace
                    self.skipped.append(name)
                    continue
                self.put(dstdir, name, src.read_file(n), protect, stamp)

    def finish(self):
        for i, n in enumerate(self.bm):
            b = bytearray(BS)
            for w in range(BM_LONGS):
                v = 0
                for bit in range(32):
                    blk = RESERVED + (i * BM_LONGS + w) * 32 + bit
                    if blk < self.blocks and self.free[blk]:
                        v |= 1 << bit
                struct.pack_into('>I', b, 4 + 4 * w, v)
            csum(b, 0)
            self.put_blk(n, b)
        with open(self.path, 'wb') as f:
            f.write(self.d)


class Reader(adf.Adf):
    """tools/adf.py's reader on a hardfile: the root where hdf_single looks for it."""
    def __init__(self, path):
        super().__init__(path)
        self.root = (RESERVED + self.blocks - 1) // 2

    def free_count(self):
        # every bitmap block, not only the first one a floppy has
        free = 0
        for i, bm in enumerate(self.bitmap_blocks()):
            b = self.blk(bm)
            for w in range(BM_LONGS):
                v = struct.unpack_from('>I', b, 4 + 4 * w)[0]
                for bit in range(32):
                    if RESERVED + (i * BM_LONGS + w) * 32 + bit < self.blocks and (v >> bit) & 1:
                        free += 1
        return free


def walk(img, dirblock, path=''):
    for name, n, st in img.entries(dirblock):
        p = path + '/' + name if path else name
        if st == ST_DIR:
            yield from walk(img, n, p)
        elif st == ST_FILE:
            yield p, img.read_file(n)


def main(a):
    if len(a) < 3:
        raise SystemExit(__doc__)
    out, size, vol = a[0], int(a[1]), a[2]
    hf = Hardfile(out, size, vol)
    want = {}
    check = False
    i = 3
    while i < len(a):
        opt = a[i]
        if opt == '--check':
            check = True
            i += 1
            continue
        arg = a[i + 1]
        i += 2
        if opt == '--adf':
            img, _, dest = arg.partition(':')
            src = adf.Adf(img)
            hf.copy_tree(src, src.root, hf.dir_of(dest))
            for p, data in walk(src, src.root):
                want.setdefault((dest + '/' + p).strip('/').lower(), data)   # the first one stays
        elif opt == '--get':
            img, path, dest = arg.split(':')
            src = adf.Adf(img)
            n = src.lookup(path)
            if n is None:
                raise SystemExit('%s: no %s' % (img, path))
            data = src.read_file(n)
            d, _, name = dest.rpartition('/')
            hf.put(hf.dir_of(d), name, data)
            want[dest.lower()] = data
        elif opt == '--dir':
            local, dest = arg.split(':')
            for root, dirs, files in os.walk(local):
                dirs.sort()
                rel = os.path.relpath(root, local)
                ddest = dest if rel == '.' else (dest + '/' + rel.replace(os.sep, '/')).strip('/')
                dblk = hf.dir_of(ddest)
                for f in sorted(files):
                    data = open(os.path.join(root, f), 'rb').read()
                    hf.put(dblk, f, data)
                    want[(ddest + '/' + f).strip('/').lower()] = data
        elif opt == '--file':
            local, dest = arg.split(':')
            data = open(local, 'rb').read()
            d, _, name = dest.rpartition('/')
            hf.put(hf.dir_of(d), name, data)
            want[dest.lower()] = data
        else:
            raise SystemExit('unknown item %s' % opt)
    hf.finish()
    used = hf.blocks - sum(hf.free)
    print('%s: %d MB, %d blocks, root %d, %d bitmap blocks, %d blocks used, %d files' % (
        out, size, hf.blocks, hf.root, len(hf.bm), used, len(want)))
    if hf.skipped:
        print('left out, one of the name was there first: %s' % ' '.join(hf.skipped))
    if check:
        rd = Reader(out)
        got = {p.lower(): d for p, d in walk(rd, rd.root)}
        bad = [p for p in want if got.get(p) != want[p]]
        extra = [p for p in got if p not in want]
        free = rd.free_count()
        if bad or extra or free != sum(hf.free):
            raise SystemExit('CHECK FAILED: %d differ (%s), %d unexpected, free %d vs %d' % (
                len(bad), bad[:3], len(extra), free, sum(hf.free)))
        print('check: every one of the %d files reads back as written; bitmap agrees (%d free)' % (len(want), free))


if __name__ == '__main__':
    main(sys.argv[1:])
