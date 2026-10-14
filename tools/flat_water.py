"""flat_water.py -- FLAT IS WATER, in the Tahoe map's cover (user 2026-10-14: "theres still square artifacts in the
water", "can you remove this torqious artifact on the water").

geobake called a sample water only where the photograph was DARK as well as flat, so a brighter NAIP tile over a
lake (a square) and every sunlit shallow or glint (blobs) came out as land -- drawn as ground flush with the lake's
surface, under the waves: turquoise patches cut off square. USGS hydro-flattens every lake to ONE exact float, which
no measured ground does (see the memory note v2-terrain-artifacts: "flat => water"). So, per lake: its level is the
commonest exact height of its water samples; every sample at exactly that height and connected (8-way, through
samples at that height) to its water becomes water, with the lake's own ramp nibble.

  py tools/flat_water.py scan            what would change, per lake -- nothing written
  py tools/flat_water.py apply           writes the .vbcov (backup of every changed byte first), then the tiles
  py tools/flat_water.py tiles           patches the .vbtile tiles over the changed lakes (only while no v1.exe runs)
  py tools/flat_water.py undo            puts every byte back from the latest backup
"""
import os, sys, time
import numpy as np
from scipy import ndimage

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fill_keys as fk

D, W, H, HALF = fk.D, fk.W, fk.H, fk.HALF
BACKUP = 'C:/voxelbit/source/places/tahoe40/flat-water-backup'
S = 8                  # the lakes are found at 8 m
MIN_M2 = 2000          # smaller water bodies are left as they are
MAX_BOX = 6000 * 6000  # a lake whose box is bigger (Lake Tahoe) is done in bands -- see lakes()
MARGIN = 24


def lakes():
    dem, cov = fk.maps()
    c = np.array(cov[S // 2::S, S // 2::S])
    water = (c >> 4) == 5
    lab, n = ndimage.label(water)
    objs = ndimage.find_objects(lab)
    sizes = np.bincount(lab.ravel())
    out = []
    for L in range(1, n + 1):
        if sizes[L] * S * S < MIN_M2:
            continue
        sy, sx = objs[L - 1]
        r0, r1 = max(0, sy.start * S - MARGIN), min(H, sy.stop * S + MARGIN)
        c0, c1 = max(0, sx.start * S - MARGIN), min(W, sx.stop * S + MARGIN)
        out.append((int(sizes[L] * S * S), r0, r1, c0, c1))
    out.sort(reverse=True)
    return out


def fix_box(dem, cov, r0, r1, c0, c1):
    """(rows, cols, old bytes, new byte, level) of the samples to make water in this box, or None."""
    h = np.asarray(dem[r0:r1, c0:c1])
    c = np.asarray(cov[r0:r1, c0:c1])
    water = (c >> 4) == 5
    if water.sum() < 50:
        return None
    vals, counts = np.unique(h[water], return_counts=True)
    k = int(np.argmax(counts))
    level, share = vals[k], counts[k] / water.sum()
    if share < 0.5:   # not a hydro-flattened lake (a river, a pond the DEM did not flatten)
        return None
    flat = h == level
    lab, n = ndimage.label(flat, structure=np.ones((3, 3), bool))
    keep = np.unique(lab[flat & water])
    keep = keep[keep > 0]
    grow = np.isin(lab, keep) & ~water
    if not grow.any():
        return None
    # A FLAT THAT DWARFS ITS WATER IS NOT A LAKE'S: the map's east edge has a 0.86 km2 flat at 1533.82 m beside a
    # small pond (the DEM's fill past its data) -- flat there is ground. A lake's misread patches are a few percent.
    if grow.sum() > water.sum() // 3:
        print('  skipped (%d flat samples beside %d water: not a lake) at world (%.0f, %.0f)' % (
            int(grow.sum()), int(water.sum()), (c0 + c1) / 2 - HALF, (r0 + r1) / 2 - HALF))
        return None
    ramp = np.bincount((c[flat & water] & 15).ravel(), minlength=16).argmax()
    rr, cc = np.nonzero(grow)
    return rr + r0, cc + c0, c[grow], np.uint8((5 << 4) | int(ramp)), float(level)


def run(write):
    dem, cov = fk.maps('r+' if write else 'r')
    found = lakes()
    print('%d water bodies of %d m2 or more' % (len(found), MIN_M2))
    allr, allc, allold, total, boxes = [], [], [], 0, []
    for area, r0, r1, c0, c1 in found:
        bands = [(r0, r1)]
        if (r1 - r0) * (c1 - c0) > MAX_BOX:   # Lake Tahoe: in bands of rows (a flat region crossing a band edge
            step = max(1, MAX_BOX // (c1 - c0))   # is joined through the water on both sides, nearly always)
            bands = [(a, min(r1, a + step)) for a in range(r0, r1, step)]
        for b0, b1 in bands:
            got = fix_box(dem, cov, b0, b1, c0, c1)
            if not got:
                continue
            rr, cc, old, new, level = got
            total += rr.size
            if area >= 20000 or rr.size >= 2000:
                print('  lake %9d m2 at world (%.0f, %.0f), level %.2f: %d samples land -> water' % (
                    area, (c0 + c1) / 2 - HALF, (b0 + b1) / 2 - HALF, level + 0.0, rr.size))
            if write:
                cov[rr, cc] = new
            allr.append(rr.astype(np.int32)), allc.append(cc.astype(np.int32)), allold.append(old)
            boxes.append((b0, b1, c0, c1))
    print('%d samples (%.3f km2) would become water' % (total, total / 1e6) if not write else
          '%d samples (%.3f km2) made water' % (total, total / 1e6))
    return (np.concatenate(allr) if allr else np.zeros(0, np.int32), np.concatenate(allc) if allc else np.zeros(0, np.int32),
            np.concatenate(allold) if allold else np.zeros(0, np.uint8), boxes, cov)


def apply():
    stamp = time.strftime('%Y%m%d-%H%M%S')
    os.makedirs(BACKUP + '/' + stamp, exist_ok=True)
    # the backup is taken from a dry pass first, so a failed write leaves it whole
    r, c, old, boxes, _ = run(False)
    np.savez_compressed(BACKUP + '/' + stamp + '/cov.npz', r=r, c=c, old=old, boxes=np.array(boxes, np.int64))
    print('backup', BACKUP + '/' + stamp)
    _, _, _, _, cov = run(True)
    cov.flush()
    del cov
    if fk.no_v1():
        tiles()
    else:
        print('a v1.exe is running: the .vbtile is NOT patched -- run `py tools/flat_water.py tiles` once it closes')


def tiles():
    if not fk.no_v1():
        sys.exit('a v1.exe is running -- close the game first')
    stamps = sorted(os.listdir(BACKUP))
    z = np.load(BACKUP + '/' + stamps[-1] + '/cov.npz')
    levels, tile, w0, h0, datum = fk.tile_header()
    offs = fk.tile_offsets(w0, h0)
    dem, cov = fk.maps()
    want = set()
    rr, cc = z['r'].astype(np.int64), z['c'].astype(np.int64)
    for d in range(fk.LEVELS):
        keys = np.unique(((cc >> d) // fk.TILE) * 100000 + ((rr >> d) // fk.TILE))
        want.update((d, int(k // 100000), int(k % 100000)) for k in keys)
    # THE CHECK FIRST: per level, a tile NOT among the changed ones, rebuilt here, must be the file's byte for byte
    with open(D + '.vbtile', 'rb') as f:
        for d in range(fk.LEVELS):
            o, tx, ty = offs[d]
            cand = [(x, y) for y in range(ty // 3, ty) for x in range(tx // 3, tx) if (d, x, y) not in want]
            x, y = cand[len(cand) // 2]
            f.seek(o + (y * tx + x) * fk.REC)
            if f.read(fk.REC) != fk.make_tile(dem, cov, datum, d, x, y):
                sys.exit('the tile check FAILED at level %d -- not writing' % d)
    print('tile check: an untouched tile rebuilt byte-identical at every level')
    with open(D + '.vbtile', 'r+b') as f:
        for d, x, y in sorted(want):
            o, tx, ty = offs[d]
            f.seek(o + (y * tx + x) * fk.REC)
            f.write(fk.make_tile(dem, cov, datum, d, x, y))
    now = time.time()
    os.utime(D + '.vbtile', (now + 2, now + 2))   # newer than the .vbdem: no rebake at the next launch
    print('tiles   %d patched' % len(want))


def undo():
    stamps = sorted(os.listdir(BACKUP))
    if not stamps:
        sys.exit('no backup')
    z = np.load(BACKUP + '/' + stamps[-1] + '/cov.npz')
    dem, cov = fk.maps('r+')
    cov[z['r'], z['c']] = z['old']
    cov.flush()
    del cov
    print('undone from', stamps[-1])
    if fk.no_v1():
        tiles()


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'scan'
    {'scan': lambda: run(False), 'apply': apply, 'tiles': tiles, 'undo': undo}[cmd]()
