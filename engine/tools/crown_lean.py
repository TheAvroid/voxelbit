"""WHICH WAY EACH CROWN OPENS, FROM THE LIDAR (user 2026-11-27 night: "do all 5" -- #3, the crown's own shape from the
lidar): a conifer's crown grows out over the gap beside it and is pinched where a neighbour stands (phototropism, crown
shyness); the game's model is turned in quarter steps (World::TreeSlot::turn), which was a hash of the trunk's position.
Now the turn puts the model's fuller side toward the crown's open side.

    py -3 tools/crown_lean.py [--place diablo] [--km 100]

For every block tree (bake/<prefix><km>.vbtrees) in a lidar window with a surface.npz (1 m highest return over the ground):
the surface sampled round the trunk at 1.0 and 1.5 crown radii (at least 2 m), in 4 directions (+x east, +z south, -x,
-z), each the mean of 3 rays at -30, 0, +30 degrees -- 24 samples. The open side is the lowest; its strength is
(mean of all - lowest) / the tree's height. Under 0.12 the crown is called even (0). Writes
"VBLEAN1\\0", int32 n, then uint8 a record: 0 even / no lidar, 1 + d (d 0 +x, 1 +z, 2 -x, 3 -z), in the file's record order
-> <vbtrees>.lean (TreeStream::load reads it into Rec::lean).
"""
import os, struct, sys
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P, NAME

CORE, PAD = 5000, 100
MIN_STRENGTH = 0.12


def arg(name, default=None):
    return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else default


def main():
    km = int(arg('--km', 100))
    W = km * 1000
    E0, N1 = float(P['ce']) - W / 2, float(P['cn']) + W / 2
    path = os.path.join(P['dir'], 'bake', '%s%d.vbtrees' % (P['prefix'], km))
    n = struct.unpack('<i', open(path, 'rb').read(12)[8:12])[0]
    rec = np.memmap(path, np.float32, 'r', offset=12, shape=(n, 4))
    out = np.zeros(n, np.uint8)
    # the records by window, once (the file is in window order, but not only: the merge appended)
    win = np.empty(n, np.int32)
    step = 8_000_000
    for a in range(0, n, step):
        q = np.asarray(rec[a:a + step])
        wi = np.clip(np.floor(q[:, 0] / CORE).astype(np.int32), 0, W // CORE - 1)
        wj = np.clip(np.floor(q[:, 1] / CORE).astype(np.int32), 0, W // CORE - 1)
        win[a:a + len(q)] = wj * (W // CORE) + wi
    order = np.argsort(win, kind='stable')
    bounds = np.searchsorted(win[order], np.arange(W // CORE * (W // CORE) + 1))
    ang = np.radians([-30.0, 0.0, 30.0])
    dirs = [(1.0, 0.0), (0.0, 1.0), (-1.0, 0.0), (0.0, -1.0)]
    done = lean = 0
    T = os.path.join(P['dir'], 'trees')
    for w in range(W // CORE * (W // CORE)):
        idx = order[bounds[w]:bounds[w + 1]]
        if not len(idx):
            continue
        i, j = w % (W // CORE), w // (W // CORE)
        ce, cn = int(E0 + i * CORE), int(N1 - j * CORE)
        sp = os.path.join(T, 'win_%d_%d' % (ce // 1000, cn // 1000), 'surface.npz')
        if not os.path.exists(sp):
            continue
        surf = np.load(sp)['h'].astype(np.float32) / 10.0
        q = np.asarray(rec[np.sort(idx)])
        idx = np.sort(idx)
        x = q[:, 0] - i * CORE + PAD   # the window's surface cell (x east, z south from its NW corner)
        z = q[:, 1] - j * CORE + PAD
        h, r = q[:, 2], np.maximum(q[:, 3], 2.0)
        side = np.zeros((len(q), 4), np.float32)
        for d, (dx, dz) in enumerate(dirs):
            acc = np.zeros(len(q), np.float32)
            for f in (1.0, 1.5):
                for a in ang:
                    ca, sa = np.cos(a), np.sin(a)
                    ux, uz = dx * ca - dz * sa, dx * sa + dz * ca
                    cx = np.clip((x + ux * r * f).astype(np.int32), 0, surf.shape[1] - 1)
                    cz = np.clip((z + uz * r * f).astype(np.int32), 0, surf.shape[0] - 1)
                    acc += surf[cz, cx]
            side[:, d] = acc / 6.0
        lo = side.argmin(1)
        strength = (side.mean(1) - side.min(1)) / np.maximum(h, 1.0)
        ok = (strength >= MIN_STRENGTH) & (h >= 5.0)
        out[idx[ok]] = (1 + lo[ok]).astype(np.uint8)
        done += len(q)
        lean += int(ok.sum())
        if w % 20 == 0:
            print('  window %d/%d: %d crowns, %d lean (%.0f%%)' % (w, W // CORE * (W // CORE), done, lean, 100.0 * lean / max(done, 1)), flush=True)
    dst = path + '.lean'
    with open(dst + '.part', 'wb') as f:
        f.write(b'VBLEAN1\0')
        f.write(struct.pack('<i', n))
        f.write(out.tobytes())
    os.replace(dst + '.part', dst)
    print('%s: %d crowns read, %d lean to a side (%.0f%%), by side %s -> %s' % (
        NAME, done, lean, 100.0 * lean / max(done, 1), np.bincount(out, minlength=5).tolist(), dst), flush=True)


if __name__ == '__main__':
    main()
