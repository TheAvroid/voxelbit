"""A DESERT PLACE'S FLOOR AS THE DESERT'S (user 2026-11-23, the Sonoran Superstitions' first headless look: short green
grass blades all over the bajada -- "make the ground rocky like the stone on earth.bat"). The engine's desert floor is
cover CLASS 10 (ClipGround::texelAt: sand and bare earth by the photograph's shade, no grass, moss or litter, and a tenth
of it the desert pavement's stones) -- written by the old tahoe_desert_east.py, never by a plain bake. A plain bake's
photo classes (1 forest, 2 meadow, 6 and 7 bare) go through the woods' floor rules (the 11-17 eco floor), which grow
grass on them. Here: every 1, 2, 6 and 7 cell -> 10, its colour bits kept; rock (3), water (5), roads (12) and the rest
as they are. The .vbtile is made again after.

    py -3 desert_floor.py --place superstition [--dry]
    py -3 desert_floor.py --place superstition --undo
Undo: <bake>.desertfloor-undo.npz. Refuses while a game has the map open.
"""
import os
import subprocess
import sys
import time

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P  # noqa: E402

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = P['dir'] + '/bake/%s%d' % (P['prefix'], KM)
TOOLS = os.path.dirname(os.path.abspath(__file__))
UNDO = BAKE + '.desertfloor-undo.npz'
kFrom = (1, 2, 6, 7)
kDesert = 10


def log(s):
    print(time.strftime('[%H:%M:%S] ') + s, flush=True)


def game_running():
    r = subprocess.run(['powershell', '-NoProfile', '-Command',
                        "Get-CimInstance Win32_Process -Filter \"Name='v1.exe'\" | ForEach-Object { $_.CommandLine }"],
                       capture_output=True, text=True)
    name = os.path.basename(BAKE).lower()
    return any(name in ln.lower() for ln in r.stdout.splitlines())


def retile():
    r = subprocess.run([os.path.join(TOOLS, 'vbtiles.exe'), BAKE + '.vbdem', BAKE + '.vbcov', BAKE + '.vbtile.part'],
                       capture_output=True, text=True)
    log('vbtiles exit %d %s' % (r.returncode, (r.stdout.strip().splitlines() or [''])[-1]))
    if r.returncode:
        sys.exit(r.stderr[-2000:])
    os.replace(BAKE + '.vbtile.part', BAKE + '.vbtile')


def run(dry):
    if not dry and game_running():
        sys.exit('desert_floor: the game has this map open -- close it first.')
    if not dry and os.path.exists(UNDO):
        sys.exit('desert_floor: already applied -- --undo first')
    sz = os.path.getsize(BAKE + '.vbcov')
    n = int(round(((sz - 210) / 2) ** 0.5))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r' if dry else 'r+', 210, (2, n, n))
    flat = cov[0].reshape(-1)
    c8 = np.asarray(flat)
    cls = c8 >> 4
    pick = np.isin(cls, kFrom)
    u, k = np.unique(cls, return_counts=True)
    log('classes: ' + ' '.join('%d:%.1f%%' % (a, 100.0 * b / cls.size) for a, b in zip(u, k)))
    log('-> class %d: %.1f%% of the map' % (kDesert, 100.0 * pick.mean()))
    if dry:
        return
    idx = np.nonzero(pick)[0]
    np.savez(UNDO, cells=idx.astype(np.int64), old=c8[idx])
    flat[idx] = (np.uint8(kDesert << 4) | (c8[idx] & 0x0F)).astype(np.uint8)
    cov.flush()
    del cov, flat
    log('written; the tiles again')
    retile()


def undo():
    if game_running():
        sys.exit('desert_floor: the game has this map open -- close it first.')
    with np.load(UNDO) as z:
        cells, old = z['cells'], z['old']
    sz = os.path.getsize(BAKE + '.vbcov')
    n = int(round(((sz - 210) / 2) ** 0.5))
    cov = np.memmap(BAKE + '.vbcov', np.uint8, 'r+', 210, (2, n, n))
    cov[0].reshape(-1)[cells] = old
    cov.flush()
    del cov
    os.rename(UNDO, UNDO + time.strftime('.used-%H%M%S'))
    log('desert_floor: undone (%d cells) -- the tiles again' % len(cells))
    retile()


if __name__ == '__main__':
    if '--undo' in sys.argv:
        undo()
    else:
        run('--dry' in sys.argv)
