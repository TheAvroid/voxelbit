"""The Tahoe build's progress as rows (for the Tahoe Build Progress board).

    python tools/tahoe_progress.py OUT.json

Each row: {step, done, total, unit, state, note} -- counted from the disk: tiles downloaded
whole, windows baked (trees, shrubs and rocks written), what is installed in the game.
"""
import json, os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tahoe_lidar as t  # noqa: E402

SECTION = [(2, 6), (3, 6), (2, 7), (3, 7)]


def main():
    idx = t.tile_index()
    have = {k for k, v in idx.items() if t.have(v)}
    ca = [k for k, v in idx.items() if v[1] == 'CA_SierraNevada_B22']
    nv = [k for k, v in idx.items() if v[1] != 'CA_SierraNevada_B22']
    sec_tiles, baked, sec_baked = set(), 0, 0
    for i, j, ce, cn in t.windows():
        wd = os.path.join(t.WORK, 'win_%d_%d' % (i, j))
        done = all(os.path.exists(os.path.join(wd, f)) for f in ('trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock'))
        baked += done
        if (i, j) in SECTION:
            sec_tiles.update(t.need(idx, ce, cn))
            sec_baked += done
    sec_have = len(sec_tiles & have)
    a = t.ASSETS + '/tahoe40.'
    inst = [os.path.exists(a + e) and os.path.getsize(a + e) > 16 for e in ('vbtrees', 'vbshrubs', 'vbrocks')]

    def row(step, done, total, unit, note):
        state = 'done' if done >= total else ('running' if done > 0 else 'waiting')
        return {'step': step, 'done': done, 'total': total, 'unit': unit, 'state': state, 'note': note}

    rows = [
        row('Emerald Bay section: lidar tiles', sec_have, len(sec_tiles), 'tiles', '10 x 10 km round the spawn, fetched first'),
        row('Emerald Bay section: windows baked', sec_baked, len(SECTION), 'windows', 'trees, shrubs and boulders, 5 km a window'),
        row('Installed in the game', sum(inst), 3, 'layers', 'trees, shrubs, boulders (picked up on the next launch)'),
        row('Ground, photo and lake bed', 1, 1, 'bake', '40 x 40 km at 1 m, NAIP 2022, USGS 1998 lake bed'),
        row('California lidar (whole block)', len([k for k in ca if k in have]), len(ca), 'tiles', 'CA_SierraNevada_B22, lake-only tiles skipped'),
        row('Nevada lidar (east shore)', len([k for k in nv if k in have]), len(nv), 'tiles', 'NV_USFSR4_D23, the Carson Range'),
        row('Whole block: windows baked', baked, t.NW * t.NW, 'windows', 'all of Tahoe, as the tiles arrive'),
    ]
    out = {'rows': rows, 'asOf': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}
    json.dump(out, open(sys.argv[1], 'w'), indent=1)
    for r in rows:
        print('%-38s %5d / %-5d %s' % (r['step'], r['done'], r['total'], r['state']))


if __name__ == '__main__':
    main()
