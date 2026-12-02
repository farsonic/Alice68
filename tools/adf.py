#!/usr/bin/env python3
"""adf.py - list, read and add files on an Amiga floppy image (ADF, OFS or FFS).

    python3 tools/adf.py ls IMAGE [PATH]            list a directory
    python3 tools/adf.py get IMAGE PATH OUT         copy a file out
    python3 tools/adf.py put IMAGE PATH IN          add a file (replacing one of that name)
    python3 tools/adf.py rm IMAGE PATH...           delete files (a directory: the files in it)
    python3 tools/adf.py mkdir IMAGE PATH           make a directory (its parent must be there)
    python3 tools/adf.py free IMAGE                 free blocks

Written from the AmigaDOS file system's documented layout (root block 880, hash
tables of 72 entries, file header and extension blocks, OFS data blocks with
24-byte headers, the bitmap). Only what the SE board's bench needs: the
Workbench disk with the A1200 modules added (docs/SE-BRINGUP.md, step 7).
Standard library only. SPDX-License-Identifier: GPL-2.0-only"""
import struct, sys, time

BS = 512
T_HEADER, T_DATA, T_LIST = 2, 8, 16
ST_ROOT, ST_DIR, ST_FILE = 1, 2, -3
HT = 72                                   # hash table entries in a 512-byte block


def u32(b, o):
    return struct.unpack_from('>I', b, o)[0]


def s32(b, o):
    return struct.unpack_from('>i', b, o)[0]


class Adf:
    def __init__(self, path):
        self.path = path
        self.d = bytearray(open(path, 'rb').read())
        if self.d[:3] != b'DOS':
            raise SystemExit('%s: not an AmigaDOS disk' % path)
        self.ffs = self.d[3] & 1
        self.intl = self.d[3] & 2
        self.blocks = len(self.d) // BS
        self.root = self.blocks // 2

    def blk(self, n):
        return self.d[n * BS:(n + 1) * BS]

    def put_blk(self, n, b):
        self.d[n * BS:(n + 1) * BS] = b

    @staticmethod
    def checksum(b, at=20):
        b = bytearray(b)
        struct.pack_into('>I', b, at, 0)
        s = sum(struct.unpack('>128I', bytes(b))) & 0xffffffff
        struct.pack_into('>I', b, at, (-s) & 0xffffffff)
        return b

    def name_hash(self, name):
        h = len(name)
        for c in name.encode('latin-1'):
            c = c - 32 if 97 <= c <= 122 else c
            if self.intl and 224 <= c <= 254 and c != 247:
                c -= 32
            h = (h * 13 + c) & 0x7ff
        return h % HT

    @staticmethod
    def name_of(b):
        n = b[BS - 80]
        return bytes(b[BS - 79:BS - 79 + n]).decode('latin-1')

    def entries(self, dirblock):
        b = self.blk(dirblock)
        out = []
        for i in range(HT):
            n = u32(b, 24 + 4 * i)
            while n:
                e = self.blk(n)
                out.append((self.name_of(e), n, s32(e, BS - 4)))
                n = u32(e, BS - 16)          # hash chain
        return out

    def lookup(self, path):
        cur = self.root
        for part in [p for p in path.split('/') if p]:
            for name, n, st in self.entries(cur):
                if name.lower() == part.lower():
                    cur = n
                    break
            else:
                return None
        return cur

    def read_file(self, hdr):
        b = self.blk(hdr)
        size = u32(b, BS - 188)
        blocks = []
        while True:
            count = u32(b, 8)
            ptrs = [u32(b, 24 + 4 * i) for i in range(HT)]
            blocks += [p for p in reversed(ptrs) if p][:count]
            ext = u32(b, BS - 8)
            if not ext:
                break
            b = self.blk(ext)
        out = bytearray()
        for p in blocks:
            d = self.blk(p)
            out += d if self.ffs else d[24:24 + u32(d, 12)]
        return bytes(out[:size])

    # ---- the bitmap ------------------------------------------------------------------------
    def bitmap_blocks(self):
        r = self.blk(self.root)
        return [u32(r, BS - 196 + 4 * i) for i in range(25) if u32(r, BS - 196 + 4 * i)]

    def is_free(self, n):
        bm = self.bitmap_blocks()[0]
        i = n - 2
        w = u32(self.blk(bm), 4 + 4 * (i // 32))
        return (w >> (i % 32)) & 1

    def set_free(self, n, free):
        bm = self.bitmap_blocks()[0]
        b = self.blk(bm)
        i = n - 2
        o = 4 + 4 * (i // 32)
        w = u32(b, o)
        w = (w | (1 << (i % 32))) if free else (w & ~(1 << (i % 32)))
        struct.pack_into('>I', b, o, w)
        self.put_blk(bm, self.checksum(b, 0))

    def free_count(self):
        return sum(self.is_free(n) for n in range(2, self.blocks))

    def alloc(self):
        # from the root outwards, as AmigaDOS does
        for k in range(1, self.blocks):
            for n in (self.root + k, self.root - k):
                if 2 <= n < self.blocks and self.is_free(n):
                    self.set_free(n, False)
                    return n
        raise SystemExit('disk full')

    # ---- writing ---------------------------------------------------------------------------
    def stamp(self, b, off):
        t = time.time() - 252460800          # seconds since 1 January 1978
        days, rest = divmod(int(t), 86400)
        struct.pack_into('>III', b, off, days, rest // 60, (rest % 60) * 50)

    def delete(self, dirblock, name):
        n = None
        for e, blk, st in self.entries(dirblock):
            if e.lower() == name.lower():
                n = blk
        if n is None:
            return
        if s32(self.blk(n), BS - 4) != ST_FILE:
            raise SystemExit('%s is not a file' % name)
        # unlink from the hash chain
        h = self.name_hash(name)
        d = self.blk(dirblock)
        nxt = u32(self.blk(n), BS - 16)
        if u32(d, 24 + 4 * h) == n:
            struct.pack_into('>I', d, 24 + 4 * h, nxt)
            self.put_blk(dirblock, self.checksum(d))
        else:
            p = u32(d, 24 + 4 * h)
            while p:
                pb = self.blk(p)
                if u32(pb, BS - 16) == n:
                    struct.pack_into('>I', pb, BS - 16, nxt)
                    self.put_blk(p, self.checksum(pb))
                    break
                p = u32(pb, BS - 16)
        # free its blocks
        b = self.blk(n)
        hdrs = []
        while True:
            hdrs.append(n)
            for i in range(HT):
                p = u32(b, 24 + 4 * i)
                if p:
                    self.set_free(p, True)
            n = u32(b, BS - 8)
            if not n:
                break
            b = self.blk(n)
        for h2 in hdrs:
            self.set_free(h2, True)

    def put(self, path, data):
        parts = [p for p in path.split('/') if p]
        parent = self.lookup('/'.join(parts[:-1])) if len(parts) > 1 else self.root
        if parent is None:
            raise SystemExit('no directory for %s' % path)
        name = parts[-1]
        self.delete(parent, name)
        per = BS if self.ffs else BS - 24
        chunks = [data[i:i + per] for i in range(0, len(data), per)] or []
        need = 1 + len(chunks) + max(0, (len(chunks) - 1) // HT)
        if need > self.free_count():
            raise SystemExit('disk full: %s needs %d blocks, %d free' % (path, need, self.free_count()))
        hdr = self.alloc()
        data_blocks = [self.alloc() for _ in chunks]
        groups = [data_blocks[i:i + HT] for i in range(0, len(data_blocks), HT)] or [[]]
        ext_blocks = [self.alloc() for _ in groups[1:]]
        for k, p in enumerate(data_blocks):
            if self.ffs:
                db = bytearray(chunks[k].ljust(BS, b'\0'))
            else:
                db = bytearray(BS)
                struct.pack_into('>IIIII', db, 0, T_DATA, hdr, k + 1, len(chunks[k]),
                                 data_blocks[k + 1] if k + 1 < len(data_blocks) else 0)
                db[24:24 + len(chunks[k])] = chunks[k]
                db = self.checksum(db)
            self.put_blk(p, db)
        for g, grp in enumerate(groups):
            own = hdr if g == 0 else ext_blocks[g - 1]
            b = bytearray(BS)
            struct.pack_into('>I', b, 0, T_HEADER if g == 0 else T_LIST)
            struct.pack_into('>I', b, 4, own)
            struct.pack_into('>I', b, 8, len(grp))
            struct.pack_into('>I', b, 16, grp[0] if grp else 0)
            for i, p in enumerate(grp):
                struct.pack_into('>I', b, 24 + 4 * (HT - 1 - i), p)
            struct.pack_into('>I', b, BS - 8, ext_blocks[g] if g < len(ext_blocks) else 0)
            struct.pack_into('>I', b, BS - 12, hdr if g else parent)   # parent (extension: the header)
            struct.pack_into('>i', b, BS - 4, ST_FILE)
            if g == 0:
                struct.pack_into('>I', b, BS - 188, len(data))
                self.stamp(b, BS - 92)
                nb = name.encode('latin-1')[:30]
                b[BS - 80] = len(nb)
                b[BS - 79:BS - 79 + len(nb)] = nb
                h = self.name_hash(name)
                d = self.blk(parent)
                struct.pack_into('>I', b, BS - 16, u32(d, 24 + 4 * h))    # chain the old first entry behind
                struct.pack_into('>I', d, 24 + 4 * h, hdr)
                self.put_blk(parent, self.checksum(d))
            self.put_blk(own, self.checksum(b))
        r = self.blk(self.root)
        self.stamp(r, BS - 40)
        self.put_blk(self.root, self.checksum(r))

    def mkdir(self, path):
        parts = [p for p in path.split('/') if p]
        parent = self.lookup('/'.join(parts[:-1])) if len(parts) > 1 else self.root
        if parent is None:
            raise SystemExit('no directory for %s' % path)
        if self.lookup(path) is not None:
            return
        if self.free_count() < 1:
            raise SystemExit('disk full: %s' % path)
        name = parts[-1]
        hdr = self.alloc()
        b = bytearray(BS)
        struct.pack_into('>I', b, 0, T_HEADER)
        struct.pack_into('>I', b, 4, hdr)
        struct.pack_into('>I', b, BS - 12, parent)
        struct.pack_into('>i', b, BS - 4, ST_DIR)
        self.stamp(b, BS - 92)
        nb = name.encode('latin-1')[:30]
        b[BS - 80] = len(nb)
        b[BS - 79:BS - 79 + len(nb)] = nb
        h = self.name_hash(name)
        d = self.blk(parent)
        struct.pack_into('>I', b, BS - 16, u32(d, 24 + 4 * h))    # chain the old first entry behind
        struct.pack_into('>I', d, 24 + 4 * h, hdr)
        self.put_blk(parent, self.checksum(d))
        self.put_blk(hdr, self.checksum(b))
        r = self.blk(self.root)
        self.stamp(r, BS - 40)
        self.put_blk(self.root, self.checksum(r))

    def save(self):
        open(self.path, 'wb').write(self.d)


def main(a):
    if len(a) < 2:
        raise SystemExit(__doc__)
    cmd, img = a[0], Adf(a[1])
    if cmd == 'ls':
        n = img.lookup(a[2] if len(a) > 2 else '')
        if n is None:
            raise SystemExit('not found')
        for name, b, st in sorted(img.entries(n)):
            size = u32(img.blk(b), BS - 188) if st == ST_FILE else 0
            print('%-30s %s' % (name, 'dir' if st == ST_DIR else size))
    elif cmd == 'get':
        n = img.lookup(a[2])
        if n is None:
            raise SystemExit('not found')
        open(a[3], 'wb').write(img.read_file(n))
    elif cmd == 'put':
        img.put(a[2], open(a[3], 'rb').read())
        img.save()
    elif cmd == 'rm':
        for path in a[2:]:
            n = img.lookup(path)
            if n is None:
                raise SystemExit('%s: not found' % path)
            if s32(img.blk(n), BS - 4) == ST_DIR:
                for name, b, st in img.entries(n):
                    if st == ST_FILE:
                        img.delete(n, name)
            else:
                parts = [p for p in path.split('/') if p]
                parent = img.lookup('/'.join(parts[:-1])) if len(parts) > 1 else img.root
                img.delete(parent, parts[-1])
        img.save()
    elif cmd == 'mkdir':
        img.mkdir(a[2])
        img.save()
    elif cmd == 'free':
        print('%d of %d blocks free (%s)' % (img.free_count(), img.blocks, 'FFS' if img.ffs else 'OFS'))
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main(sys.argv[1:])
