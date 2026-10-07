#!/usr/bin/env python3
# ---------------------------------------------------------------------------
# pack_assets.py -- the shipped .vox models, into one scrambled archive.
#
# (user 2026-10-05: "go ahead and ... pack the assets".) package.py runs this on
# the STAGE after the content is copied: every .vox under the data root's
# game/assets and source/wip goes into <data root>/assets.vbpak and the loose
# copy is deleted. The engine reads it back in engine/src/core/assetpak.cpp --
# THE FORMAT AND THE SCRAMBLE ARE DEFINED THERE, and this must match it bit for
# bit: change one, change both. The repository's files are never touched.
#
# Usage: pack_assets.py <data root>        (e.g. dist/stage/data)
# ---------------------------------------------------------------------------
import os
import struct
import sys

M64 = (1 << 64) - 1
GOLD = 0x9E3779B97F4A7C15
INDEX_NONCE = 0x494E4445584B4559
TOPS = ('game/assets', 'source/wip')


def mix(z):
    z = (z + GOLD) & M64
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
    return z ^ (z >> 31)


def pack_key():
    return mix(0x76B1E5A3C0D2F481) ^ 0x3A5F0C9E7B1D2846


def scramble(data, nonce):
    """XOR with the keystream -- its own inverse, as in assetpak.cpp"""
    k = (pack_key() ^ ((nonce * GOLD) & M64)) & M64
    n = len(data)
    words = (n + 7) // 8
    ks = b''.join(struct.pack('<Q', mix((k + b) & M64)) for b in range(words))[:n]
    return (int.from_bytes(data, 'little') ^ int.from_bytes(ks, 'little')).to_bytes(n, 'little')


def pack(data_root):
    files = []
    for top in TOPS:
        base = os.path.join(data_root, *top.split('/'))
        for dp, _, fn in os.walk(base):
            for f in sorted(fn):
                if f.lower().endswith('.vox'):
                    full = os.path.join(dp, f)
                    key = os.path.relpath(full, data_root).replace(os.sep, '/').lower()
                    files.append((key, full))
    files.sort()
    out_path = os.path.join(data_root, 'assets.vbpak')
    index = bytearray()
    total = 0
    with open(out_path, 'wb') as out:
        out.write(b'\0' * 24)   # the header, filled in below
        for key, full in files:
            with open(full, 'rb') as fh:
                data = fh.read()
            off = out.tell()
            out.write(scramble(data, off))
            kb = key.encode('utf-8')
            index += struct.pack('<H', len(kb)) + kb + struct.pack('<QI', off, len(data))
            total += len(data)
        index_off = out.tell()
        out.write(scramble(bytes(index), INDEX_NONCE))
        out.seek(0)
        out.write(b'VBPK' + struct.pack('<IIQI', 1, len(files), index_off, len(index)))
    # ...and only once the archive is whole, the loose copies go
    for _, full in files:
        os.remove(full)
    return len(files), total, os.path.getsize(out_path)


def unpack_check(data_root, key):
    """read one file back out the way the engine does -- for the self-test"""
    with open(os.path.join(data_root, 'assets.vbpak'), 'rb') as f:
        hdr = f.read(24)
        assert hdr[:4] == b'VBPK'
        ver, count, ioff, isz = struct.unpack('<IIQI', hdr[4:])
        f.seek(ioff)
        idx = scramble(f.read(isz), INDEX_NONCE)
        p = 0
        for _ in range(count):
            (ln,) = struct.unpack_from('<H', idx, p)
            p += 2
            k = idx[p:p + ln].decode('utf-8')
            p += ln
            off, size = struct.unpack_from('<QI', idx, p)
            p += 12
            if k == key:
                f.seek(off)
                return scramble(f.read(size), off)
    return None


if __name__ == '__main__':
    n, raw, packed = pack(sys.argv[1])
    print('pack_assets: %d .vox, %.1f MB -> assets.vbpak %.1f MB' % (n, raw / 2**20, packed / 2**20))
