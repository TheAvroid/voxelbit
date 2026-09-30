"""vbtrees_thin.py -- thin a lidar crown file, overtopped trees first.

    python tools/vbtrees_thin.py IN.vbtrees OUT.vbtrees KEEP [--seed N]

(2026-09-29, the Congaree swamp: "its very dark on the floor ... less trees
maybe?") A lidar crown list is the WHOLE stand, and the engine draws each crown
with a model picked by height -- at Congaree's 26 m median that is the widest
swamp models, so the drawn canopy closes into a roof the real one does not.

KEEP (0..1) is the share of crowns left. They go in this order:
  1. OVERTOPPED crowns: a taller tree (at least 1.25 x the height) stands
     within its crown radius + 3 m -- suppressed understory under the canopy,
     which adds shade and hides nothing a player would miss;
  2. then evenly (a seeded shuffle) over what is left.
The canopy trees and the stand's own gaps survive, so light reaches the floor
through the gaps the forest really has. Format: see vbtrees_join.py.
"""
import sys

import numpy as np
from scipy.spatial import cKDTree

sys.path.insert(0, __file__.rsplit('/', 1)[0] if '/' in __file__ else '.')
from vbtrees_join import read  # noqa: E402


def main():
    a = sys.argv[1:]
    if len(a) < 3:
        raise SystemExit(__doc__)
    src, out, keep = a[0], a[1], float(a[2])
    seed = int(a[a.index('--seed') + 1]) if '--seed' in a else 7417
    t = np.array(read(src), dtype=np.float32)
    n = len(t)
    x, z, h, r = t[:, 0], t[:, 1], t[:, 2], t[:, 3]
    kd = cKDTree(np.c_[x, z])
    over = np.zeros(n, bool)
    for i, nb in enumerate(kd.query_ball_point(np.c_[x, z], r + 3.0)):
        over[i] = any(h[j] >= 1.25 * h[i] for j in nb if j != i)
    rng = np.random.default_rng(seed)
    order = np.concatenate([rng.permutation(np.where(over)[0]), rng.permutation(np.where(~over)[0])])
    drop = order[:max(0, n - int(round(keep * n)))]
    m = np.ones(n, bool)
    m[drop] = False
    kept = t[m]
    with open(out, 'wb') as f:
        f.write(b'VBTREE1\0')
        f.write(np.int32(len(kept)).tobytes())
        f.write(kept.astype('<f4').tobytes())
    print(f'{src}: {n} crowns, {int(over.sum())} overtopped ({100 * over.mean():.0f}%)')
    print(f'kept {len(kept)} ({100 * len(kept) / n:.0f}%): height p50 {np.median(h):.1f} -> {np.median(kept[:, 2]):.1f} m, '
          f'crowns per ha {n / 3000:.0f} -> {len(kept) / 3000:.0f}')
    print(f'wrote {out}')


if __name__ == '__main__':
    main()
