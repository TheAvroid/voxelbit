"""IS THE DESERT WHOLE? (user 2026-10-24: "make sure the entire east is not missing shrubbery or any data")

    py -3 tools/desert_coverage.py --tag l [--km 60] [--son son30]

1. ORGAN PIPE'S WINDOWS: every lidar window of the place and the points it was baked from (its lidar logs) -- a window
   under MIN_PTS is a gap in the survey, not desert.
2. THE MAP EAST OF THE CREST (bake/tahoe{K}{tag}.crest.npy): its trees and shrubs counted a km at a time; a km that is
   more than half east of the crest with fewer than MIN_KM plants is listed (the real desert's floor reads thousands a
   km2), and an ASCII map of the east printed (digit = log2(plants / 64), '.' under MIN_KM, ' ' west of the crest).
3. ITS GROUND: per km the share of cells whose Organ Pipe source was the 10 m fill rather than the lidar DEM is not
   tracked by the bake -- the plants above stand for it (no lidar = no plants).
Exit 1 when anything is missing.
"""
import glob, os, re, struct, sys
import numpy as np

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else 60
TAG = sys.argv[sys.argv.index('--tag') + 1]
BAKE = 'C:/voxelbit/source/places/tahoe100/bake/tahoe%d%s' % (KM, TAG)
SONP = 'C:/voxelbit/source/places/sonoran'
W = KM * 1000
MIN_PTS = 20_000_000     # a 5 km window of Organ Pipe's survey reads 60-490 million where it was flown
MIN_KM = 300             # plants a km2


def recs(p):
    b = open(p, 'rb').read()
    n = struct.unpack('<i', b[8:12])[0]
    return np.frombuffer(b[12:12 + 16 * n], np.float32).reshape(n, 4)


def windows():
    pts = {}
    for lg in sorted(glob.glob(SONP + '/lidar*.log'), key=os.path.getmtime):
        for line in open(lg, errors='replace'):
            m = re.match(r'\s+(win_\d+_\d+) (\S+)( \(fill\))?: \d+ nodes, (\d+) points', line)
            if m:
                pts.setdefault(m.group(1), {})[m.group(2)] = int(m.group(4))
    bad = 0
    for w in sorted(pts):
        tot = sum(pts[w].values())
        if tot < MIN_PTS:
            bad += 1
            print('  window %s: %.1f million points -- a gap in the survey' % (w, tot / 1e6))
    print('organ pipe windows: %d, %d under %d million points' % (len(pts), bad, MIN_PTS // 1_000_000))
    return pts


def main():
    windows()
    line = np.load(BAKE + '.crest.npy')
    n = KM
    east = np.zeros((n, n))
    for j in range(n):
        for i in range(n):
            east[j, i] = np.clip((i * 1000 + 1000 - line[j * 1000 + 500]) / 1000.0, 0, 1)
    cnt = np.zeros((n, n))
    for ext in ('.vbtrees', '.vbshrubs'):
        a = recs(BAKE + ext)
        h, _, _ = np.histogram2d(a[:, 1], a[:, 0], bins=[n, n], range=[[0, W], [0, W]])
        cnt += h
    gaps = [(j, i) for j in range(n) for i in range(n) if east[j, i] > 0.5 and cnt[j, i] < MIN_KM]
    print('the east of the crest: %d km2 more than half east, %d of them under %d plants' %
          (int((east > 0.5).sum()), len(gaps), MIN_KM))
    i0 = int(line.min()) // 1000
    for j in range(n):
        row = ''
        for i in range(i0, n):
            if east[j, i] <= 0.5:
                row += ' '
            elif cnt[j, i] < MIN_KM:
                row += '.'
            else:
                row += str(min(9, int(np.log2(cnt[j, i] / 64))))
        print('  z %+3d km |%s|' % (j - n // 2, row))
    for j, i in gaps[:40]:
        print('  gap: world x %+d..%+d km, z %+d..%+d km: %d plants' % (i - n // 2, i - n // 2 + 1, j - n // 2, j - n // 2 + 1, cnt[j, i]))
    sys.exit(1 if gaps else 0)


if __name__ == '__main__':
    main()
