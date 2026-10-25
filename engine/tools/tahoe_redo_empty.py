"""THE WINDOWS THAT CAME BACK EMPTY, fetched again from the surveys that really cover them (user 2026-10-24: "the new
land seems really bare?" -- 16 of the 60 km ring's 80 windows, Carson City / Washoe Valley / north of Incline, had
0 points: tahoe100_lidar's gap pick reads a km's survey off the TNM tile inventory, and where that lists nothing it
falls back to B22 (CA_SierraNevada), whose EPT boxes reach over Nevada with no points in them).

    python tools/tahoe_redo_empty.py --km 60

Every window whose lpc2trees.log read 0 points: its outputs cleared, its points fetched from the Nevada and California
fill surveys whose EPT boxes cross it (NV_WestCentralEarthMRI 2020, the Reno-Carson 2017 QL1 -- its QL2 is the same
flight, left out -- and the NoCAL wildfires 2018), and baked as tahoe100_lidar bakes every window. Then run
tools/tahoe_finish.py again for the trees and rocks (the ground is not touched).
"""
import os, sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import tahoe100_lidar as L

# (the Reno-Carson QL2 is NOT the QL1's flight again: it is the wide one -- 90-130 M points a window round Carson City
#  where the QL1, the urban core's, has tens of thousands; leaving it out baked those windows nearly empty again)
PREFER = ('NV_WestCentralEarthMRI_', 'USGS_LPC_NV_Reno_Carson_QL1', 'USGS_LPC_NV_Reno_Carson_QL2', 'USGS_LPC_CA_NoCAL_Wildfires_B1')
# the windows that came back empty from the 60 km run (redo60.log, 2026-10-24), and how dense a redo must be to stand
EMPTY60 = ['win_776_4336', 'win_776_4341', 'win_781_4336', 'win_776_4346', 'win_781_4341', 'win_761_4361', 'win_776_4351',
           'win_771_4356', 'win_781_4346', 'win_766_4361', 'win_776_4356', 'win_781_4351', 'win_771_4361', 'win_781_4356',
           'win_776_4361', 'win_781_4361']
DENSE = 2.0   # all returns a m2
# ...AND THE HOLES IN TAHOE40 ITSELF (the progress map of 10-24: 46 km2 of its east edge -- Kingsbury, Daggett Pass, the
# slopes over Genoa -- with no lidar tree or shrub): those squares' windows, baked here from every survey crossing them;
# tools/tahoe_finish.py lays their records only on tahoe40's empty km (patch40_km)
PATCH40 = ['win_771_4316', 'win_771_4321', 'win_766_4316', 'win_771_4326', 'win_766_4321']
PREFER40 = PREFER + ('NV_USFSR4_', 'CA_SierraNevada_')
# ...AND THE RING'S LAST HOLES (the progress map after the QL2 redo, 10-24: 90 km2 of land still with no tree or shrub --
# north of Incline under Mt Rose, the parts of Carson City's windows the QL1 alone missed): re-baked WHOLE from every
# survey crossing them (the union holds all they had)
HOLES60 = ['win_766_4356', 'win_776_4341', 'win_776_4336', 'win_756_4361', 'win_756_4356', 'win_776_4331', 'win_761_4356',
           'win_781_4326']


def empty(i, j):
    """0 points -- or, one of the 60 km run's empty windows, still thinner than DENSE (a redo without the QL2)."""
    p = os.path.join(L.WORK, 'win_%d_%d' % (i, j), 'lpc2trees.log')
    if not os.path.exists(p):
        return False
    for line in open(p, errors='replace'):
        if line.startswith('points'):
            if line.split()[1] == '0.000':
                return True
            dens = float(line.split('(')[1].split()[0])
            return 'win_%d_%d' % (i, j) in EMPTY60 and dens < DENSE
    return False


def main():
    res = L.ept_resources()
    patch = '--patch40' in sys.argv or '--holes' in sys.argv
    if '--holes' in sys.argv:   # (python tools/tahoe_redo_empty.py --km 60 --holes)
        todo = [(i, j, ce, cn) for i, j, ce, cn in L.windows() if 'win_%d_%d' % (i, j) in HOLES60]
    elif patch:   # (python tools/tahoe_redo_empty.py --km 60 --patch40: tahoe40's own holes)
        todo = [(i, j, ce, cn) for i, j, ce, cn in L.windows() if 'win_%d_%d' % (i, j) in PATCH40 and
                not os.path.exists(os.path.join(L.WORK, 'win_%d_%d' % (i, j), 'trees.vbtrees'))]
    else:
        todo = [(i, j, ce, cn) for i, j, ce, cn in L.windows() if not L.inner(ce, cn) and empty(i, j)]
    print('%d empty windows: %s' % (len(todo), ' '.join('win_%d_%d' % (i, j) for i, j, ce, cn in todo)), flush=True)
    for i, j, ce, cn in todo:
        _, (lo0, lo1, la0, la1) = L.window_box(ce, cn)
        names = sorted(n for n, (url, x0, x1, y0, y1) in res.items()
                       if n.startswith(PREFER40 if patch else PREFER) and x1 > lo0 and x0 < lo1 and y1 > la0 and y0 < la1)
        wd = os.path.join(L.WORK, 'win_%d_%d' % (i, j))
        for f in ('las.done', 'trees.vbtrees', 'shrubs.vbtrees', 'rocks.vbrock', 'surface.npz'):
            if os.path.exists(os.path.join(wd, f)):
                os.remove(os.path.join(wd, f))
        # every one a FILL survey (no B22 here): lpc2trees reads all of them as the window's points
        L.ept_surveys = lambda ce_, cn_, res_, gp_, names=names: [(n, True) for n in names]
        print('win_%d_%d: %s' % (i, j, ', '.join(names) or 'NO SURVEY'), flush=True)
        las = L.ept_prepare(i, j, ce, cn, res, {})
        ok = las and L.bake_window_ept(i, j, ce, cn, las)
        print('win_%d_%d %s' % (i, j, 'baked' if ok else 'FAILED'), flush=True)
    print('redo done', flush=True)


if __name__ == '__main__':
    main()
