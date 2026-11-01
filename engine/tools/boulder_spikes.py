"""THE SPIKES OUT OF THE BOULDERS (user 2026-10-31: "remove these spike artifacts in the terrain" -- grey cones 3-6 m tall
standing in the meadows and among the trees).

A lidar "rock" no wider than a trunk and taller than it is wide is a snag or a stump the survey read as stone (tools/lpc2veg
keeps hard solid returns not under a crown -- a dead tree has no crown); rock2boulders made a boulder of it, and the
engine stretched one of its grown stones to that footprint and height: a spike. Here every boulder TALLER THAN 1.5 x ITS
WIDTH (and over 1.2 m) is either
  * dropped -- under 1 m2 of footprint: a trunk alone, nothing of a rock under it, or
  * squashed to 1.2 x its width (its mean top kept under that) -- a real rock with the snag on it.

    py -3 tools/boulder_spikes.py IN.vbboulders OUT.vbboulders

Writes a NEW file (the map's .vbboulders are hard links shared between maps: replace the one map's link with it).
"""
import sys

import numpy as np

DT = np.dtype([('x', '<f4'), ('z', '<f4'), ('len', '<f4'), ('wid', '<f4'), ('yaw', '<f4'), ('hMax', '<f4'), ('hMean', '<f4'),
               ('area', '<f4')])


def main():
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, 'rb') as f:
        head = f.read(12)
    assert head[:8] == b'VBBOULD1', 'not a VBBOULD1'
    b = np.memmap(src, dtype=DT, mode='r', offset=12)
    out = np.array(b)
    h, w, a = out['hMax'], out['wid'], out['area']
    spike = (h > 1.2) & (h > 1.5 * w)
    drop = spike & (a < 1.0)
    squash = spike & ~drop
    cap = np.maximum(0.6, 1.2 * w[squash])
    out['hMax'][squash] = np.minimum(h[squash], cap)
    out['hMean'][squash] = np.minimum(out['hMean'][squash], out['hMax'][squash])
    keep = out[~drop]
    with open(dst, 'wb') as f:
        f.write(b'VBBOULD1')
        f.write(np.int32(len(keep)).tobytes())
        keep.tofile(f)
    print('%d boulders: %d spikes -- %d dropped (trunks), %d squashed; %d left' % (len(out), spike.sum(), drop.sum(),
                                                                                    squash.sum(), len(keep)))


if __name__ == '__main__':
    main()
