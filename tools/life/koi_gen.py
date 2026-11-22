"""koi_gen.py -- A KOI, GROWN (user 2026-11-22: "can you create me a koi fish and take a png of it" + "make it similar size
to the cod and salmon"). A kohaku -- pearl white, the red (hi) cap on the head and red saddles down the back, white fins --
at the cod's and salmon's size (about 1 m nose to tail fin, 3 voxels across and 3 deep at its widest), sampled at 10 cm
voxel centres the way ai/fishgen.h grows its fish: a torpedo body with a round head, a dorsal fin along the back, small
pectorals, a forked tail; a 16-frame swim (a wave running tailward, growing as u^1.6), the eyes held in one place.

  python koi_gen.py [OUT_DIR]        (default game/assets/life/koi_hq: swim/ and idle/ NN.vox + clips.json)
"""
import json, math, os, struct, sys

V = 0.1                      # 10 cm voxels
BODY, TAIL = 0.80, 0.22      # metres: nose to the tail's root, and the tail fin past it
# (0.95 / 0.17 tried 2026-11-22 -- "make the body longer... the tail is too long now" -- then "go back a change")
HALF_W, HALF_D = 0.135, 0.175  # half width / half depth at the widest (3 across, 3-4 deep -- the cod's bulk)
# (a CARVED cut -- axis between voxel rows, HALF 0.11/0.15, thin parts on one column -- was tried 2026-11-22 and taken back:
#  "go back again")
AMP = 0.11                   # the stroke's sweep, of the body length
FRAMES = 16

# THE PALETTE (index 1..): shades so the body is not flat
PAL = [
    (244, 242, 236), (232, 229, 221), (218, 214, 205),   # 1-3 pearl white, light to the belly's shadow
    (222, 58, 34), (204, 46, 28), (186, 36, 24),         # 4-6 hi red, bright to deep
    (246, 238, 232), (236, 222, 214),                     # 7-8 the fins, white with a blush
    (16, 14, 14),                                         # 9 the eye
    (232, 150, 120),                                      # 10 the lips
]

def profile(u):
    """the body's girth along it, 0 at the nose to 1 at the widest (u ~ 0.3), down to the peduncle"""
    if u <= 0.0: return 0.0
    if u < 0.3: return math.sqrt(u / 0.3) * (0.75 + 0.25 * u / 0.3)
    t = (u - 0.3) / 0.7
    return 0.38 + 0.62 * math.cos(t * math.pi * 0.5) ** 0.9

def hashf(x, y, z, s=0):
    h = (x * 73856093) ^ (y * 19349663) ^ (z * 83492791) ^ (s * 2654435761)
    h &= 0xffffffff; h ^= h >> 13; h = (h * 0x5bd1e995) & 0xffffffff; h ^= h >> 15
    return (h & 0xffffff) / float(0x1000000)

def red_at(u, side, top):
    """the kohaku's pattern: the cap on the head, then two saddles down the back, reaching down the flanks"""
    # side: -1..1 across, top: -1..1 down/up (where on the cross-section)
    if 0.06 <= u <= 0.22 and top > -0.1 and abs(side) < 0.95: return True          # the head's cap
    if 0.34 <= u <= 0.56 and top > -0.35 + 0.25 * math.sin(u * 30.0): return True  # the first saddle, down the sides
    # THE BACK HALF, RED DOWN ITS SIDES (user 2026-11-22: "add some more orange at the backside of the koi... theres too much
    # white" -- the second saddle was a strip over the top, 0.66-0.82): from 0.60 to the tail's root, over the back and down
    # the flanks to below the middle, a white notch left between it and the first saddle; the belly stays white
    # (...WITH WHITE BACK ON ITS TOP -- user 2026-11-22: "now add more white towards the top backside": a white window over
    #  the back from 0.70 to 0.92, the red kept down the flanks round it)
    if 0.70 <= u <= 0.92 and top > 0.35: return False
    if 0.60 <= u <= 1.0 and top > -0.55 + 0.2 * math.sin(u * 23.0): return True
    return False

def frame(f):
    ph = 2.0 * math.pi * f / FRAMES
    sweep = AMP * BODY * 1.6
    SX = 2 * int(math.ceil((HALF_W + sweep) / V)) + 1
    SY = int(math.ceil((BODY + TAIL + 0.1) / V))
    SZ = 7
    cx = 0.5 * SX * V                # the axis on a voxel centre
    y0 = 0.05
    zA = 3.5 * V                     # the axis on a voxel centre, room for the fins below and above
    def bend(u):
        uu = min(max(u, 0.0), 1.0 + TAIL / BODY)
        return AMP * BODY * min(uu, 1.3) ** 1.6 * math.sin(ph - 2.0 * math.pi * 0.9 * uu)
    vox = {}
    def put(x, y, z, c, over=True):
        if 0 <= x < SX and 0 <= y < SY and 0 <= z < SZ and (over or (x, y, z) not in vox): vox[(x, y, z)] = c
    for z in range(SZ):
        for y in range(SY):
            for x in range(SX):
                px, py, pz = (x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V
                u = (py - y0) / BODY
                if u < 0.0: continue
                dx, dz = px - (cx + bend(u)), pz - zA
                h = hashf(x, y, z, f // 4)
                if u <= 1.0:
                    p = profile(u)
                    hw, hd = HALF_W * p + 0.03, HALF_D * p + 0.03
                    if (dx / hw) ** 2 + (dz / hd) ** 2 <= 1.0:
                        side, top = dx / hw, dz / hd
                        if red_at(u, side, top):
                            c = 4 if top > 0.4 else (5 if top > -0.2 else 6)
                            if h < 0.12: c = min(6, c + 1)
                        else:
                            c = 1 if top > 0.3 else (2 if top > -0.4 else 3)
                            if h < 0.10: c = min(3, c + 1)
                        if u < 0.05: c = 4 if top > 0.4 else (5 if top > -0.2 else 6)   # the nose: the hi red, shaded as the rest (user 2026-11-22: "too light on the nose" -- it was a peach)
                        vox[(x, y, z)] = c
                        continue
                    # THE DORSAL FIN: along the back from u 0.34 to 0.72, one voxel thick, a low sail
                    if 0.34 <= u <= 0.72 and abs(dx) <= 0.55 * V and hd < dz <= hd + 0.14 * math.sin(math.pi * (u - 0.34) / 0.38) + 0.03:
                        vox[(x, y, z)] = 7 if dz < hd + 0.06 else 8
                        continue
                    # THE PECTORALS: a small paddle each side, low behind the head
                    if 0.20 <= u <= 0.32 and -hd * 0.9 <= dz <= -hd * 0.2 and hw < abs(dx) <= hw + 0.09:
                        vox[(x, y, z)] = 8
                        continue
                else:
                    # THE TAIL: a fan widening to a fork, one voxel thick
                    t = (u - 1.0) * BODY / TAIL
                    if t <= 1.0 and abs(dx) <= 0.55 * V:
                        spread = 0.07 + 0.21 * t
                        notch = 0.12 * max(0.0, t - 0.55) / 0.45
                        if notch <= abs(dz) <= spread:
                            # (its root red too, running on from the back; the fan white with a blush)
                            vox[(x, y, z)] = 5 if t < 0.3 else (7 if t < 0.6 else 8)
    # THE SPINE, so the thin peduncle never breaks
    yy = 0.02
    while yy <= BODY + 0.5 * TAIL:
        u = yy / BODY
        x = int(math.floor((cx + bend(u)) / V)); y = int(math.floor((y0 + yy) / V)); z = int(math.floor(zA / V))
        if (x, y, z) not in vox: put(x, y, z, 5 if u < 0.08 else (2 if u <= 1.0 else 7))   # (the nose's tip red, as the lips)
        yy += 0.5 * V
    # THE EYES: one a side on the head's outer columns, a row and a height that never move
    ey = int(math.floor((y0 + 0.2 * BODY) / V)); ez = int(math.floor(zA / V))
    row = [x for (x, y, z) in vox if y == ey and z == ez]
    if row:
        put(min(row), ey, ez, 9); put(max(row), ey, ez, 9)
    return (SX, SY, SZ), vox

def save(path, size, vox):
    sx, sy, sz = size
    items = sorted(vox.items())
    size_c = b'SIZE' + struct.pack('<ii', 12, 0) + struct.pack('<iii', sx, sy, sz)
    xyzi_body = struct.pack('<i', len(items)) + b''.join(bytes((x, y, z, c)) for (x, y, z), c in items)
    xyzi_c = b'XYZI' + struct.pack('<ii', len(xyzi_body), 0) + xyzi_body
    pal = b''.join(bytes((r, g, b, 255)) for r, g, b in PAL) + b'\x00\x00\x00\xff' * (256 - len(PAL))
    rgba_c = b'RGBA' + struct.pack('<ii', 1024, 0) + pal
    kids = size_c + xyzi_c + rgba_c
    open(path, 'wb').write(b'VOX ' + struct.pack('<i', 150) + b'MAIN' + struct.pack('<ii', 0, len(kids)) + kids)

out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), '..', '..', 'game', 'assets', 'life', 'koi_hq')
for clip in ('swim', 'idle'):
    os.makedirs(os.path.join(out, clip), exist_ok=True)
    for f in range(FRAMES):
        size, vox = frame(f)
        save(os.path.join(out, clip, '%02d.vox' % f), size, vox)
        if clip == 'swim' and f == 0: print('koi frame 0:', size, len(vox), 'voxels')
json.dump({'swim': {'frames': FRAMES, 'fps': 3.254, 'loopFrom': 0, 'speed': 0.0},
           'idle': {'frames': FRAMES, 'fps': 1.302, 'loopFrom': 0, 'speed': 0.0}},
          open(os.path.join(out, 'clips.json'), 'w'), indent=1)
print('written', out)
