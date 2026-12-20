"""THE DNR LIDAR TREES OUT AGAIN (user 2026-12-01: "I want you to remove the trees you added with the bake").

tools/dnr_splice.py (2026-11-30) took the canopy model's (Meta's) trees out where the WA DNR survey had returns, and put
its 15.0 M lidar crowns in. This undoes the TREES only (shrubs, boulders, outcrops and moss stay): every tree now in that
same cover (dnr_splice.cover_grid -- the same surface.npz files, so the same cells) goes, and bake/dia100.metatrees' crowns
there come back, through the bake's filters again (no tree on water / beach sand / road, none on or by a house --
dnr_splice.ok_ground, on today's cover). The lean file follows (0 = even for the Meta crowns, as they had).
Old files kept as <file>.before-treerevert (hard links). Refuses while the game runs.

    python tools/dnr_trees_revert.py [--dry]"""
import os, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import dnr_splice as S   # (its argv / log set up on import; nothing runs)

DRY = '--dry' in sys.argv[1:] or '--dry' in sys.argv


def main():
    if S.game_running():
        sys.exit('the game is running -- close it first')
    S.log('trees revert: start%s' % (' (DRY)' if DRY else ''))
    cov, _ = S.cover_grid(S.dnr_windows())
    magic, live, tail = S.load(S.LIVE + '.vbtrees', 4)
    _, meta, _ = S.load(S.LIVE + '.metatrees', 4)
    out = S.in_grid(cov, live[:, 0], live[:, 1])
    back = meta[S.in_grid(cov, meta[:, 0], meta[:, 1])]
    k0 = len(back)
    back = back[S.ok_ground(back[:, 0].astype(np.float64), back[:, 1].astype(np.float64))]
    S.log('  .vbtrees: live %d, %d lidar crowns in the DNR cover out; canopy model %d there, %d on water / sand / road / '
          'houses dropped -> %d back' % (len(live), int(out.sum()), k0, k0 - len(back), len(back)))
    if out.sum() < 10_000_000 or len(back) < 5_000_000:
        S.stop('counts look wrong (%d out, %d back)' % (int(out.sum()), len(back)))
    allr = np.concatenate([live[~out], back])
    lb = open(S.LIVE + '.vbtrees.lean', 'rb').read()
    n = struct.unpack('<i', lb[8:12])[0]
    if n != len(live):
        S.stop('.lean holds %d records, .vbtrees %d' % (n, len(live)))
    la = np.frombuffer(lb[12:12 + n], np.uint8)
    S.log('  -> %d trees (was %d)' % (len(allr), len(live)))
    if DRY:
        return
    S.save(S.LIVE + '.vbtrees.part', magic, allr, tail)
    with open(S.LIVE + '.vbtrees.lean.part', 'wb') as f:
        f.write(lb[:8] + struct.pack('<i', len(allr)) + la[~out].tobytes() + bytes(len(back)))
    if S.game_running():
        S.stop('the game started meanwhile -- parts left as *.part')
    for ext in ('.vbtrees', '.vbtrees.lean'):
        p = S.LIVE + ext
        if not os.path.exists(p + '.before-treerevert'):
            os.link(p, p + '.before-treerevert')
        os.replace(p + '.part', p)
    S.log('trees revert: DONE -- the canopy model\'s trees back in the DNR windows; old files *.before-treerevert')


if __name__ == '__main__':
    main()
