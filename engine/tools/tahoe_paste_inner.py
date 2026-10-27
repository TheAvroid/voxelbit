"""THE LAST MAP'S MIDDLE, KEPT (user 2026-10-26: "can we set up a 80km overnight like the last 70km. +10km to the map").

A bigger block is ASSEMBLED from its 5 km sections (tools/tahoe_sections.py) and finished from scratch -- but the hand
fixes made on the installed map after its own build were made on THAT map's files, not on the sections: the 70 km's
tags e..h (the reservoirs' drawdown seams lifted, the lake ridges let down, the shore walls taken out, the beaches and
their plants, the desert's gap filled). Built plainly, the 80 km would bring the walls and the water lines back.

So the inner map is laid back over the middle of the new block: its ground (heights, both cover planes, NDVI) and its
trees and shrubs, in place of the block's own -- the new ring is the only fresh land. The rocks, boulders and species
stay the block's own (the fixes never touched them: the installed 70 km's are tag d's, which the block rebuilds alike).

THE SEAM: over FEATHER m inside the inner map's edge the heights blend from the block's to the inner map's, and the
cover, NDVI and plants take one or the other a metre at a time by the same weight (dithered, never a line). Then the
steps over 4 m within the band are counted against the block's own there: a seam that walls the land exits 2 and the
install does not happen.

    py -3 tools/tahoe_paste_inner.py --km 80 --from d --to e --inner 70 --inner-tag h [--feather 300]

Writes bake/tahoe<KM><to>.*: .vbdem/.vbcov/.vbndvi/.vbtrees/.vbshrubs its own, .vbtile rebuilt (vbtiles), every other
file of <from> hard-linked.
"""
import os, shutil, struct, subprocess, sys, time
import numpy as np

TOOLS = os.path.dirname(os.path.abspath(__file__))
BAKE_DIR = os.environ.get('VB_PASTE_BAKE', 'C:/voxelbit/source/places/tahoe100/bake')


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


KM = int(arg('--km', 80))
INNER = int(arg('--inner', 70))
SRC = '%s/tahoe%d%s' % (BAKE_DIR, KM, arg('--from'))
DST = '%s/tahoe%d%s' % (BAKE_DIR, KM, arg('--to'))
INN = '%s/tahoe%d%s' % (BAKE_DIR, INNER, arg('--inner-tag'))
FEATHER = int(arg('--feather', 300))
W, WI = KM * 1000, INNER * 1000
OFF = (W - WI) // 2   # the inner map's corner in the block (both centred on world 0)
DEM_HDR, COV_HDR, NDVI_HDR = 104, 210, 16
STRIP = 1000
STEP_M = 4.0
SEAM_LIMIT = 2000      # new >4 m step cells in the band over the block's own: more = a wall, no install
OWN = ('.vbdem', '.vbcov', '.vbndvi', '.vbtrees', '.vbshrubs', '.vbtile')


def log(m):
    print('[%s] %s' % (time.strftime('%H:%M'), m), flush=True)


def width(path, hdr_off=8):
    return struct.unpack('<i', open(path, 'rb').read(12)[hdr_off:hdr_off + 4])[0]


def weight(i, j):
    """Inner-map columns i, rows j (arrays) -> how much is the inner map's: 0 at its edge, 1 FEATHER m in."""
    d = np.minimum(np.minimum(i, WI - 1 - i), np.minimum(j, WI - 1 - j)).astype(np.float64)
    t = np.clip(d / FEATHER, 0.0, 1.0)
    return t * t * (3 - 2 * t)


def dither(i, j):
    """A fixed 0..1 per metre (the same metre always the same), so a cell's cover and its plants choose alike."""
    h = (i.astype(np.uint64) * np.uint64(73856093)) ^ (j.astype(np.uint64) * np.uint64(19349663))
    h = (h ^ (h >> np.uint64(13))) * np.uint64(0x5bd1e995)
    return ((h >> np.uint64(8)) & np.uint64(0xffff)).astype(np.float64) / 65536.0


def copy(ext):
    t0 = time.time()
    if os.path.exists(DST + ext):
        os.remove(DST + ext)
    shutil.copyfile(SRC + ext, DST + ext + '.part')
    os.replace(DST + ext + '.part', DST + ext)
    log('copied %s (%.0f s)' % (ext, time.time() - t0))


def ground():
    for ext in ('.vbdem', '.vbcov', '.vbndvi'):
        copy(ext)
    dem = np.memmap(DST + '.vbdem', np.float32, 'r+', DEM_HDR, (W, W))
    cov = np.memmap(DST + '.vbcov', np.uint8, 'r+', COV_HDR, (2, W, W))
    ndv = np.memmap(DST + '.vbndvi', np.uint8, 'r+', NDVI_HDR, (W, W))
    idem = np.memmap(INN + '.vbdem', np.float32, 'r', DEM_HDR, (WI, WI))
    icov = np.memmap(INN + '.vbcov', np.uint8, 'r', COV_HDR, (2, WI, WI))
    indv = np.memmap(INN + '.vbndvi', np.uint8, 'r', NDVI_HDR, (WI, WI))
    lo, hi = struct.unpack('<2f', open(SRC + '.vbdem', 'rb').read(DEM_HDR)[64:72])
    i = np.arange(WI)
    for j0 in range(0, WI, STRIP):
        j1 = min(WI, j0 + STRIP)
        jj = np.arange(j0, j1)[:, None]
        w = weight(i[None, :], jj)
        take = dither(i[None, :], jj) < w          # the cells the inner map's cover and plants win
        r0, r1, c0, c1 = OFF + j0, OFF + j1, OFF, OFF + WI
        a = np.array(dem[r0:r1, c0:c1], np.float64)
        b = np.array(idem[j0:j1], np.float64)
        new = (a + (b - a) * w).astype(np.float32)
        dem[r0:r1, c0:c1] = new
        lo, hi = min(lo, float(new.min())), max(hi, float(new.max()))
        for p in (0, 1):
            cv = np.array(cov[p, r0:r1, c0:c1])
            cv[take] = np.array(icov[p, j0:j1])[take]
            cov[p, r0:r1, c0:c1] = cv
        nv = np.array(ndv[r0:r1, c0:c1])
        nv[take] = np.array(indv[j0:j1])[take]
        ndv[r0:r1, c0:c1] = nv
        if j0 % 10000 == 0:
            log('ground: inner row %d km' % (j0 // 1000))
    dem.flush(), cov.flush(), ndv.flush()
    del dem, cov, ndv
    with open(DST + '.vbdem', 'r+b') as f:   # (the header's ground range, widened if the inner map's reaches past it)
        f.seek(64)
        f.write(struct.pack('<2f', lo, hi))
    log('ground pasted: %d km inside %d km at +%d m, heights %.1f .. %.1f m' % (INNER, KM, OFF, lo, hi))


def plants():
    for ext in ('.vbtrees', '.vbshrubs'):
        def read(p):
            b = open(p, 'rb').read()
            k = struct.unpack('<i', b[8:12])[0]
            if len(b) != 12 + 16 * k:
                sys.exit('%s: %d bytes for %d records -- not a plain VBTREE1' % (p, len(b), k))
            return b[:8], np.frombuffer(b[12:], np.float32).reshape(k, 4)
        magic, r = read(SRC + ext)
        imagic, ri = read(INN + ext)
        if magic != imagic:
            sys.exit('%s: %r vs the inner map\'s %r' % (ext, magic, imagic))
        # the block's: kept off the inner square, and in the band where the dither left the cell to the block
        bi = np.rint(r[:, 0]).astype(np.int64) - OFF
        bj = np.rint(r[:, 1]).astype(np.int64) - OFF
        inside = (bi >= 0) & (bi < WI) & (bj >= 0) & (bj < WI)
        ci, cj = np.clip(bi, 0, WI - 1), np.clip(bj, 0, WI - 1)
        keep = ~inside | (dither(ci, cj) >= weight(ci, cj))
        # the inner map's: moved by the corner, kept where the cell is the inner map's
        ii = np.clip(np.rint(ri[:, 0]).astype(np.int64), 0, WI - 1)
        ij = np.clip(np.rint(ri[:, 1]).astype(np.int64), 0, WI - 1)
        win = dither(ii, ij) < weight(ii, ij)
        moved = ri[win].copy()
        moved[:, 0] += OFF
        moved[:, 1] += OFF
        out = np.concatenate([r[keep], moved])
        if os.path.exists(DST + ext):
            os.remove(DST + ext)
        with open(DST + ext + '.part', 'wb') as f:
            f.write(magic + struct.pack('<i', len(out)))
            f.write(out.astype(np.float32).tobytes())
        os.replace(DST + ext + '.part', DST + ext)
        log('%s: %d of the block\'s kept (%d inside dropped), %d of the inner map\'s laid in -> %d' %
            (ext, int(keep.sum()), int((~keep).sum()), len(moved), len(out)))


def links():
    n = 0
    for name in os.listdir(BAKE_DIR):
        base = os.path.basename(SRC)
        if not name.startswith(base + '.'):
            continue
        ext = name[len(base):]
        if ext in OWN or ext.endswith('.part') or ext.endswith('.log') or ext.endswith('.done'):
            continue
        if os.path.exists(DST + ext):
            os.remove(DST + ext)
        os.link(SRC + ext, DST + ext)
        n += 1
    log('%d other files hard-linked from %s' % (n, os.path.basename(SRC)))


def tiles():
    t0 = time.time()
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), DST + '.vbdem', DST + '.vbcov', DST + '.vbtile',
                        '--align-datum', '1397.275146484375'], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit('vbtiles failed: ' + (r.stderr or r.stdout))
    log('tiles: %s (%.0f s)' % (r.stdout.strip().splitlines()[-1] if r.stdout.strip() else 'done', time.time() - t0))


def seam():
    """>4 m steps in the band round the inner edge (FEATHER + 50 m either side), the new block's against the old's."""
    def count(path):
        dem = np.memmap(path + '.vbdem', np.float32, 'r', DEM_HDR, (W, W))
        n = 0
        m = FEATHER + 50
        for (r0, r1, c0, c1) in ((OFF - m, OFF + m, OFF - m, OFF + WI + m), (OFF + WI - m, OFF + WI + m, OFF - m, OFF + WI + m),
                                 (OFF - m, OFF + WI + m, OFF - m, OFF + m), (OFF - m, OFF + WI + m, OFF + WI - m, OFF + WI + m)):
            r0, r1, c0, c1 = max(0, r0), min(W, r1), max(0, c0), min(W, c1)
            for a in range(r0, r1, STRIP):
                b = min(r1, a + STRIP + 1)
                h = np.array(dem[a:b, c0:c1])
                s = np.maximum(np.abs(np.diff(h, axis=0))[:, :-1], np.abs(np.diff(h, axis=1))[:-1, :])
                n += int((s > STEP_M).sum())
        return n
    old, new = count(SRC), count(DST)
    log('the seam: %d cells with a >%.0f m step in the band (the block alone had %d)' % (new, STEP_M, old))
    return new - old


def main():
    if width(SRC + '.vbdem') != W or width(INN + '.vbdem') != WI:
        sys.exit('widths: %s is %d (want %d), %s is %d (want %d)' % (SRC, width(SRC + '.vbdem'), W, INN, width(INN + '.vbdem'), WI))
    t0 = time.time()
    ground()
    plants()
    links()
    tiles()
    extra = seam()
    log('done in %.0f min' % ((time.time() - t0) / 60))
    if extra > SEAM_LIMIT:
        log('THE SEAM WALLS THE LAND (%d new step cells) -- not for installing' % extra)
        sys.exit(2)


if __name__ == '__main__':
    main()
