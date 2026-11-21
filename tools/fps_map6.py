"""fps_map6.py -- FPS.BAT'S MAP "CROSSYARD": the first map made the way Call of Duty's are (user 2026-11-10: "so far your
cod maps have been terrible. is there something else we can try? can you do some research into how cod maps are made
step by step" -> "do 1" -> "replace the current map on fps.bat").

THE PROCESS (Infinity Ward / Treyarch, from their own interviews): intent first, then a paper plan, then a playable
GREYBOX ("LEGO-looking stuff") played every day and changed, the art pass only once the layout plays well. This file is
steps 2 + 3: the plan and the greybox are ONE description, so the drawing (source/fps6/plan.json -> the plan page) and the
voxels can never disagree. No art here on purpose.

    py -3 tools/fps_map6.py   -> game/assets/level/fps6.vox + .maps + .bulbs + .nav + _preview.png, source/fps6/plan.json

THE LAYOUT (64 x 64 m, mirrored through its middle line z = 32 -- each lane keeps one character end to end; you arrive at
the +z end, the bot at the -z end):
  * the HOUSES (your left): two single-storey houses, two rooms each, doors and windows -- close range, under 14 m; a
    narrow GUTTER between the houses and the wall is the sneaky flank; the ALLEY between the houses is the middle.
  * the YARD (middle): the DECK, each side's power position (1.5 m up, a waist parapet you peek over, ramps at its back),
    low walls you crouch behind, the MONUMENT in the middle that breaks every spawn-to-spawn line -- mid range, 12-25 m.
  * the LONG CUT (your right): a wall off the yard, containers staggered down it, a ~39 m spine -- the rifle's lane.
  * a CROSS ROUTE on each half (houses' side door -> in front of the deck -> the gap in the long cut's wall) and the
    open middle band: the flanks.
THE BOT'S ROUTES: fps6.nav -- spawn points and a lane graph (nodes, edges), every edge checked clear here at knee and
chest height, so the bot walks lanes instead of into walls (ForestApp::botFight, player/app_bot.cpp).
"""
import heapq
import json
import math
import os
import struct

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'fps6'
LEVEL = os.path.join(ROOT, 'game', 'assets', 'level')
OUT = os.path.join(LEVEL, NAME + '.vox')
PLAN = os.path.join(ROOT, 'source', 'fps6', 'plan.json')
V = 0.1
W_M = L_M = 64.0
GROUND = 4                                        # 0.4 m of floor
NX, NZ = int(W_M / V), int(L_M / V)
NY = GROUND + 40                                  # 4.0 m over the floor: the wall round it and the monument (3.6)
MAX_AXIS = 256
WALK, SPRINT = 4.97, 9.2                          # m/s -- Player::walk, x sprintMul 1.85

# THE GREYBOX'S COLOURS: one per lane so you know where you are the moment you spawn (Treyarch: "players should be able
# to tell where they are right after spawning"), your spawn wall cyan, his red. No greens (World::loadLevel's grass rule).
BASE = {
    'floor': (238, 238, 236), 'rim': (150, 152, 158), 'wall': (206, 208, 212),
    'house': (232, 196, 150), 'roof': (196, 150, 110), 'counter': (170, 120, 80),
    'box': (226, 226, 222), 'box2': (196, 198, 200),
    'deck': (236, 196, 40), 'deck2': (210, 170, 30), 'monument': (140, 70, 196),
    'container': (44, 96, 214), 'container2': (40, 150, 196),
    'home': (40, 170, 196), 'away': (214, 52, 44),
}
NAMES = list(BASE)
SHADE = (0.96, 1.0, 1.04)


def tone(c, k):
    c = [int(round(229.5 * (min(255.0, v * k) / 255.0) ** 1.35)) for v in c]
    if c[1] > c[0] + 20 and c[1] > c[2] + 20:
        c[0] = c[1] - 20
    return tuple(c)


PAL = [tone(BASE[n], k) for n in NAMES for k in SHADE]
MID = {n: i for i, n in enumerate(NAMES)}
g = np.zeros((NX, NY, NZ), dtype=np.uint8)

# ------------------------------------------------------------------------------------------------ THE PLAN
# Each op: ('add' | 'door' | 'window', x0, x1, z0, z1, y0, y1, material, label). Drawn for the +z half (yours) and the
# middle band; the other half is the same mirrored through z = 32 (home -> away).
OPS = []


def add(x0, x1, z0, z1, y0, y1, mat, label=''):
    OPS.append(('add', x0, x1, z0, z1, y0, y1, mat, label))


def door(x0, x1, z0, z1):
    OPS.append(('door', x0, x1, z0, z1, 0.0, 2.4, None, ''))


def window(x0, x1, z0, z1):
    OPS.append(('window', x0, x1, z0, z1, 1.1, 1.9, None, ''))


# THE WALL ROUND IT (3.6 m: nothing sees out, nothing sees in)
add(0, 64, 63.6, 64, 0, 3.6, 'rim', 'boundary')
add(0, 0.4, 32, 64, 0, 3.6, 'rim', 'boundary')
add(63.6, 64, 32, 64, 0, 3.6, 'rim', 'boundary')

# YOUR SPAWN: a wall across the whole map with four gates, each opening onto something that blocks the view down the
# map (the mirror lines every gate up with his) -- the houses' front door (and the door chain behind it), the deck's
# back (twice), container B. 3.4 m: the deck's eye (3.1 m) does not see over it into the spawn.
add(0.4, 63.6, 53.4, 53.8, 0, 3.4, 'home', 'spawn wall')
door(9.0, 12.0, 53.3, 53.9)       # to the houses
door(28.0, 31.0, 53.3, 53.9)      # to the yard, behind the deck
door(33.0, 36.0, 53.3, 53.9)
door(59.0, 62.0, 53.3, 53.9)      # to the long cut

# THE HOUSES -- one a half: 14 x 14 m, two rooms, a single storey
HX0, HX1, HZ0, HZ1 = 3.0, 17.0, 37.0, 51.0
add(HX0, HX1, HZ1 - 0.4, HZ1, 0, 3.2, 'house', 'house')
add(HX0, HX1, HZ0, HZ0 + 0.4, 0, 3.2, 'house', 'house')
add(HX0, HX0 + 0.4, HZ0, HZ1, 0, 3.2, 'house', 'house')
add(HX1 - 0.4, HX1, HZ0, HZ1, 0, 3.2, 'house', 'house')
add(HX0, HX1, 43.8, 44.2, 0, 3.2, 'house', 'house')            # between its two rooms
add(HX0, HX1, HZ0, HZ1, 3.2, 3.5, 'roof', 'roof')
door(9.0, 11.2, 50.5, 51.1)       # front door (your side)
door(6.0, 8.2, 36.9, 37.5)        # back door (to the alley)
door(8.0, 10.4, 43.7, 44.3)       # between the rooms
door(16.5, 17.1, 46.0, 48.2)      # side door, front room (to the porch)
door(16.5, 17.1, 39.0, 41.2)      # side door, back room (the cross route)
window(2.9, 3.5, 40.0, 42.0)      # over the gutter
window(2.9, 3.5, 47.0, 49.0)
window(16.5, 17.1, 49.0, 50.2)    # over the porch
window(16.5, 17.1, 41.8, 43.2)
add(5.0, 7.4, 47.6, 48.6, 0, 1.0, 'counter', 'counter')
add(4.0, 6.4, 40.0, 41.0, 0, 1.0, 'counter', 'counter')

# THE ALLEY between the houses (the houses' middle)
add(5.0, 11.0, 31.7, 32.3, 0, 1.1, 'box', 'low wall')
add(13.4, 14.6, 32.9, 34.1, 0, 1.2, 'box2', 'crate')

# THE YARD -- the DECK (the power position: paired, one a side), ramps at its back
add(27.0, 37.0, 42.0, 47.0, 0, 1.5, 'deck', 'deck')
add(27.0, 37.0, 42.0, 42.4, 1.5, 2.5, 'deck2', 'parapet')
add(27.0, 27.4, 42.0, 45.0, 1.5, 2.5, 'deck2', '')           # (its sides too, up to the ramps: the eye over the deck
add(36.6, 37.0, 42.0, 45.0, 1.5, 2.5, 'deck2', '')           #  ran from the middle gates to his long-cut gate)
for i in range(15):                                             # 0.1 m steps 0.3 m apart: the walk takes them
    add(22.5 + i * 0.3, 22.8 + i * 0.3, 45.0, 47.0, 0, (i + 1) * 0.1, 'deck2', 'ramp' if i == 7 else '')
    add(41.2 - i * 0.3, 41.5 - i * 0.3, 45.0, 47.0, 0, (i + 1) * 0.1, 'deck2', 'ramp' if i == 7 else '')
add(22.0, 26.0, 38.5, 39.1, 0, 1.1, 'box', 'low wall')
add(38.0, 42.0, 38.5, 39.1, 0, 1.1, 'box', 'low wall')
add(24.4, 25.6, 36.0, 37.2, 0, 2.4, 'box', 'pillar')
add(38.4, 39.6, 36.0, 37.2, 0, 2.4, 'box', 'pillar')
add(21.0, 22.2, 49.4, 50.6, 0, 1.2, 'box2', 'crate')
add(41.8, 43.0, 49.4, 50.6, 0, 1.2, 'box2', 'crate')
# THE MIDDLE
add(30.0, 34.0, 30.0, 34.0, 0, 3.6, 'monument', 'monument')
add(23.0, 27.0, 31.7, 32.3, 0, 1.1, 'box', 'low wall')
add(37.0, 41.0, 31.7, 32.3, 0, 1.1, 'box', 'low wall')

# THE LONG CUT -- walled off the yard (a gap for the cross route), containers staggered down it
add(44.0, 44.4, 36.0, 53.4, 0, 3.4, 'wall', 'lane wall')
door(43.9, 44.5, 40.0, 42.6)
add(48.0, 50.4, 45.0, 50.0, 0, 2.6, 'container', 'container')
add(58.6, 62.4, 38.0, 43.0, 0, 2.6, 'container2', 'container')   # (in front of the gate: the spawn does not see down)
add(56.5, 61.5, 49.6, 50.0, 0, 3.0, 'wall', 'blast wall')         # (inside the gate: you go round it -- no diagonal in)
add(52.4, 53.6, 48.4, 49.6, 0, 1.2, 'box2', 'crate')
add(48.9, 50.1, 36.9, 38.1, 0, 1.2, 'box2', 'crate')
add(51.0, 57.0, 31.7, 32.3, 0, 1.1, 'box', 'low wall')


def mirror(op):
    kind, x0, x1, z0, z1, y0, y1, mat, label = op
    return (kind, x0, x1, L_M - z1, L_M - z0, y0, y1, 'away' if mat == 'home' else mat, label)


ALL = OPS + [mirror(o) for o in OPS]


def vx(m):
    return int(round(m / V))


def fill(x0, x1, z0, z1, y0, y1, val):
    a0, a1 = max(0, vx(x0)), min(NX, vx(x1))
    c0, c1 = max(0, vx(z0)), min(NZ, vx(z1))
    b0, b1 = max(0, GROUND + vx(y0)), min(NY, GROUND + vx(y1))
    if a1 <= a0 or c1 <= c0 or b1 <= b0:
        return
    if val is None:
        g[a0:a1, b0:b1, c0:c1] = 0
        return
    xs = np.arange(a0, a1)[:, None, None]
    ys = np.arange(b0, b1)[None, :, None]
    zs = np.arange(c0, c1)[None, None, :]
    h = (xs * 73856093) ^ (ys * 19349663) ^ (zs * 83492791)
    sh = (((h ^ (h >> 13)) * 1274126177) >> 9) % 3
    g[a0:a1, b0:b1, c0:c1] = (1 + MID[val] * 3 + sh).astype(np.uint8)


g[:, 0:GROUND, :] = 1 + MID['floor'] * 3 + 1
for half in (OPS, [mirror(o) for o in OPS]):       # (each half's cuts after its own walls)
    for (kind, x0, x1, z0, z1, y0, y1, mat, _l) in half:
        if kind == 'add':
            fill(x0, x1, z0, z1, y0, y1, mat)
    for (kind, x0, x1, z0, z1, y0, y1, mat, _l) in half:
        if kind != 'add':
            fill(x0, x1, z0, z1, y0, y1, None)


def solid(x, y, z):
    """Is (x, z) at y metres over the floor's top solid? Under the floor: yes; off the map: yes."""
    ix, iz = int(math.floor(x / V)), int(math.floor(z / V))
    iy = GROUND + int(math.floor(y / V + 1e-6))
    if ix < 0 or iz < 0 or ix >= NX or iz >= NZ or iy < 0:
        return True
    if iy >= NY:
        return False
    return g[ix, iy, iz] > 0


# ------------------------------------------------------------------------------------------------ THE BOT'S ROUTES
# (x, z, y over the floor) -- your half; mirrored below (name + "'")
NODES = {
    'spawn': (32, 59, 0), 'spawn W': (10.5, 57.5, 0), 'spawn E': (56, 57.5, 0),
    'gate W out': (10.5, 55.2, 0), 'front door': (10.5, 52.2, 0),
    'gate M1 out': (29.5, 55.2, 0), 'gate M1': (29.5, 51.6, 0), 'gate M2 out': (34.5, 55.2, 0), 'gate M2': (34.5, 51.6, 0),
    'gate E out': (60.5, 55.2, 0), 'gate E': (60.5, 51.6, 0),
    'yard back W': (24.5, 49.2, 0), 'yard back E': (39.5, 49.2, 0),
    'ramp W': (21.8, 46, 0), 'deck W': (28.2, 46, 1.5), 'deck': (32, 44.5, 1.5), 'deck E': (35.8, 46, 1.5),
    'ramp E': (42.2, 46, 0),
    'yard W': (21.5, 40.5, 0), 'yard': (32, 40.5, 0), 'yard E': (42.5, 40.5, 0),
    'yard SW': (21.5, 35.5, 0), 'yard SE': (42.5, 35.5, 0), 'mid W': (28.5, 35.5, 0), 'mid E': (35.5, 35.5, 0),
    'front room': (10.1, 48.2, 0), 'inner door A': (9.2, 45.4, 0),
    'inner door B': (9.2, 42.6, 0), 'back room': (7.1, 38.8, 0), 'back door': (7.1, 35.6, 0),
    'side A in': (15.6, 47.1, 0), 'side A out': (18.6, 47.1, 0), 'side B in': (15.6, 40.1, 0), 'side B out': (18.6, 40.1, 0),
    'gutter N': (1.7, 52.2, 0), 'gutter S': (1.7, 35.6, 0), 'alley': (15.5, 35.6, 0), 'porch': (18.6, 35.6, 0),
    'porch N': (18.6, 52.2, 0),
    'cut E': (60.5, 46.0, 0), 'blast gap': (62.5, 49.8, 0), 'spine N': (54.5, 50.8, 0), 'spine': (55.5, 44, 0), 'spine S': (55.5, 36, 0),
    'cut E mid': (61, 35.5, 0), 'cut inner': (46.2, 51.2, 0), 'cut gap': (46.2, 41.3, 0), 'cut mid': (46.2, 35.5, 0),
}
EDGES = [
    ('spawn', 'spawn W'), ('spawn', 'spawn E'), ('spawn', 'gate M1 out'), ('spawn', 'gate M2 out'),
    ('spawn W', 'gate W out'), ('spawn E', 'gate E out'),
    ('gate W out', 'front door'), ('gate M1 out', 'gate M1'), ('gate M2 out', 'gate M2'), ('gate E out', 'gate E'),
    ('gate M1', 'yard back W'), ('gate M2', 'yard back E'), ('yard back W', 'ramp W'), ('yard back E', 'ramp E'),
    ('ramp W', 'deck W'), ('deck W', 'deck'), ('deck', 'deck E'), ('deck E', 'ramp E'),
    ('ramp W', 'yard W'), ('ramp E', 'yard E'),
    ('yard W', 'yard'), ('yard', 'yard E'), ('yard W', 'yard SW'), ('yard E', 'yard SE'),
    ('yard SW', 'mid W'), ('yard SE', 'mid E'), ('yard', 'mid W'), ('yard', 'mid E'), ('mid W', 'mid E'),
    ('front door', 'front room'), ('front room', 'inner door A'), ('inner door A', 'inner door B'),
    ('inner door B', 'back room'), ('back room', 'back door'),
    ('front room', 'side A in'), ('side A in', 'side A out'), ('inner door B', 'side B in'), ('side B in', 'side B out'),
    ('front door', 'gutter N'), ('gutter N', 'gutter S'), ('gutter S', 'back door'), ('back door', 'alley'),
    ('alley', 'porch'), ('front door', 'porch N'), ('porch N', 'side A out'), ('side A out', 'side B out'),
    ('side B out', 'porch'), ('side A out', 'ramp W'), ('side B out', 'yard W'), ('porch', 'yard SW'),
    ('gate E', 'blast gap'), ('blast gap', 'cut E'), ('gate E', 'spine N'), ('cut E', 'spine'), ('spine N', 'spine'), ('spine N', 'cut inner'),
    ('cut inner', 'cut gap'), ('cut gap', 'cut mid'), ('cut gap', 'yard E'), ('cut gap', 'spine'), ('spine', 'spine S'),
    ('cut mid', 'spine S'), ('spine S', 'cut E mid'),
]
CROSS = ['gutter S', 'alley', 'porch', 'yard SW', 'mid W', 'mid E', 'yard SE', 'cut mid', 'cut E mid']   # to their mirror
LANE_OF = {'gutter S': 'houses', 'alley': 'houses', 'porch': 'houses', 'yard SW': 'yard', 'mid W': 'yard',
           'mid E': 'yard', 'yard SE': 'yard', 'cut mid': 'long cut', 'cut E mid': 'long cut'}
SPAWNS = [(27, 59), (37, 59), (32, 61.8), (6, 58), (58, 58), (18.6, 44), (60.5, 47), (46.2, 46.5), (12.5, 46.6),
          (12.5, 39.6)]

nodes = dict(NODES)
for n, (x, z, y) in NODES.items():
    nodes[n + "'"] = (x, L_M - z, y)
edges = list(EDGES) + [(a + "'", b + "'") for a, b in EDGES] + [(c, c + "'") for c in CROSS]
spawns = SPAWNS + [(x, L_M - z) for x, z in SPAWNS]


def blocked_on(a, b):
    """Where the walk from node a to node b runs into something (knee 0.45 m, chest 1.2 m; 0.3 m to each side), or None."""
    (ax, az, ay), (bx, bz, by) = a, b
    L = math.hypot(bx - ax, bz - az)
    ux, uz = (bx - ax) / L, (bz - az) / L
    px, pz = -uz, ux
    n = max(2, int(L / 0.15))
    for i in range(n + 1):
        t = i / n
        x, z, y = ax + (bx - ax) * t, az + (bz - az) * t, ay + (by - ay) * t
        for h in (0.45, 1.2):
            for o in (-0.3, 0.0, 0.3):
                if solid(x + px * o, y + h, z + pz * o):
                    return (round(x, 1), round(z, 1), h)
    return None


bad = 0
for n, (x, z, y) in nodes.items():
    if not solid(x, y - 0.05, z) or any(solid(x, y + h, z) for h in (0.45, 1.2, 1.8)):
        print('NODE NOT ON OPEN FLOOR: %s at (%.1f, %.1f, %.1f)' % (n, x, z, y))
        bad += 1
for a, b in edges:
    hit = blocked_on(nodes[a], nodes[b])
    if hit:
        print('EDGE BLOCKED: %s -> %s at %s' % (a, b, hit))
        bad += 1
for (x, z) in spawns:
    if not solid(x, -0.05, z) or any(solid(x + ox, h, z + oz) for h in (0.3, 1.0, 1.7)
                                     for ox, oz in ((0, 0), (0.5, 0), (-0.5, 0), (0, 0.5), (0, -0.5))):
        print('SPAWN NOT OPEN: (%.1f, %.1f)' % (x, z))
        bad += 1
if bad:
    raise SystemExit('%d problem(s) -- fix the plan' % bad)
print('routes: %d nodes, %d edges, %d spawns -- all clear' % (len(nodes), len(edges), len(spawns)))

# ------------------------------------------------------------------------------------------------ THE NUMBERS
names = list(nodes)
idx = {n: i for i, n in enumerate(names)}
adj = [[] for _ in names]
for a, b in edges:
    (ax, az, _), (bx, bz, _) = nodes[a], nodes[b]
    d = math.hypot(bx - ax, bz - az)
    adj[idx[a]].append((idx[b], d))
    adj[idx[b]].append((idx[a], d))


def dijkstra(src):
    dist = [math.inf] * len(names)
    dist[src] = 0.0
    q = [(0.0, src)]
    while q:
        d, u = heapq.heappop(q)
        if d > dist[u]:
            continue
        for v, w in adj[u]:
            if d + w < dist[v]:
                dist[v] = d + w
                heapq.heappush(q, (dist[v], v))
    return dist


dYou, dBot = dijkstra(idx['spawn']), dijkstra(idx["spawn'"])
routes = {}
for c in CROSS:
    lane = LANE_OF[c]
    (ax, az, _), (bx, bz, _) = nodes[c], nodes[c + "'"]
    L = dYou[idx[c]] + math.hypot(bx - ax, bz - az) + dBot[idx[c + "'"]]
    if lane not in routes or L < routes[lane]['m']:
        routes[lane] = {'m': round(L, 1), 'via': c, 'walk_s': round(L / WALK, 1), 'sprint_s': round(L / SPRINT, 1),
                        'meet_s': round(0.5 * L / SPRINT, 1)}


def longest_run(xs, y=1.6):
    best = (0.0, 0, 0, 0)
    for x in xs:
        run0 = None
        for k in range(NZ + 1):
            z = (k + 0.5) * V
            open_ = k < NZ and not solid(x, y, z)
            if open_ and run0 is None:
                run0 = z
            if not open_ and run0 is not None:
                if z - run0 > best[0]:
                    best = (z - run0, x, run0, z)
                run0 = None
    return {'m': round(best[0], 1), 'x': best[1], 'z0': round(best[2], 1), 'z1': round(best[3], 1)}


sight = {'houses': longest_run([x + 0.5 for x in range(4, 16)]),
         'yard': longest_run([x + 0.5 for x in range(21, 43)]),
         'long cut': longest_run([x + 0.5 for x in range(45, 63)])}
# NO SPAWN SEES THE OTHER: every point of your spawn area (behind the spawn wall) against every point of his, eye to eye
# (1.6 m) -- the mirror lines every gate up with his, so this is the test that matters
occ = np.zeros((NX, NZ), dtype=bool)
occ[:, :] = g[:, GROUND + 16, :] > 0
src = [(x, z) for x in np.arange(1.0, 63.1, 1.0) for z in np.arange(54.4, 63.2, 1.0)]
dst = np.array([(x, L_M - z) for x, z in src])
seen = []
ts = np.linspace(0.0, 1.0, 900)[None, :]
for (ax, az) in src:
    px = ax + (dst[:, 0:1] - ax) * ts
    pz = az + (dst[:, 1:2] - az) * ts
    hit = occ[np.clip((px / V).astype(int), 0, NX - 1), np.clip((pz / V).astype(int), 0, NZ - 1)].any(axis=1)
    for k in np.nonzero(~hit)[0]:
        seen.append(((ax, az), tuple(dst[k])))
print('routes spawn to spawn:', json.dumps(routes))
print('longest standing sightlines:', json.dumps(sight))
print('spawn-to-spawn sightlines: %d %s' % (len(seen), seen[:12] if seen else '(none -- good)'))
if seen:
    raise SystemExit('a spawn sees the other spawn -- fix the plan')


# ------------------------------------------------------------------------------------------------ WRITE THE .VOX
def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def s_dict(dct):
    out = struct.pack('<i', len(dct))
    for k, v in dct.items():
        out += struct.pack('<i', len(k)) + k + struct.pack('<i', len(v)) + v
    return out


def cuts(n):
    k = int(math.ceil(n / float(MAX_AXIS)))
    e = [int(round(i * n / float(k))) for i in range(k + 1)]
    return [(e[i], e[i + 1]) for i in range(k)]


vgrid = np.transpose(g, (0, 2, 1))
VX, VY, VZ = vgrid.shape
pieces = []
for x0, x1 in cuts(VX):
    for y0, y1 in cuts(VY):
        for z0, z1 in cuts(VZ):
            sub = vgrid[x0:x1, y0:y1, z0:z1]
            nz = np.nonzero(sub)
            if len(nz[0]):
                pieces.append((x0, y0, z0, x1 - x0, y1 - y0, z1 - z0,
                               np.stack([nz[0], nz[1], nz[2], sub[nz].astype(np.int64)], axis=1)))
body = b''
for (_x0, _y0, _z0, sx, sy, sz, vox) in pieces:
    body += chunk(b'SIZE', struct.pack('<III', sx, sy, sz))
    body += chunk(b'XYZI', struct.pack('<I', len(vox)) + vox.astype(np.uint8).tobytes())
if len(pieces) > 1:
    body += chunk(b'nTRN', struct.pack('<i', 0) + s_dict({}) + struct.pack('<iiii', 1, -1, -1, 1) + s_dict({}))
    kids = [2 + 2 * i for i in range(len(pieces))]
    body += chunk(b'nGRP', struct.pack('<i', 1) + s_dict({}) + struct.pack('<i', len(kids)) +
                  b''.join(struct.pack('<i', k) for k in kids))
    for i, (x0, y0, z0, sx, sy, sz, _v) in enumerate(pieces):
        t = b'%d %d %d' % (x0 + sx // 2, y0 + sy // 2, z0 + sz // 2)
        body += chunk(b'nTRN', struct.pack('<i', 2 + 2 * i) + s_dict({}) +
                      struct.pack('<iiii', 3 + 2 * i, -1, 0, 1) + s_dict({b'_t': t}))
        body += chunk(b'nSHP', struct.pack('<i', 3 + 2 * i) + s_dict({}) + struct.pack('<i', 1) +
                      struct.pack('<i', i) + s_dict({}))
    for layer in range(8):
        body += chunk(b'LAYR', struct.pack('<i', layer) + s_dict({b'_name': b'', b'_hidden': b'0'}) + struct.pack('<i', -1))
rgba = b''
for i in range(256):
    c = PAL[i] if i < len(PAL) else (0, 0, 0)
    rgba += struct.pack('<BBBB', int(c[0]), int(c[1]), int(c[2]), 255)
body += chunk(b'RGBA', rgba)
open(OUT, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
print('wrote %s -- %d x %d x %d voxels (%.0f x %.0f x %.1f m), %d pieces, %.1f MB'
      % (OUT, VX, VY, VZ, VX * V, VY * V, VZ * V, len(pieces), os.path.getsize(OUT) / 1e6))

with open(os.path.join(LEVEL, NAME + '.maps'), 'w', newline='\n') as f:
    f.write("# fps.bat's map, in grid VOXELS: name x0 z0 x1 z1 -- written by tools/fps_map6.py (do not hand-edit)\n")
    f.write('%s 0 0 %d %d\n' % (NAME, NX, NZ))
LAMPS = [(6.5, 2.9, 47.4), (13.5, 2.9, 47.4), (6.5, 2.9, 40.6), (13.5, 2.9, 40.6)]
with open(os.path.join(LEVEL, NAME + '.bulbs'), 'w', newline='\n') as f:
    f.write('# the houses\' lamps: map x y z (m from the map corner, y over its ground) -- tools/fps_map6.py\n')
    for (x, y, z) in LAMPS + [(x, y, L_M - z) for (x, y, z) in LAMPS]:
        f.write('%s %.2f %.2f %.2f\n' % (NAME, x, y, z))
with open(os.path.join(LEVEL, NAME + '.nav'), 'w', newline='\n') as f:
    f.write('# the bot\'s routes and the spawn points (m from the map corner, y over its ground) -- tools/fps_map6.py\n')
    f.write('# spawn x y z | node x y z (numbered from 0 in order) | edge i j\n')
    f.write('map %s\n' % NAME)
    for (x, z) in spawns:
        f.write('spawn %.2f 0 %.2f\n' % (x, z))
    for n in names:
        x, z, y = nodes[n]
        f.write('node %.2f %.2f %.2f\n' % (x, y, z))
    for a, b in edges:
        f.write('edge %d %d\n' % (idx[a], idx[b]))

top = np.argmax(g[:, ::-1, :] > 0, axis=1)
flat = np.take_along_axis(g[:, ::-1, :], top[:, None, :], 1)[:, 0, :]
img = np.array(PAL, dtype=np.uint8)[np.maximum(flat, 1) - 1]
shade = (0.6 + 0.4 * (1.0 - top / float(NY)))[:, :, None]
Image.fromarray(np.transpose((img * shade).astype(np.uint8), (1, 0, 2))[::-1]).save(os.path.join(LEVEL, NAME + '_preview.png'))

os.makedirs(os.path.dirname(PLAN), exist_ok=True)
json.dump({
    'size': [W_M, L_M],
    'colours': {n: '#%02x%02x%02x' % BASE[n] for n in NAMES},
    'ops': [dict(kind=k, x0=x0, x1=x1, z0=z0, z1=z1, y0=y0, y1=y1, mat=m, label=lb)
            for (k, x0, x1, z0, z1, y0, y1, m, lb) in ALL],
    'nodes': {n: nodes[n] for n in names}, 'edges': edges, 'spawns': spawns,
    'routes': routes, 'sight': sight, 'lamps': LAMPS + [(x, y, L_M - z) for (x, y, z) in LAMPS],
    'speeds': {'walk': WALK, 'sprint': SPRINT},
}, open(PLAN, 'w'), indent=1)
print('plan written:', PLAN)
