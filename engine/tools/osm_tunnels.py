"""THE TUNNELS (user 2026-11-14: "theres a tunnel, but its painted. create an actual tunnel through the mountains where the
roads are supposed to go. make this a rule in the terrain generation. detect cave entrances where roads meet and create
tunnels").

OpenStreetMap's drivable roads tagged tunnel (osm_roads.py's classes; its cached <place dir>/osm_roads.json -- no new
download) -> <bake>.vbtunnels beside the .vbtile. Pieces of one tunnel that meet end to end (OSM splits a way at every
tag change) are joined. The roads' asphalt (osm_roads.py) stops at a tunnel's portals -- the tunnel's own way is left out
of it -- so these lines are where the road goes INTO the mountain. The engine (world/app_tunnel.cpp) digs them out of the
ground near you: an arched passage under the hill on a grade between the road outside its two portals, and an open cut
where the hill over it is too thin to be a roof.

    python tools/osm_tunnels.py --place diablo [--km 50]

.vbtunnels: b'VBTUNL1\\0', int32 n; each: int32 points, float32 width (m), float32 height (m, the crown), then points x
(x, z) float32 WORLD metres (x = E - ce, z = cn - N, as .vbroads).
"""
import json
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from places import P

KM = int(sys.argv[sys.argv.index('--km') + 1]) if '--km' in sys.argv else P['km']
BAKE = os.path.join(P['dir'], 'bake', '%s%d' % (P['prefix'], KM))
CACHE = P['dir'] + '/osm_roads.json'
# the road's half width (osm_roads.py's KIND) -> the bore: the carriageway, a shoulder each side, a wall's walkway
KIND = {'motorway': 5.5, 'trunk': 5.0, 'primary': 4.5, 'secondary': 4.0, 'tertiary': 3.25, 'unclassified': 3.0,
        'residential': 3.0, 'living_street': 2.5, 'service': 2.0, 'motorway_link': 3.0, 'trunk_link': 3.0,
        'primary_link': 3.0, 'secondary_link': 3.0, 'tertiary_link': 3.0}


def main():
    from pyproj import Transformer
    if not os.path.exists(CACHE):
        sys.exit('no %s -- run osm_roads.py for %s first' % (CACHE, P['prefix']))
    osm = json.load(open(CACHE, encoding='utf-8'))
    t = Transformer.from_crs('EPSG:4326', 'EPSG:%d' % (26900 + P['zone']), always_xy=True)
    half_w = KM * 500.0
    lines = []
    for wy in osm.get('elements', []):
        tg = wy.get('tags', {})
        h = tg.get('highway')
        if h not in KIND or tg.get('tunnel') in (None, 'no', 'building_passage', 'culvert'):
            continue
        g = wy.get('geometry') or []
        if len(g) < 2:
            continue
        E, N = t.transform([p['lon'] for p in g], [p['lat'] for p in g])
        pts = [(float(e) - P['ce'], P['cn'] - float(n)) for e, n in zip(E, N)]
        if all(abs(x) > half_w or abs(z) > half_w for x, z in pts):
            continue
        try:
            lanes = int(str(tg.get('lanes', '0')).split(';')[0])
        except ValueError:
            lanes = 0
        half = max(KIND[h], 1.8 * lanes + 0.9 if lanes >= 3 else 0.0)
        lines.append(dict(pts=pts, width=2.0 * half + 2.6, name=tg.get('name') or tg.get('ref') or h))
    # one tunnel, one line: join pieces that meet end to end (within 1 m)
    joined = True
    while joined:
        joined = False
        for a in range(len(lines)):
            for b in range(len(lines)):
                if a == b or not lines[a] or not lines[b]:
                    continue
                pa, pb = lines[a]['pts'], lines[b]['pts']
                for ra in (False, True):
                    for rb in (False, True):
                        A = pa[::-1] if ra else pa
                        B = pb[::-1] if rb else pb
                        if math.hypot(A[-1][0] - B[0][0], A[-1][1] - B[0][1]) < 1.0:
                            lines[a]['pts'] = A + B[1:]
                            lines[a]['width'] = max(lines[a]['width'], lines[b]['width'])
                            lines[b] = None
                            joined = True
                            break
                    if joined:
                        break
                if joined:
                    break
            if joined:
                break
    lines = [l for l in lines if l]
    with open(BAKE + '.vbtunnels.part', 'wb') as f:
        f.write(b'VBTUNL1\0')
        f.write(struct.pack('<i', len(lines)))
        for l in lines:
            height = 7.0 if l['width'] >= 10.0 else 6.2   # (the crown: a highway's clearance + the arch)
            f.write(struct.pack('<iff', len(l['pts']), l['width'], height))
            for x, z in l['pts']:
                f.write(struct.pack('<ff', x, z))
    os.replace(BAKE + '.vbtunnels.part', BAKE + '.vbtunnels')
    for l in lines:
        L = sum(math.hypot(l['pts'][i + 1][0] - l['pts'][i][0], l['pts'][i + 1][1] - l['pts'][i][1]) for i in range(len(l['pts']) - 1))
        print('  %-28s %3d points, %5.0f m long, %4.1f m wide, from (%.0f, %.0f) to (%.0f, %.0f)' % (
            l['name'][:28], len(l['pts']), L, l['width'], *l['pts'][0], *l['pts'][-1]))
    print('tunnels: %d -> %s' % (len(lines), BAKE + '.vbtunnels'))


if __name__ == '__main__':
    main()
