"""THE BOAT (user 2026-11-15: "a boat with a wake" -> "let me type /boat to spawn the player in a boat... similar to how
/car and /plane works"): a 5.6 m runabout built voxel by voxel at 10 cm -- a V hull that rises to its bow, a closed foredeck,
a windscreen frame, an open cockpit with two bench seats and a wheel, an outboard on the transom. Red sides, a white
stripe and gunwale, white deck, teak floor. Made here, not voxelized from someone's mesh: nothing to credit.

    py -3 tools/boat_vox.py   ->  game/assets/vehicles/boat_body.vox + boat.vehicle

The .vox is MagicaVoxel's: x across (+ the right), y along (0 the bow, + toward the stern -- as car_body.vox), z up.
"""
import os, struct

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'game', 'assets', 'vehicles')
LEN, BEAM = 56, 22          # voxels
SX, SY, SZ = BEAM + 2, LEN + 6, 15
PAL = {
    'keel': (70, 22, 22), 'red': (178, 28, 30), 'stripe': (236, 236, 232), 'white': (240, 240, 236),
    'deck': (228, 226, 218), 'teak': (124, 84, 50), 'seat': (214, 210, 200), 'frame': (52, 54, 58),
    'black': (22, 22, 24), 'motor': (40, 42, 46), 'cowl': (200, 200, 204), 'chrome': (170, 174, 180),
}
IDX = {k: i + 1 for i, k in enumerate(PAL)}
vox = {}


def put(x, y, z, c):
    if 0 <= x < SX and 0 <= y < SY and 0 <= z < SZ:
        vox[(x, y, z)] = IDX[c]


def half_w(y):
    """the hull's half beam at y (voxels): a pointed bow, full from a third of the way back"""
    if y < 20:
        return max(0.6, (BEAM / 2) * (y / 20.0) ** 0.6)
    return BEAM / 2 - (0.6 if y > LEN - 3 else 0.0)


CX = SX / 2.0 - 0.5      # the keel's x
KEEL = 2                 # the keel's z (the outboard's leg hangs below it)
GUN = 9                  # the gunwale's top z
for y in range(LEN):
    w = half_w(y)
    rise = max(0.0, (14 - y) / 14.0) ** 1.6 * 5.0   # the bottom sweeps up to the bow
    for x in range(SX):
        ax = abs(x - CX)
        if ax > w:
            continue
        bottom = KEEL + rise + 2.6 * (ax / max(w, 1.0))   # the V
        for z in range(int(bottom), GUN + 1):
            side = ax > w - 1.2                  # the shell's skin
            cockpit = 17 <= y <= LEN - 4 and not side and z >= 4
            if cockpit and z > 4:
                continue                         # open above the floor
            if z <= 3:
                c = 'keel'
            elif z == GUN:
                c = 'white'                      # the gunwale
            elif z == GUN - 2:
                c = 'stripe'
            elif side or y >= LEN - 3:
                c = 'red'
            else:
                c = 'teak' if cockpit else 'deck'
            if y < 17 and z == GUN and not side:
                c = 'deck'                       # the foredeck's top
            put(x, y, z, c)
    # the transom: closed at the stern
    if y == LEN - 1:
        for x in range(SX):
            if abs(x - CX) <= w:
                for z in range(KEEL + 2, GUN + 1):
                    put(x, y, z, 'red' if z < GUN else 'white')

# THE WINDSCREEN'S FRAME (the glass left out, as the cars'): a raked bar across, posts at the ends and the middle
for x in range(SX):
    ax = abs(x - CX)
    if ax <= half_w(19) - 0.5:
        put(x, 19, GUN + 3, 'frame')
        put(x, 18, GUN + 1, 'frame')
        if ax > half_w(19) - 1.6 or abs(ax) < 0.6:
            put(x, 19, GUN + 1, 'frame'), put(x, 19, GUN + 2, 'frame')
# THE BENCHES: the helm seat forward, a full bench aft
for y0, y1, xs in ((27, 30, [(-9, -2), (2, 9)]), (41, 45, [(-9, 9)])):
    for y in range(y0, y1 + 1):
        for a, b in xs:
            for x in range(int(CX) + a, int(CX) + b + 1):
                for z in range(5, 7):
                    put(x, y, z, 'seat')
            if y == y1:
                for x in range(int(CX) + a, int(CX) + b + 1):
                    put(x, y, 7, 'seat'), put(x, y, 8, 'seat')
# THE HELM: a console on the right with the wheel
for y in range(21, 24):
    for x in range(int(CX) + 3, int(CX) + 9):
        for z in range(5, 9):
            put(x, y, z, 'deck')
for d in (-1, 0, 1):
    put(int(CX) + 6 + d, 24, 9, 'black'), put(int(CX) + 6, 24, 9 + d, 'black')
put(int(CX) + 6, 24, 9, 'chrome')
# THE OUTBOARD on the transom: its cowl, its leg down past the keel, the propeller's hub
for y in range(LEN, LEN + 4):
    for x in range(int(CX) - 2, int(CX) + 3):
        for z in range(8, 13):
            put(x, y, z, 'cowl' if z >= 11 else 'motor')
for y in range(LEN + 1, LEN + 3):
    for z in range(0, 8):
        put(int(CX), y, z, 'motor'), put(int(CX) + 1, y, z, 'motor')
for d in (-2, -1, 0, 1, 2):
    put(int(CX) + (1 if d > 0 else 0) + d, LEN + 3, 1, 'black')
# a bow cleat and the rails' chrome
put(int(CX), 2, GUN, 'chrome')
for y in range(6, 18, 2):
    for s in (-1, 1):
        x = int(round(CX + s * (half_w(y) - 1.0)))
        put(x, y, GUN + 1, 'chrome')


def chunk(cid, body, kids=b''):
    return cid + struct.pack('<ii', len(body), len(kids)) + body + kids


xyzi = struct.pack('<i', len(vox)) + b''.join(struct.pack('<BBBB', x, y, z, c) for (x, y, z), c in sorted(vox.items()))
rgba = bytearray()
for i in range(256):
    k = [k for k, v in IDX.items() if v == i + 1]
    r, g, b = PAL[k[0]] if k else (0, 0, 0)
    rgba += struct.pack('<BBBB', r, g, b, 255)
kids = chunk(b'SIZE', struct.pack('<iii', SX, SY, SZ)) + chunk(b'XYZI', xyzi) + chunk(b'RGBA', bytes(rgba))
data = b'VOX ' + struct.pack('<i', 150) + chunk(b'MAIN', b'', kids)
os.makedirs(OUT, exist_ok=True)
open(os.path.join(OUT, 'boat_body.vox'), 'wb').write(data)
# its waterline: about 3 voxels over the keel at rest -- the body's middle (SZ / 2) that far over the water
mid = SZ / 2.0
water_z = KEEL + 3.0
open(os.path.join(OUT, 'boat.vehicle'), 'w').write(
    '# written by tools/boat_vox.py -- read by ForestApp::readVehicle (player/app_car.cpp)\n'
    '# lengths in VOXELS (10 cm) unless the key says _m; along + = toward the stern\n'
    'kind boat\n'
    'body game/assets/vehicles/boat_body.vox\n'
    'bodyup %.2f\n'
    '# accel top brake reverse-accel reverse-top (m/s^2, m/s): ~30 knots flat out\n'
    'drive_m 4.50 16.00 5.00 2.00 3.50\n'
    '# rudder: the most it turns (rad), the speed it fades by, the sideways grip (m/s^2)\n'
    'steer 0.60 14.00 7.00\n'
    'box_m %.2f %.2f 0.70\n'
    'cam_m 9.00 3.20\n'
    'reach_m 6.0\n'
    'spin_dps 35\n' % (mid - water_z, LEN * 0.05, BEAM * 0.05))
print('boat_body.vox: %d x %d x %d, %d voxels' % (SX, SY, SZ, len(vox)))
