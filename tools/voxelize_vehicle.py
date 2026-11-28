"""voxelize_vehicle.py -- downloaded vehicles -> the engine's 10 cm .vox pieces + a <name>.vehicle (user 2026-11-12: "find me
a high quality sports car model and voxelize it. then texture it red" + "also find me a high quality plane model. find
me a general aviation plane model as well" + "let me spawn in a car with /car or a plane with /plane").

    py -3 tools/voxelize_vehicle.py [name ...] [--info]     (no name: all of VEHICLES)

-> game/assets/vehicles/<name>_body.vox (+ <name>_wheel.vox / <name>_wheel_rear.vox for a car, <name>_prop.vox for a
   propeller), <name>.vehicle, and source/vehicles/<name>/<name>_preview.png (four flat views; NOT shipped).

voxelize_bus.py's method (the bus stays on its own script), plus what these three need that the bus did not:
- TEXTURES: each surface sample takes its colour from the material's base-colour texture at its interpolated UV (times
  the factor); a BLEND material's sample with alpha under 0.5 is dropped (stickers' clear margins). GLASS is left out
  (the engine has no see-through voxel), as on the bus.
- PAINT: a material named in `paint` is recoloured whole; `livery` rules recolour by the texture's own colour (the
  airliner's airline titles and tail art are painted over -- a game for sale wears no airline's trademarks).
- SCALE: every model is scaled so its length is the real aircraft's / car's (`length_m`) -- Sketchfab files come in
  centimetres, inches or Blender units.
- LARGER THAN 256: a .vox model is at most 256 a side; a bigger one (the A320, 376 voxels long) is written as several
  pieces under one group, each placed by its nTRN (centre = min corner + size / 2, MagicaVoxel's integer halving) --
  voxel/vox.h's voxLoad composes them back into one grid.
- COLOURS: at most 48 a vehicle (median cut over the samples), each later FORCED by the engine onto the world's nearest
  colour (ForestApp::loadCar), so a texture's thousand shades do not flood the shared table.

THE .vox AXES (the bus's, what player/app_car.cpp reads): x ACROSS (+ = the vehicle's right), y ALONG with the NOSE at
y 0 (+ = toward the back), z UP.
"""
import json
import io
import os
import struct
import sys

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'game', 'assets', 'vehicles')
VOX = 0.1
SAMPLE = 0.45
MAX_COLOURS = 48
RED = (178, 14, 18)

# nose: which glb axis the nose points along after the file's own transforms ('+x' '-x' '+z' '-z'); y is up in glTF
VEHICLES = {
    'sports_car': dict(
        src='source/vehicles/sports_car/sports_car.glb', kind='car', length_m=4.29, nose='+z',
        credit='"FREE 1975 Porsche 911 (930) Turbo" by Karol Miklas (lionsharp)\n'
               '    https://sketchfab.com/3d-models/free-1975-porsche-911-930-turbo-8568d9d14a994b9cae59499f0dbed21e',
        drop={'coat', '930_lights_refraction', 'material_0'},
        # (user 11-12: "remove the entenna from the car") -- the fender aerial: Object_49's chrome rod (5 cm, 1.02..1.96 m up)
        # and its tip ball, which sits in Object_76 with an unrelated plastic part at the back. Cut = the triangles of these
        # materials whose middle is in the box (file units, before the turn); the fender's paint under it is not touched
        cut=[dict(mats={'930_chromes', '930_plastics'}, lo=(-0.90, 1.04, 1.15), hi=(-0.74, 2.10, 1.30))],
        # (user 11-12: "make the windows made of dark grey glass" -- and "brown on the back window" was the interior seen
        #  through the open glass)
        paint={'paint': RED, 'glass': (44, 46, 50)},
        tyre='930_tire',
        # (user 11-12: "there is red on the wheels" -- the wheel boxes took in the arches' paint; only these turn)
        wheel_mats={'930_tire', '930_rim', '930_chromes', '930_stickers'},
        # a sports car: ~0-100 km/h in 5 s, 260 at the top, a quick tight wheel, the camera close
        drive=(6.0, 72.0, 18.0, 4.0, 9.0), steer=(0.55, 18.0, 16.0), cam=(6.0, 1.5), reach=5.0),
    'cessna172': dict(
        src='source/vehicles/cessna172/cessna172.glb', kind='plane', length_m=8.28, nose='+z',
        credit='"Cessna172" by ioai25312\n    https://sketchfab.com/3d-models/cessna172-d1b15841c29c43d0862667300bad55a4',
        drop={'MI_Glass1', 'GlassMat_New', 'Glass_MAT'},
        livery={'Body_MAT': 'red_keep_dark'},   # (user 11-12: "color the plane red")
        # (user 11-12: "make the planes propeler spin off the grid") -- no node of its own: the Body_MAT triangles whose
        # middle is within prop_front_m of the spinner's tip (the cowling ends 0.47 m back; blades r ~1.0 m)
        prop_mat='Body_MAT', prop_front_m=0.46,
        accents='cessna',   # (user 11-12: "add some white accents to the plane" + two photos of red-and-white high wings)
        # a Cessna 172: rotate ~55 kn (28 m/s), cruise ~120 kn (62 m/s), stall ~48 kn (25 m/s)
        fly=dict(vr=28.0, cruise=62.0, top=72.0, stall=24.0, thrust=4.0, turn=0.9, climb=0.35), cam=(14.0, 3.0), reach=7.0),
    # THE F-16 (user 2026-11-14: "find me a high quality f16 jet and voxelize it and replace the current plane (keep it in
    # code)"): Sketchfab's best-liked downloadable F-16 (CC-BY), a Block 60 two-seater in its own grey, its stores on.
    # An F-16: 15.06 m long; arcade numbers -- rotate ~150 kn (75 m/s), a fast cruise ~650 km/h (180 m/s), top ~900
    # km/h (250 m/s), stall ~120 kn (60 m/s), an afterburner's thrust, a fighter's turn and climb
    # THE HELICOPTER (user 2026-11-20, in ui.bat: "find me a high quality helicopter and voxelize it... put it in ui.bat...
    # let me summon it in with /helicopter" + "let me type /helicopter again to remove it"): Sketchfab's "EC 135" (CC-BY) --
    # the Airbus / Eurocopter H135 twin-engine light helicopter, 12.16 m rotors turning (10.2 m fuselage + tail). Its glass
    # and its two seated rescue pilots left out (the engine has no see-through voxel; you are the pilot)
    # THE TRAINER (user 2026-11-20, with a photo of the Navy's TH-57 Sea Ranger: "can you find me a new helicopter... find me
    # a training helicopter"): Sketchfab's "Bell 206 Jet Ranger" (helijah, Sketchfab Free Standard licence -- use in a
    # project, not resold as a model) -- the JetRanger the TH-57 is, 11.91 m rotors turning, 10.16 m rotor. Its blue
    # repainted the trainers' red-orange (livery blue_to_orange), the white kept; glass and the panel's lamp left out
    'bell206': dict(
        src='source/vehicles/bell206/bell206.glb', kind='heli', length_m=11.91, nose='-x',
        livery={'DefaultWhite_texture.png': 'blue_to_orange'},
        outer={'DefaultWhite_texture.png', 'DefaultWhite_mainrotor.png', 'DefaultWhite'},
        # (the hub ON THE MAST -- user 2026-11-20: "the propellor is not centered on the hellicopter": this model's two blades
        #  are parked one along the boom, so the head's vertices lean back -- rotor_hub 'mast': the rotor's lowest 0.3 m,
        #  the mast, is the axis; and the tail rotor its own spinning piece -- "make the propellor in the back spin")
        rotor_mat='DefaultWhite_mainrotor.png', rotor_top_m=1.0, rotor_hub='mast', tail_mat='DefaultWhite',
        # (THE HORIZONTAL STABILISER CUT OFF -- user 2026-11-20: "remove these rectangles on the hellicopter": the small
        #  wing across the tail boom, 2.1 m tip to tip and a slab at 10 cm -- everything of the body's out past the boom's
        #  side there, both sides; file axes: x along (the tail +), y up, z across)
        cut=[dict(mats={'DefaultWhite_texture.png'}, lo=(2.55, -0.8, 0.2), hi=(3.65, 0.6, 1.3)),
             dict(mats={'DefaultWhite_texture.png'}, lo=(2.55, -0.8, -1.3), hi=(3.65, 0.6, -0.2))],
        licence='Sketchfab Free Standard licence -- https://sketchfab.com/licenses ; use in a project, not resold as a model',
        credit='"Bell 206 Jet Ranger" by helijah\n'
               '    https://sketchfab.com/3d-models/bell-206-jet-ranger-76b3a340e3d34517a26c2e8142b2867e',
        drop={'transparent', 'transparent_NONE', 'transparent_interior.png', 'GreenLight'},
        fly=dict(vr=20.0, cruise=60.0, top=67.0, stall=0.0, thrust=6.0, turn=1.6, climb=0.9), cam=(16.0, 4.0), reach=8.0),
    'ec135': dict(
        src='source/vehicles/ec135/ec135.glb', kind='heli', length_m=12.16, nose='-z',
        credit='"EC 135" by GRIP420\n'
               '    https://sketchfab.com/3d-models/ec-135-ec30f802c6ac43a8843948fbadb674d2',
        outer={'EC135_Body_Outer_Mat', 'EC135_Body_Back_Mat', 'EC135_Rotor_Mat'},
        livery_uv={'EC135_Body_Outer_Mat': 'ec135', 'EC135_Body_Back_Mat': 'ec135'},   # (red -- livery_ec135)
        rotor_mat='EC135_Rotor_Mat', rotor_top_m=0.9,   # (the main rotor spins: its own piece)
        drop={'EC135_Glass_Mat', 'Body6', 'Shoes6', 'ResucePilot_Top_Mat', 'ResucePilot_Bottoms_Mat', 'ResucePilot_Helmet_Mat'},
        fly=dict(vr=20.0, cruise=63.0, top=79.0, stall=0.0, thrust=6.0, turn=1.6, climb=0.9), cam=(16.0, 4.0), reach=8.0),
    'f16': dict(
        src='source/vehicles/f16/f16.glb', kind='plane', length_m=15.06, nose='-z',
        credit='"General Dynamics F-16D Block 60" by Muhamad Mirza Arrafi (MirzaArrafiERV_45)\n'
               '    https://sketchfab.com/3d-models/general-dynamics-f-16d-block-60-ea8edb08d79e4eafa9c794c581f88cf3',
        # (the canopy: the engine has no see-through voxel -- the cockpit shows, as the Cessna's; and wheel.0's 7 stray
        #  triangles, which reach a metre under the real wheels -- the ground is the lowest triangle: the jet stood 2 m up)
        drop={'glass', 'wheel.0'},
        grey_below=48,   # (its greys made pure grey -- "the jet looks like theres green on it", 11-14)
        fly=dict(vr=75.0, cruise=180.0, top=250.0, stall=60.0, thrust=12.0, turn=1.4, climb=0.9), cam=(24.0, 5.0), reach=12.0),
    # THE STUNT PLANE (user 2026-11-16: "find me a stunt plane and voxelize it. make the jet on /jet and make this stunt plane
    # on /plane"): Sketchfab's "Extra 330sc - Aerobatic Aircraft" (CC-BY) -- the competition aerobatic monoplane, 6.95 m long,
    # in its own paint. An Extra 330SC: rotate ~60 kn (31 m/s), cruise ~150 kn (77 m/s), top ~220 kn (113 m/s), stall ~55
    # kn (28 m/s); +-10 g, a roll rate over 400 deg/s -- the quickest turn and a strong climb of any of them
    'extra330': dict(
        src='source/vehicles/extra330/extra330.glb', kind='plane', length_m=6.95, nose='+z',
        credit='"Extra 330sc - Aerobatic Aircraft" by PODSHOOT (jeel4554productions)\n'
               '    https://sketchfab.com/3d-models/extra-330sc-aerobatic-aircraft-bf7133064c934c3fa38834f22dbdbf96',
        # (its canopy glass left out as every vehicle's, and its seated pilot -- you are the pilot; the propeller its own
        #  material, Helice, every triangle of it the spinning piece)
        drop={'Vitre', 'Pilote'},
        prop_mat='Helice', prop_front_m=2.0,
        # (the file is saved in a banked climb -- put level off its fuselage, wing, propeller and seat)
        level=('Fuselage', 'Aile', 'Helice', 'Siege'),
        # (NO COLOURS IN THE FILE -- every material a plain white, no textures: painted here, an Extra's livery -- white,
        #  red sunburst panels and wing tips, blue trim, a dark propeller and tyres)
        paint={'Fuselage': (236, 236, 232), 'Aile': (236, 236, 232), 'Peinture': RED, 'Plastic_Rouge': RED,
               'Aile_Plactic': RED, 'Capot': RED, 'Plastic_Bleu': (28, 52, 140), 'Cache': (40, 40, 44),
               'Metal': (150, 150, 152), 'Roue': (34, 34, 36), 'Siege': (46, 46, 50), 'Poulis': (120, 120, 124),
               'Helice': (36, 36, 40)},
        fly=dict(vr=31.0, cruise=77.0, top=113.0, stall=26.0, thrust=7.0, turn=2.2, climb=0.85), cam=(13.0, 3.0), reach=6.0),
    # THE RED BIPLANE (user 2026-11-16: "remove the current plane and voxelize a high quality bi plane. make it red"):
    # Sketchfab's best-liked downloadable biplane after a Ghibli look-alike (left alone) -- "BOEING-STEARMAN MODEL 75"
    # (CC-BY), the 1930s trainer. The file is a SCENE: seven of them in formation in clouds and rain -- only TOT_(1) is
    # taken. Its glass and its two seated pilots left out (you are the pilot). Yellow and navy blue in the file: painted red
    # with a cream trim where the blue was, its navy markings painted over (livery_stearman). A Stearman PT-17: 7.54 m
    # long, 9.81 m span; rotate ~50 kn (25 m/s), cruise ~96 mph (43 m/s), top ~124 mph (55 m/s), stall ~45 kn (23 m/s) --
    # slow, floaty, a big wing's lazy turn
    'stearman': dict(
        src='source/vehicles/stearman/stearman.glb', kind='plane', length_m=7.54, nose='-z', only='TOT_(1)',
        credit='"BOEING-STEARMAN MODEL 75" by Stephane Agullo (sa3d)\n'
               '    https://sketchfab.com/3d-models/boeing-stearman-model-75-57035fcd89e7496aa712ca1b522700fd',
        drop={'VERRE', 'PERSOS', 'NUAGES', 'PLUIE'},
        # (user 2026-11-17: "remove this line connecting the front of the plane to the back" -- the radio wire from the top
        #  wing's middle to the fin: AVION triangles at x 0, 1.15-1.35 m up, 0..450 file units back)
        cut=[dict(mats={'AVION'}, lo=(-4.0, 108.0, 8.0), hi=(4.0, 140.0, 460.0))],
        livery_uv={'AVION': 'stearman'},
        prop_mat='fer_elices2', prop_front_m=0.3, prop_flat=True,
        fly=dict(vr=25.0, cruise=45.0, top=60.0, stall=20.0, thrust=4.5, turn=1.5, climb=0.55), cam=(13.0, 3.0), reach=7.0),
    'a320': dict(
        src='source/vehicles/a320/a320.glb', kind='plane', length_m=37.57, nose=None,
        credit='"A320-200 with cockpit (ver VIII)" by TonyWony\n'
               '    https://sketchfab.com/3d-models/a320-200-with-cockpit-ver-viii-8006237df31a4b1c8fd5f692194328e9',
        drop={'Cube.012__0'},
        livery={'fuselarge': 'red_flat_keep_dark', 'tail': (178, 14, 18), 'white': (178, 14, 18)},   # (red: user 11-12)
        # an A320: rotate ~145 kn (75 m/s), cruise (low) ~250 kn (130 m/s), stall ~110 kn (57 m/s)
        fly=dict(vr=72.0, cruise=130.0, top=150.0, stall=55.0, thrust=3.0, turn=0.45, climb=0.2), cam=(60.0, 12.0), reach=25.0),
    # THE SAILBOAT (user 2026-11-15: "find a high quality sail boat and voxelize it and replace the current boat with it" +
    # "have the sail sway in the wind like the trees"): Sketchfab's BoatUS Foundation Irwin 38 (CC-BY), a 38 ft cruising
    # sloop -- navy and white hull, teak, its main and jib set. The file is z-DOWN with its length along y (the bow +y: the
    # keel and rudder run out to -y). Its glass left out as every vehicle's. The SAILS are their own pieces (sails=...) so
    # the engine swings them in the wind. An Irwin 38: LOA 11.66 m, draft ~1.5 m; under sail ~3-4 m/s in a breeze, a
    # cruiser's engine to ~7 m/s
    'sailboat': dict(
        src='source/vehicles/sailboat/sailboat.glb', kind='boat', length_m=11.66, axes=('-z', '+y'),
        credit='"Irwin 38" by BoatUS Foundation (boatusfoundation)\n'
               '    https://sketchfab.com/3d-models/irwin-38-d65a49c62a7a4b038d650a264df91026',
        drop={'Clear_032Glass.001', 'Dark_032Glass.001', 'Mirror.001'},
        draft_m=1.5, sails=True,
        blue_to_red=True,   # (user 2026-11-15: "make it red instead of blue" -- its navy hull and stripe)
        drive=(1.6, 7.0, 2.5, 1.0, 2.0), steer=(0.55, 6.0, 4.0), cam=(18.0, 6.0), reach=9.0),
    # THE CANOE (user 2026-11-28: "can you find me a high quality canoe and voxelize it. I want a wooden canoe" + "put it in
    # water.bat" + "summon with /canoe"): Sketchfab's "Light brown wooden Canoe" (CC-BY), a ribbed wooden hull with its
    # thwarts and seats, one textured material. The file is y-up, its length along z (0.6 units long, 0.18 across -- a
    # beamy hull), so it is scaled to a 3.6 m solo / pack canoe: ~1.06 m across, ~0.64 m deep. Paddled: ~1 m/s^2 to 2.4 m/s
    # (a brisk paddle, ~9 km/h), a slow, wide turn; it sits ~15 cm deep
    'canoe': dict(
        src='source/vehicles/canoe/canoe.glb', kind='boat', length_m=3.6, nose='+z',
        credit='"Light brown wooden Canoe" by fernandezabiuso24\n'
               '    https://sketchfab.com/3d-models/3c602bc5cce54338a78495cf18c6baf6',
        draft_m=0.15,
        wood=((92, 52, 28), (214, 158, 98)),   # (cedar: a dark heartwood to a honey sapwood -- see wood above)
        drive=(0.9, 2.4, 1.5, 0.6, 1.2), steer=(0.7, 3.0, 3.0), cam=(6.0, 2.0), reach=4.0),
}


# ------------------------------------------------------------------------------------------------------------ the glb
class Glb:
    def __init__(self, path):
        d = open(path, 'rb').read()
        clen = struct.unpack_from('<I', d, 12)[0]
        self.js = json.loads(d[20:20 + clen])
        self.bin = d[20 + clen + 8:]
        self.parent = {}
        for i, n in enumerate(self.js['nodes']):
            for c in n.get('children', []):
                self.parent[c] = i
        self.mats = [m.get('name', '?') for m in self.js.get('materials', [])]
        self._img = {}

    def acc(self, ai):
        js = self.js
        a = js['accessors'][ai]
        bv = js['bufferViews'][a['bufferView']]
        off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        n = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        dt = np.dtype({5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32,
                       5126: np.float32}[a['componentType']])
        st = bv.get('byteStride')
        if st and st != dt.itemsize * n:
            raw = np.lib.stride_tricks.as_strided(np.frombuffer(self.bin, np.uint8, offset=off),
                                                  shape=(a['count'], dt.itemsize * n), strides=(st, 1))
            out = raw.copy().view(dt).reshape(a['count'], n)
        else:
            out = np.frombuffer(self.bin, dt, a['count'] * n, off).reshape(a['count'], n)
        if a.get('normalized'):
            out = out.astype(np.float32) / float(np.iinfo(dt).max)
        return out

    def node_mat(self, n):
        if 'matrix' in n:
            return np.array(n['matrix'], dtype=np.float64).reshape(4, 4).T
        T = n.get('translation', [0, 0, 0])
        x, y, z, w = n.get('rotation', [0, 0, 0, 1])
        S = n.get('scale', [1, 1, 1])
        r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                      [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                      [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        m = np.eye(4)
        m[:3, :3] = r * np.array(S)[None, :]
        m[:3, 3] = T
        return m

    def world_mat(self, ni):
        m = self.node_mat(self.js['nodes'][ni])
        while ni in self.parent:
            ni = self.parent[ni]
            m = self.node_mat(self.js['nodes'][ni]) @ m
        return m

    def image(self, ii):
        if ii not in self._img:
            im = self.js['images'][ii]
            bv = self.js['bufferViews'][im['bufferView']]
            raw = self.bin[bv.get('byteOffset', 0):bv.get('byteOffset', 0) + bv['byteLength']]
            self._img[ii] = np.asarray(Image.open(io.BytesIO(raw)).convert('RGBA'))
        return self._img[ii]

    def base_texture(self, mi):
        pb = self.js['materials'][mi].get('pbrMetallicRoughness', {})
        t = pb.get('baseColorTexture')
        if t is None:
            return None
        return self.image(self.js['textures'][t['index']]['source'])

    def under(self, ni, root):
        """is node ni the node named `root` or below it"""
        while True:
            if self.js['nodes'][ni].get('name') == root:
                return True
            if ni not in self.parent:
                return False
            ni = self.parent[ni]

    def triangles(self, only=None):
        """every triangle (world metres) with its material index and its UVs (or None) -- only the subtree of the node
        named `only` when given (a file that is a SCENE: the biplane's is a squadron of them in clouds and rain)"""
        out = []
        for ni, n in enumerate(self.js['nodes']):
            if 'mesh' not in n:
                continue
            if only and not self.under(ni, only):
                continue
            M = self.world_mat(ni)
            for pr in self.js['meshes'][n['mesh']]['primitives']:
                if pr.get('mode', 4) != 4:
                    continue
                pos = self.acc(pr['attributes']['POSITION']).astype(np.float64)
                idx = self.acc(pr['indices']).astype(np.int64).ravel() if 'indices' in pr else np.arange(len(pos))
                idx = idx[:len(idx) // 3 * 3].reshape(-1, 3)
                wp = (M[:3, :3] @ pos.T).T + M[:3, 3]
                uv = self.acc(pr['attributes']['TEXCOORD_0']).astype(np.float64) if 'TEXCOORD_0' in pr['attributes'] else None
                out.append((wp[idx], pr.get('material', -1), uv[idx] if uv is not None else None))
        return out


# ------------------------------------------------------------------------------------------------------------ colour
def srgb_mul(tex_srgb, factor_lin):
    lin = (tex_srgb / 255.0) ** 2.2 * np.asarray(factor_lin[:3])[None, :]
    return np.clip(lin ** (1 / 2.2) * 255.0, 0, 255)


def livery(rule, col):
    """recolour a texture's samples (the airliner: no airline's titles or tail art)"""
    if isinstance(rule, tuple):
        return np.tile(np.array(rule, np.float64), (len(col), 1))
    if rule == 'red_flat_keep_dark':
        # (the airliner: FLAT red, or the old airline's titles and tail art show through as shades of it)
        mx, mn = col.max(1), col.min(1)
        keep = (mx < 90) & (mx - mn < 28)
        out = np.tile(np.array(RED, np.float64), (len(col), 1))
        out[keep] = col[keep]
        return out
    if rule == 'blue_to_orange':
        # (the trainer: user 2026-11-20, the Navy's TH-57s in their red-orange and white -- every blue texel the trainers'
        #  red-orange at its own shade; the white, the greys and the black stay)
        blue = (col[:, 2] > col[:, 0] + 40) & (col[:, 2] > col[:, 1] + 20)
        out = col.copy()
        lum = np.clip(col[blue].max(1) / 200.0, 0.6, 1.1)
        out[blue] = np.array([214.0, 62.0, 32.0])[None, :] * lum[:, None]
        return out
    if rule == 'red_keep_dark':
        # (user 11-12: "color the plane red") the light paint goes red, shaded by the texture's own light; the windows,
        # seams, tyres and every dark grey detail stay
        mx, mn = col.max(1), col.min(1)
        keep = (mx < 90) & (mx - mn < 28)
        lum = np.clip(col.mean(1) / 220.0, 0.6, 1.1)
        out = np.array(RED, np.float64)[None, :] * lum[:, None]
        out[keep] = col[keep]
        return out
    if rule == 'white_keep_dark':
        # the cabin windows, door seams and the cockpit glass stay (dark AND grey); every coloured stroke and the light
        # body goes white
        mx, mn = col.max(1), col.min(1)
        keep = (mx < 90) & (mx - mn < 28)
        out = np.tile(np.array([236.0, 238.0, 240.0]), (len(col), 1))
        out[keep] = col[keep]
        return out
    return col


def accents_cessna(pts, col, cfg):
    """WHITE ACCENTS ON THE RED CESSNA (user 11-12, two photos: a red-and-white high wing, a red low wing with white
    trim) -- only on the red paint (the windows, tyres and dark parts are left): the belly white under a cheatline that
    sweeps up toward the tail, a white pinstripe over it, white wingtip bands, a white fin cap and stabilizer tips; the
    propeller's spinner white and its blades dark grey with white tips. Heights measured off the voxel body: the belly
    0.5 m up at the nose to 0.9 m at the tail, the cabin top 2.0-2.3 m, the fin 2.6 m."""
    lo, hi = cfg['_box']
    white = np.array([238.0, 238.0, 236.0])
    out = col.copy()
    red = (col[:, 0] > 2.0 * col[:, 1] + 20) & (col[:, 0] > 2.0 * col[:, 2] + 20)
    along = hi[2] - pts[:, 2]                       # m from the nose
    up = pts[:, 1] - lo[1]                          # m over the ground
    dx = np.abs(pts[:, 0] - (lo[0] + hi[0]) / 2)    # m off the middle
    if cfg.get('_part') == 'prop':
        hx, hy = cfg['_hub']
        r = np.hypot(pts[:, 0] - hx, pts[:, 1] - hy)
        out[:] = (58.0, 60.0, 64.0)                 # the blades
        out[r > 0.88] = white                       # their tips
        out[r < 0.17] = white                       # the spinner
        return out
    half = (hi[0] - lo[0]) / 2
    # the cheatline SWEEPS DOWN to the tail, as on the photo's high wing: the cowl white to 1.45 m, the tail all red
    line = 1.45 - 0.11 * along
    fus = (dx < 0.7) & (along < 7.6) & (up < 2.0)
    w = fus & (up < line)
    w |= fus & (up > line + 0.1) & (up < line + 0.18) & (along < 7.3)   # the pinstripe
    wing = up > 1.7
    w |= wing & ((dx > half - 0.3) | ((dx > half - 0.75) & (dx < half - 0.6)))   # the wingtip bands
    w |= (along > 6.2) & (up > 2.35)                # the fin's cap
    w |= (along > 6.8) & (up < 2.0) & (dx > 1.45)   # the stabilizer's tips
    out[w & red] = white
    return out


ACCENTS = {'cessna': accents_cessna}


# THE MARKINGS on the Stearman's 1024 texture (x0, y0, x1, y1 in texels; ground = the paint the letters sit on): its "U.S.
# NAVY", the 985 on the band and the cowl, the N25-2 on the fin -- both fuselage sides. A game for sale wears no navy's
# markings, and the red plane should not read "985"
STEARMAN_MARKS = [((44, 403, 190, 438), 'red'), ((340, 410, 360, 425), 'red'),
                  ((14, 452, 34, 466), 'trim'), ((34, 452, 46, 466), 'red'),
                  ((544, 208, 686, 243), 'red'), ((837, 217, 856, 229), 'red'),
                  ((512, 256, 530, 270), 'trim'), ((530, 256, 541, 270), 'red')]
TRIM = (242, 242, 240)   # WHITE (user 2026-11-27 night: "THE BIPLANE IS YELLOW AND RED. IT SHOULD BE WHITE AND RED" -- the cream (232, 226, 206) snapped to a yellow in the world table; was a cream)


def livery_stearman(col, px, py, size, tex=None):
    """THE RED BIPLANE (user 2026-11-16: "voxelize a high quality bi plane. make it red"): the Stearman's yellow goes red,
    shaded by the texture's own light; its blue (the band, the fin, the wing panels) a cream trim; the tyres, wires,
    cockpit and every dark grey detail stay; the markings painted over in the paint around them"""
    sx, sy = px * 1024 // size[1], py * 1024 // size[0]
    mx, mn = col.max(1), col.min(1)
    dark = (mx < 90) & (mx - mn < 28)
    blue = (col[:, 2] > col[:, 0] + 30) & (col[:, 2] > col[:, 1] + 20)
    white = (mn > 170) & (mx - mn < 40)
    lum = np.clip(col[:, :2].mean(1) / 200.0, 0.65, 1.1)
    out = np.array(RED, np.float64)[None, :] * lum[:, None]
    out[blue | white] = TRIM
    out[dark] = col[dark]
    for (x0, y0, x1, y1), ground in STEARMAN_MARKS:
        inb = (sx >= x0) & (sx < x1) & (sy >= y0) & (sy < y1)
        out[inb & ~blue & ~white] = RED if ground == 'red' else TRIM
        out[inb & (blue | white)] = TRIM
    return out


_EC135_MASKS = {}


def livery_ec135(col, px, py, size, tex=None):
    """THE HELICOPTER IN RED (user 2026-11-20: "can you repaint the helicopter"): its rescue livery -- yellow, with a club's
    huge black letters, a registration, badges and an EU flag on the fin -- made the vehicles' red: every yellow texel red
    at its own shade, and every dark mark ENCLOSED by yellow (the letters, the badges -- found on the texture itself: the
    yellow's holes filled, and its gaps under ~5% of the texture closed) a flat red; the orange stripes and the blue flag
    (stars and all) white trim. What is dark and NOT inside the yellow -- the window frames, the metal -- stays"""
    from scipy import ndimage
    key = id(tex)
    if key not in _EC135_MASKS:
        h, w = tex.shape[:2]
        k = max(1, h // 1024)
        t = tex[::k, ::k, :3].astype(np.int32)
        r, g, b = t[..., 0], t[..., 1], t[..., 2]
        yellow = (r > 120) & (g > 100) & (b < 110) & (r - b > 70) & (g - b > 60) & (np.abs(r - g) < 70)
        orange = (r > 170) & (g > 30) & (g < 150) & (b < 80) & (r - g > 70)
        blue = (b > 90) & (b - r > 40)
        disk = lambda R: (np.add.outer(np.arange(-R, R + 1) ** 2, np.arange(-R, R + 1) ** 2) <= R * R)
        trim = ndimage.binary_closing(blue | orange, structure=disk(6))
        trim = ndimage.binary_fill_holes(trim)
        red = ndimage.binary_fill_holes(yellow) | ndimage.binary_closing(yellow, structure=disk(max(4, 24 // k)))
        red &= ~trim
        _EC135_MASKS[key] = (k, red, trim, yellow)
    k, red, trim, yellow = _EC135_MASKS[key]
    yy, xx = np.clip(py // k, 0, red.shape[0] - 1), np.clip(px // k, 0, red.shape[1] - 1)
    out = col.copy()
    isy = yellow[yy, xx]
    lum = np.clip((col[:, 0] + col[:, 1]) / 2.0 / 215.0, 0.55, 1.08)
    shade = np.where(isy, lum, 1.0)
    rm = red[yy, xx]
    out[rm] = np.array(RED, np.float64)[None, :] * shade[rm, None]
    tm = trim[yy, xx]
    out[tm] = np.array([236.0, 236.0, 232.0])[None, :] * np.clip(col[tm].max(1) / 230.0, 0.75, 1.0)[:, None]
    return out


LIVERY_UV = {'stearman': livery_stearman, 'ec135': livery_ec135}


# ------------------------------------------------------------------------------------------------------------ voxels
def samples(glb, tris, cfg, origin):
    """every surface sample -> (voxel index (N,3), colour (N,3))"""
    idx_all, col_all = [], []
    paint = cfg.get('paint', {})
    liv = cfg.get('livery', {})
    for t, mi, uv in tris:
        mname = glb.mats[mi] if mi >= 0 else ''
        mat = glb.js['materials'][mi] if mi >= 0 else {}
        pb = mat.get('pbrMetallicRoughness', {})
        factor = pb.get('baseColorFactor', [1, 1, 1, 1])
        blend = mat.get('alphaMode') in ('BLEND', 'MASK')
        tex = glb.base_texture(mi) if mi >= 0 and mname not in paint else None
        v0, v1, v2 = t[:, 0], t[:, 1], t[:, 2]
        e = np.maximum.reduce([np.linalg.norm(v1 - v0, axis=1), np.linalg.norm(v2 - v0, axis=1), np.linalg.norm(v2 - v1, axis=1)])
        nreq = np.minimum(400, np.maximum(1, np.ceil(e / (VOX * SAMPLE)).astype(np.int64)))
        for nn in np.unique(nreq):
            sel = np.nonzero(nreq == nn)[0]
            ii, jj = np.meshgrid(np.arange(nn + 1), np.arange(nn + 1), indexing='ij')
            keep = (ii + jj) <= nn
            a = (ii[keep] / nn)[None, :, None]
            b = (jj[keep] / nn)[None, :, None]
            c = 1.0 - a - b
            pts = (v0[sel][:, None, :] * a + v1[sel][:, None, :] * b + v2[sel][:, None, :] * c).reshape(-1, 3)
            if mname in paint:
                col = np.tile(np.array(paint[mname], np.float64), (len(pts), 1))
                alpha = np.ones(len(pts))
            elif tex is not None and uv is not None:
                u = (uv[sel][:, None, 0, :] * a + uv[sel][:, None, 1, :] * b + uv[sel][:, None, 2, :] * c).reshape(-1, 2)
                h, w = tex.shape[:2]
                px = (np.mod(u[:, 0], 1.0) * w).astype(np.int64).clip(0, w - 1)
                py = (np.mod(u[:, 1], 1.0) * h).astype(np.int64).clip(0, h - 1)
                texel = tex[py, px].astype(np.float64)
                col = srgb_mul(texel[:, :3], factor)
                alpha = texel[:, 3] / 255.0 * factor[3]
                if mname in cfg.get('livery_uv', {}):   # (a livery that needs WHERE on the texture: markings)
                    col = LIVERY_UV[cfg['livery_uv'][mname]](col, px, py, (h, w), tex=tex)
            else:
                col = np.tile(srgb_mul(np.array([[255.0, 255.0, 255.0]]), factor)[0], (len(pts), 1))
                alpha = np.full(len(pts), factor[3])
            if mname in liv:
                col = livery(liv[mname], col)
            if cfg.get('accents') and '_box' in cfg:
                col = ACCENTS[cfg['accents']](pts, col, cfg)
            ok = alpha >= 0.5 if blend else np.ones(len(pts), bool)
            idx_all.append(np.floor((pts[ok] - origin) / VOX).astype(np.int64))
            col_all.append(col[ok])
    if not idx_all:
        return np.zeros((0, 3), np.int64), np.zeros((0, 3))
    return np.concatenate(idx_all), np.concatenate(col_all)


def despeckle(v, rgb):
    """(user 11-12: "clean up the cars design") a voxel whose colour none of its six neighbours wears, where four or
    more of them share one, takes that one -- the stray black and grey specks a texture's seams leave on the paint"""
    key = {tuple(p): i for i, p in enumerate(map(tuple, v))}
    out = rgb.copy()
    n = 0
    for i, p in enumerate(v):
        cols = []
        for d in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)):
            j = key.get((p[0] + d[0], p[1] + d[1], p[2] + d[2]))
            if j is not None:
                cols.append(tuple(rgb[j]))
        if len(cols) < 4 or tuple(rgb[i]) in cols:
            continue
        best = max(set(cols), key=cols.count)
        if cols.count(best) >= 4:
            out[i] = best
            n += 1
    print('  despeckle: %d voxels recoloured' % n)
    return out


def resolve(vi, col):
    """one colour a voxel: the (5-bit) colour most of its samples wear"""
    lo = vi.min(0)
    vi = vi - lo
    dims = vi.max(0) + 1
    flat = (vi[:, 0] * dims[1] + vi[:, 1]) * dims[2] + vi[:, 2]
    q = (np.clip(col, 0, 255).astype(np.int64) >> 3)
    ckey = (q[:, 0] << 10) | (q[:, 1] << 5) | q[:, 2]
    pair = flat * (1 << 15) + ckey
    up, cnt = np.unique(pair, return_counts=True)
    vox = up >> 15
    order = np.lexsort((-cnt, vox))
    up, vox = up[order], vox[order]
    first = np.r_[True, vox[1:] != vox[:-1]]
    vox, key = vox[first], up[first] & 0x7FFF
    x = vox // (dims[1] * dims[2])
    y = (vox // dims[2]) % dims[1]
    z = vox % dims[2]
    rgb = np.stack([(key >> 10) & 31, (key >> 5) & 31, key & 31], axis=1) * 8 + 4
    return np.stack([x, y, z], axis=1) + lo, rgb


# ------------------------------------------------------------------------------------------------------------ .vox
def chunk(cid, content, children=b''):
    return cid + struct.pack('<II', len(content), len(children)) + content + children


def vdict(d):
    out = struct.pack('<I', len(d))
    for k, v in d.items():
        out += struct.pack('<I', len(k)) + k.encode() + struct.pack('<I', len(v)) + v.encode()
    return out


def write_vox(path, mv, ci, pal, size=None):
    """mv: (N,3) from 0, x across / y along / z up; split into 256-a-side pieces under one group when bigger. `size`:
    the model's box when it must be bigger than its voxels (the propeller: centred on its hub)"""
    size = mv.max(0) + 1 if size is None else np.maximum(np.asarray(size), mv.max(0) + 1)
    rgba = b''.join(struct.pack('<BBBB', *(int(c) for c in (pal[i] if i < len(pal) else (0, 0, 0))), 255) for i in range(256))
    data = np.concatenate([mv, ci[:, None].astype(np.int64)], axis=1)
    if size.max() <= 256:
        body = chunk(b'SIZE', struct.pack('<III', *[int(s) for s in size]))
        body += chunk(b'XYZI', struct.pack('<I', len(data)) + data.astype(np.uint8).tobytes())
        body += chunk(b'RGBA', rgba)
        open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
        return size, 1
    n = [int(np.ceil(s / 256)) for s in size]
    models, nodes, kids = b'', b'', []
    pieces = 0
    nid = 2                                   # 0 the root nTRN, 1 the nGRP
    for a in range(n[0]):
        for b in range(n[1]):
            for c in range(n[2]):
                lo = np.array([a, b, c]) * 256
                m = np.all((mv >= lo) & (mv < lo + 256), axis=1)
                if not m.any():
                    continue
                pv = mv[m] - lo
                ps = np.minimum(256, size - lo)
                models += chunk(b'SIZE', struct.pack('<III', *[int(s) for s in ps]))
                models += chunk(b'XYZI', struct.pack('<I', int(m.sum())) +
                                np.concatenate([pv, ci[m][:, None].astype(np.int64)], axis=1).astype(np.uint8).tobytes())
                centre = lo + ps // 2                      # (vox.h: min corner = translation - size / 2, truncated)
                t = '%d %d %d' % tuple(int(v) for v in centre)
                nodes += chunk(b'nTRN', struct.pack('<i', nid) + vdict({}) + struct.pack('<iiii', nid + 1, -1, -1, 1) +
                               vdict({'_t': t}))
                nodes += chunk(b'nSHP', struct.pack('<i', nid + 1) + vdict({}) + struct.pack('<i', 1) +
                               struct.pack('<i', pieces) + vdict({}))
                kids.append(nid)
                nid += 2
                pieces += 1
    head = chunk(b'nTRN', struct.pack('<i', 0) + vdict({}) + struct.pack('<iiii', 1, -1, -1, 1) + vdict({}))
    head += chunk(b'nGRP', struct.pack('<i', 1) + vdict({}) + struct.pack('<i', len(kids)) + b''.join(struct.pack('<i', k) for k in kids))
    body = chunk(b'PACK', struct.pack('<I', pieces)) + models + head + nodes + chunk(b'RGBA', rgba)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', body))
    return size, pieces


def to_mv(v, ext):
    """grid (x across, y up, z along nose +) -> MV (x across, y along nose at 0, z up), from `ext`'s corner"""
    lo, hi = ext
    return np.stack([v[:, 0] - lo[0], hi[2] - v[:, 2], v[:, 1] - lo[1]], axis=1)


# ------------------------------------------------------------------------------------------------------------ one vehicle
def build(name, info=False):
    cfg = VEHICLES[name]
    glb = Glb(os.path.join(ROOT, cfg['src']))
    tris = glb.triangles(cfg.get('only'))
    # A FILE THAT IS NOT y-UP (cfg axes = (up, nose), e.g. the sailboat's ('-z', '+y')): turned first into glTF's own frame
    # -- y up, the nose along +z, right-handed -- and then everything below runs as for any other
    if cfg.get('axes'):
        ax = {'+x': (1, 0, 0), '-x': (-1, 0, 0), '+y': (0, 1, 0), '-y': (0, -1, 0), '+z': (0, 0, 1), '-z': (0, 0, -1)}
        ey, ez = np.array(ax[cfg['axes'][0]], float), np.array(ax[cfg['axes'][1]], float)
        R0 = np.stack([np.cross(ey, ez), ey, ez])
        tris = [(t @ R0.T, mi, uv) for t, mi, uv in tris]
        cfg['nose'] = '+z'
    # A FILE POSED IN FLIGHT (cfg level = (fuselage, wing, prop, seat) materials -- the stunt plane, 2026-11-16: rigged and
    # saved banked, pitched and turned): put level from its own parts -- the fuselage's long axis is the nose line (toward
    # the propeller), the wing's long axis across, up is what is left (toward the seat) -- turned into y up, nose +z
    if cfg.get('level'):
        fus, wing, prop, seat = cfg['level']
        def pts_of(mat):
            mi_ = glb.mats.index(mat)
            return np.concatenate([t.reshape(-1, 3) for t, mi, _ in tris if mi == mi_])
        def axis(p):
            q = p - p.mean(0)
            return np.linalg.svd(q, full_matrices=False)[2][0]
        fp, wp = pts_of(fus), pts_of(wing)
        ez = axis(fp)
        if np.dot(pts_of(prop).mean(0) - fp.mean(0), ez) < 0:
            ez = -ez
        ex = axis(wp)
        ex = ex - ez * np.dot(ex, ez)
        ex /= np.linalg.norm(ex)
        ey = np.cross(ez, ex)
        if np.dot(pts_of(seat).mean(0) - fp.mean(0), ey) < 0:
            ey, ex = -ey, -ex   # (the seat is above: turn about the nose line)
        R0 = np.stack([ex, ey, ez])
        tris = [(t @ R0.T, mi, uv) for t, mi, uv in tris]
        print('  levelled: nose %s, wing %s, up %s (file axes)' % (np.round(ez, 3), np.round(ex, 3), np.round(ey, 3)))
    drop = cfg.get('drop', set())
    keep = [(t, mi, uv) for t, mi, uv in tris if (glb.mats[mi] if mi >= 0 else '') not in drop]
    for c in cfg.get('cut', []):   # (boxes cut out of some materials -- a car's aerial)
        lo_c, hi_c, cut_n, kept = np.asarray(c['lo']), np.asarray(c['hi']), 0, []
        for t, mi, uv in keep:
            if (glb.mats[mi] if mi >= 0 else '') in c['mats']:
                m = t.mean(1)
                inside = np.all((m >= lo_c) & (m <= hi_c), axis=1)
                cut_n += int(inside.sum())
                if inside.all():
                    continue
                if inside.any():
                    t, uv = t[~inside], (uv[~inside] if uv is not None else None)
            kept.append((t, mi, uv))
        keep = kept
        print('  cut %d triangles in %s..%s' % (cut_n, tuple(c['lo']), tuple(c['hi'])))
    allp = np.concatenate([t.reshape(-1, 3) for t, _, _ in keep])
    lo, hi = allp.min(0), allp.max(0)
    ext = hi - lo
    print('%s: %d triangles kept of %d; extent x %.2f y %.2f z %.2f (file units)' % (
        name, sum(len(t) for t, _, _ in keep), sum(len(t) for t, _, _ in tris), *ext))
    if info:
        per = {}
        for t, mi, uv in tris:
            k = glb.mats[mi] if mi >= 0 else '-'
            p = t.reshape(-1, 3)
            a = per.setdefault(k, [0, p.min(0), p.max(0)])
            a[0] += len(t)
            a[1] = np.minimum(a[1], p.min(0))
            a[2] = np.maximum(a[2], p.max(0))
        for k, (n, a, b) in per.items():
            print('   %-28s %8d tris  x %.2f..%.2f  y %.2f..%.2f  z %.2f..%.2f' % (k, n, a[0], b[0], a[1], b[1], a[2], b[2]))
        return
    # TURN: nose along +z (glTF y stays up). `nose` given, or the longer horizontal axis for a car; a plane says its own
    nose = cfg.get('nose') or ('+z' if ext[2] >= ext[0] else '+x')
    R = {'+z': np.eye(3), '-z': np.diag([-1.0, 1.0, -1.0]),
         '+x': np.array([[0, 0, -1.0], [0, 1, 0], [1.0, 0, 0]]), '-x': np.array([[0, 0, 1.0], [0, 1, 0], [-1.0, 0, 0]])}[nose]
    # (the right of a nose-along-+z vehicle, y up, is -x in glTF's right-handed frame; the .vox wants +x = right)
    R = np.diag([-1.0, 1.0, 1.0]) @ R
    along = ext[2] if nose[1] == 'z' else ext[0]
    s = cfg['length_m'] / along
    tris2 = []
    for t, mi, uv in keep:
        tris2.append(((t - lo) @ R.T * s, mi, uv))
    allp = np.concatenate([t.reshape(-1, 3) for t, _, _ in tris2])
    lo2, hi2 = allp.min(0), allp.max(0)
    ground = lo2[1]
    cfg['_box'] = (lo2, hi2)
    print('  scale x%.5f -> %.2f across, %.2f up, %.2f along (m)' % (s, *(hi2 - lo2)))
    origin = np.array([lo2[0], ground, lo2[2]])

    # THE SEPARATE MOVING PIECES: a car's four wheels (each round its own hub), a plane's propeller
    pieces = {}
    body_tris = tris2
    if cfg['kind'] == 'car':
        tyre = glb.mats.index(cfg['tyre'])
        tp = np.concatenate([t.reshape(-1, 3) for t, mi, _ in tris2 if mi == tyre])
        mid = (lo2 + hi2) / 2
        boxes = {}
        for k, sx, sz in (('front_r', 1, 1), ('front_l', -1, 1), ('rear_r', 1, -1), ('rear_l', -1, -1)):
            q = tp[((tp[:, 0] - mid[0]) * sx > 0) & ((tp[:, 2] - mid[2]) * sz > 0)]
            boxes[k] = (q.min(0) - 0.01, q.max(0) + 0.01)
        groups = {k: [] for k in boxes}
        body_tris = []
        for t, mi, uv in tris2:
            c = t.mean(1)
            used = np.zeros(len(t), bool)
            wm = cfg.get('wheel_mats')
            turns = wm is None or glb.mats[mi] in wm
            for k, (a, b) in boxes.items():
                inside = np.all((t.min(1) >= a) & (t.max(1) <= b), axis=1) & ~used & turns
                # (only what turns with the wheel: the tyre, the rim and its cap -- the brake and the arch stay)
                if inside.any():
                    groups[k].append((t[inside], mi, uv[inside] if uv is not None else None))
                    used |= inside
            if (~used).any():
                body_tris.append((t[~used], mi, uv[~used] if uv is not None else None))
        for k, g in groups.items():
            allw = np.concatenate([t.reshape(-1, 3) for t, _, _ in g])
            a, b = allw.min(0), allw.max(0)
            c = (a + b) / 2
            r = max(b[1] - a[1], b[2] - a[2]) / 2
            n = int(np.ceil(r / VOX))
            o = np.array([a[0], c[1] - n * VOX, c[2] - n * VOX])
            vi, col = samples(glb, g, cfg, o)
            vi[:, 1:] = np.clip(vi[:, 1:], 0, 2 * n - 1)
            pieces[k] = (vi, col, c, n)
    elif cfg.get('rotor_mat'):
        # A HELICOPTER'S MAIN ROTOR (user 2026-11-20: "make sure the propeller works"): the rotor material's triangles in the
        # top rotor_top_m of it (the blades and hub -- the tail fan below stays in the body), as their own piece: a square
        # 2n x 2n round the hub, thin in UP, spun about the vertical by the engine (kind heli)
        rm = glb.mats.index(cfg['rotor_mat'])
        pts = np.concatenate([t.reshape(-1, 3) for t, mi, _ in tris2 if mi == rm])
        ycut = pts[:, 1].max() - cfg['rotor_top_m']
        g, body_tris = [], []
        for t, mi, uv in tris2:
            sel = (t[:, :, 1].mean(1) > ycut) if mi == rm else np.zeros(len(t), bool)
            if sel.any():
                g.append((t[sel], mi, uv[sel] if uv is not None else None))
            if (~sel).any():
                body_tris.append((t[~sel], mi, uv[~sel] if uv is not None else None))
        allw = np.concatenate([t.reshape(-1, 3) for t, _, _ in g])
        # (THE HUB IS THE ROTOR HEAD, not the blades' box -- user 2026-11-20: "the properller is not spinner centered on the
        #  top" + a piece "hanging off" it: this model's blades are parked unevenly, so their box's middle was 0.6 m off the
        #  mast and the head swung round it. The head is where most of the rotor's vertices are: from their median, the mean
        #  of those within 1 m, eight times over)
        hub = np.median(allw[:, [0, 2]], axis=0)
        for _ in range(8):
            near = np.hypot(allw[:, 0] - hub[0], allw[:, 2] - hub[1]) < 1.0
            hub = allw[near][:, [0, 2]].mean(axis=0)
        if cfg.get('rotor_hub') == 'mast':   # (the mast's middle: the rotor's lowest 0.3 m -- see the JetRanger's entry)
            low = allw[allw[:, 1] < allw[:, 1].min() + 0.3]
            hub = np.array([(low[:, 0].min() + low[:, 0].max()) / 2, (low[:, 2].min() + low[:, 2].max()) / 2])
        r = np.hypot(allw[:, 0] - hub[0], allw[:, 2] - hub[1]).max()
        n = int(np.ceil(r / VOX))
        o = np.array([hub[0] - n * VOX, allw[:, 1].min(), hub[1] - n * VOX])
        vi, col = samples(glb, g, cfg, o)
        vi[:, 0] = np.clip(vi[:, 0], 0, 2 * n - 1)
        vi[:, 2] = np.clip(vi[:, 2], 0, 2 * n - 1)
        vi = vi + np.floor((o - origin) / VOX + 0.5).astype(np.int64) * 0   # (its own frame: the square's corner at 0)
        c = np.array([hub[0], (allw[:, 1].min() + allw[:, 1].max()) / 2, hub[1]])
        pieces['rotor'] = (vi, col, c, n)
        print('  main rotor: %d triangles, radius %.2f m, hub %.2f m up' % (sum(len(t) for t, _, _ in g), r, c[1] - ground))
        # ...AND THE TAIL ROTOR (cfg tail_mat -- user 2026-11-20: "make the propellor in the back spin as well"): that
        # material's triangles whole, their own piece -- a square 2n x 2n in up and along round its hub, thin across, spun
        # about the across axis by the engine (written as the vehicle's first "sail" line: a helicopter has no sails)
        if cfg.get('tail_mat'):
            tm = glb.mats.index(cfg['tail_mat'])
            gt, rest = [], []
            for t, mi, uv in body_tris:
                (gt if mi == tm else rest).append((t, mi, uv))
            body_tris = rest
            tp = np.concatenate([t.reshape(-1, 3) for t, _, _ in gt])
            th = np.median(tp[:, [1, 2]], axis=0)
            for _ in range(8):
                near = np.hypot(tp[:, 1] - th[0], tp[:, 2] - th[1]) < 0.25
                if near.any():
                    th = tp[near][:, [1, 2]].mean(axis=0)
            rt = np.hypot(tp[:, 1] - th[0], tp[:, 2] - th[1]).max()
            nt = int(np.ceil(rt / VOX))
            ot = np.array([tp[:, 0].min(), th[0] - nt * VOX, th[1] - nt * VOX])
            vt, ct = samples(glb, gt, cfg, ot)
            vt[:, 1] = np.clip(vt[:, 1], 0, 2 * nt - 1)
            vt[:, 2] = np.clip(vt[:, 2], 0, 2 * nt - 1)
            cc = np.array([(tp[:, 0].min() + tp[:, 0].max()) / 2, th[0], th[1]])
            pieces['tail'] = (vt, ct, cc, nt)
            print('  tail rotor: %d triangles, radius %.2f m, hub %.2f m up' % (sum(len(t) for t, _, _ in gt), rt, th[0] - ground))
    elif cfg.get('prop_mat'):
        pm = glb.mats.index(cfg['prop_mat'])
        pts = np.concatenate([t.reshape(-1, 3) for t, mi, _ in tris2 if mi == pm])
        tip = pts[np.argmax(pts[:, 2])]                 # (the spinner's point: the hub's axis)
        if cfg.get('prop_flat'):   # (blades only, flat in one plane -- the biplane: the hub is their middle, not a tip)
            tip = np.array([(pts[:, 0].min() + pts[:, 0].max()) / 2, (pts[:, 1].min() + pts[:, 1].max()) / 2, pts[:, 2].max()])
        zcut = tip[2] - cfg['prop_front_m']
        g, body_tris = [], []
        for t, mi, uv in tris2:
            sel = (t[:, :, 2].mean(1) > zcut) if mi == pm else np.zeros(len(t), bool)
            if sel.any():
                g.append((t[sel], mi, uv[sel] if uv is not None else None))
            if (~sel).any():
                body_tris.append((t[~sel], mi, uv[~sel] if uv is not None else None))
        allw = np.concatenate([t.reshape(-1, 3) for t, _, _ in g])
        r = np.hypot(allw[:, 0] - tip[0], allw[:, 1] - tip[1]).max()   # (the disc spins about the long axis)
        n = int(np.ceil(r / VOX))
        o = np.array([tip[0] - n * VOX, tip[1] - n * VOX, allw[:, 2].min()])
        cfg['_part'], cfg['_hub'] = 'prop', (tip[0], tip[1])
        vi, col = samples(glb, g, cfg, o)
        cfg['_part'] = 'body'
        vi[:, :2] = np.clip(vi[:, :2], 0, 2 * n - 1)
        c = np.array([tip[0], tip[1], (allw[:, 2].min() + allw[:, 2].max()) / 2])
        pieces['prop'] = (vi, col, c, n)
        print('  propeller: %d triangles, radius %.2f m, hub %.2f m up' % (sum(len(t) for t, _, _ in g), r, tip[1] - ground))

    # THE SKIN WINS (cfg outer -- the helicopter, 2026-11-20): a voxel the outer skin's materials reach takes ITS colour,
    # never a cabin's (seats, buttons, inner walls 10 cm under it -- they had won the vote and speckled the paint black);
    # the inside keeps only the voxels the skin does not reach
    outer = cfg.get('outer')
    if outer:
        skin = [tr for tr in body_tris if (glb.mats[tr[1]] if tr[1] >= 0 else '') in outer]
        rest = [tr for tr in body_tris if (glb.mats[tr[1]] if tr[1] >= 0 else '') not in outer]
        vs, cs = samples(glb, skin, cfg, origin)
        sv, sc = resolve(vs, cs)
        vr, cr = samples(glb, rest, cfg, origin)
        rv, rc = resolve(vr, cr)
        taken = {tuple(p) for p in sv.tolist()}
        k = np.array([tuple(p) not in taken for p in rv.tolist()], bool)
        bvox, brgb = np.concatenate([sv, rv[k]]), np.concatenate([sc, rc[k]])
        print('  outer skin: %d voxels, %d inside it' % (len(sv), int(k.sum())))
    else:
        vi, col = samples(glb, body_tris, cfg, origin)
        bvox, brgb = resolve(vi, col)
    brgb = despeckle(bvox, brgb)
    # BLUE TO RED (cfg blue_to_red): every voxel whose blue stands clear of its red and green -- a hull's navy, its stripe --
    # takes the vehicles' red at its own brightness (a navy's 90 the full red; the shade kept)
    if cfg.get('blue_to_red'):
        c = brgb.astype(np.int64)
        blue = (c[:, 2] > c[:, 0] + 25) & (c[:, 2] > c[:, 1] + 15)
        k = np.clip(c[blue, 2] / 90.0, 0.45, 1.25)[:, None]
        brgb = brgb.copy()
        brgb[blue] = np.clip(np.array(RED)[None, :] * k, 0, 255).astype(brgb.dtype)
        print('  blue_to_red: %d voxels repainted' % int(blue.sum()))
    # CEDAR, NOT NOISE (cfg wood -- the canoe, user 2026-11-28: "I want a wooden canoe"): its texture's baked shading came
    # through as near-black voxels and a few pinks and lilacs. Every voxel takes a warm cedar ramp at its own brightness,
    # stretched over the hull's own range (the 5th..95th percentile) -- the grain's light and dark kept, one wood
    if cfg.get('wood'):
        c = brgb.astype(np.float64)
        lum = c @ np.array([0.2126, 0.7152, 0.0722])
        lo, hi = np.percentile(lum, 5), np.percentile(lum, 95)
        t = np.clip((lum - lo) / max(hi - lo, 1.0), 0.0, 1.0)[:, None]
        dark, light = np.array(cfg['wood'][0], float), np.array(cfg['wood'][1], float)
        brgb = np.clip(dark + (light - dark) * t, 0, 255).astype(brgb.dtype)
        print('  wood: %d voxels on the cedar ramp' % len(brgb))
    # THE SAILS AS THEIR OWN PIECES (cfg sails -- user 2026-11-15: "have the sail sway in the wind like the trees"): the
    # file's sails share meshes with the mast, so they are found in the VOXELS -- sailcloth is bright and grey-white, over
    # the lifelines, and not the mast's column (the column with the most voxels high up). Forward of the mast: the JIB,
    # swung about its luff (the line from its tack up to its head); aft: the MAIN, swung about the mast
    sail_pieces = {}
    if cfg.get('sails'):
        c = brgb.astype(np.int64)
        hi_y = bvox[:, 1] > 0.45 * bvox[:, 1].max()
        cols, cnt = np.unique(bvox[hi_y][:, [0, 2]], axis=0, return_counts=True)
        mx, mz = cols[np.argmax(cnt)]
        # (the deck: the highest layer still a quarter as full as the fullest -- above it only the lifelines, the mast and
        #  the sails' thin cloth)
        layer = np.bincount(bvox[:, 1])
        deck = int(np.nonzero(layer > 0.25 * layer.max())[0].max())
        lum = c.min(1)
        white = (lum > 140) & (c.max(1) - c.min(1) < 30)
        mast = (np.abs(bvox[:, 0] - mx) <= 2) & (np.abs(bvox[:, 2] - mz) <= 2)
        sail = white & ~mast & (bvox[:, 1] > deck + 7)   # (over the lifelines, ~0.7 m)
        print('  sails: mast at column (%d, %d), deck ~%d voxels up; %d sail voxels' % (mx, mz, deck, int(sail.sum())))
        for nm, sel in (('main', sail & (bvox[:, 2] < mz)), ('jib', sail & (bvox[:, 2] > mz))):
            v = bvox[sel]
            if not len(v):
                continue
            if nm == 'main':
                piv, axis = np.array([mx + 0.5, deck, mz + 0.5]), np.array([0.0, 1.0, 0.0])
            else:
                head = v[np.argmax(v[:, 1])].astype(float)
                lowf = v[v[:, 1] < np.percentile(v[:, 1], 5)]
                tack = lowf[np.argmax(lowf[:, 2])].astype(float)
                axis = (head - tack) / max(np.linalg.norm(head - tack), 1e-6)
                piv = tack
            sail_pieces[nm] = (v, brgb[sel], piv, axis)
        keep_b = ~sail
        bvox, brgb = bvox[keep_b], brgb[keep_b]
    print('  body: %d voxels' % len(bvox))
    res = {k: resolve(p[0], p[1]) for k, p in pieces.items()}
    for k, (v, rgb, _, _) in sail_pieces.items():
        res['sail_' + k] = (v, rgb)

    # ONE PALETTE for the vehicle, at most MAX_COLOURS (median cut over every voxel's colour)
    allc = np.concatenate([brgb] + [r[1] for r in res.values()]).astype(np.uint8)
    im = Image.fromarray(allc.reshape(1, -1, 3), 'RGB').quantize(MAX_COLOURS, method=Image.Quantize.MEDIANCUT)
    pal = np.array(im.getpalette()[:3 * MAX_COLOURS], np.int64).reshape(-1, 3)
    ids = np.asarray(im).ravel().astype(np.int64)
    used = np.unique(ids)
    remap = np.zeros(MAX_COLOURS, np.int64)
    remap[used] = np.arange(1, len(used) + 1)
    pal = pal[used]
    # GREY MEANS GREY (cfg grey_below -- the F-16, user 2026-11-14: "the jet looks like theres green on it"): an entry
    # whose channels lie within grey_below of each other is a grey with a texture's faint olive or blue cast in it -- the
    # engine reads anything past 12 apart as a COLOUR and matches it by hue onto the world's table, whose nearest olive is
    # the grass. Such an entry becomes the pure grey of its own brightness; the real colours (the stores' orange, yellow,
    # blue, the markings' red) stay
    gb = cfg.get('grey_below', 0)
    if gb:
        greyed = 0
        for k in range(len(pal)):
            r, g, b = (int(v) for v in pal[k])
            if max(r, g, b) - min(r, g, b) < gb:
                y = int(round(0.2126 * r + 0.7152 * g + 0.0722 * b))
                pal[k] = (y, y, y)
                greyed += 1
        print('  grey_below %d: %d of %d colours made pure grey' % (gb, greyed, len(pal)))
    ci_all = remap[ids]
    cut = np.cumsum([len(brgb)] + [len(r[1]) for r in res.values()])
    bci = ci_all[:cut[0]]
    pci = {k: ci_all[cut[i]:cut[i + 1]] for i, k in enumerate(res)}

    os.makedirs(OUT, exist_ok=True)
    bext = (bvox.min(0), bvox.max(0))
    bmv = to_mv(bvox, bext)
    bsize, npieces = write_vox(os.path.join(OUT, name + '_body.vox'), bmv, bci, pal)
    print('  %s_body.vox %s in %d piece(s), %d colours' % (name, tuple(int(v) for v in bsize), npieces, len(pal)))
    bmid = (bvox.min(0) + bvox.max(0) + 1) / 2.0           # voxels, grid frame (x across, y up from the ground, z nose +)
    lines = ['# written by tools/voxelize_vehicle.py -- read by ForestApp::readVehicle (player/app_car.cpp)',
             '# lengths in VOXELS (10 cm) unless the key says _m; across + = the right, along + = toward the back',
             'kind %s' % cfg['kind'], 'body game/assets/vehicles/%s_body.vox' % name, 'bodyup %.2f' % bmid[1]]
    if cfg['kind'] == 'car':
        def wext(v):
            return (v.min(0), v.max(0))
        wf = res['front_r']
        wr = res['rear_r']
        write_vox(os.path.join(OUT, name + '_wheel.vox'), to_mv(wf[0], wext(wf[0])), pci['front_r'], pal)
        write_vox(os.path.join(OUT, name + '_wheel_rear.vox'), to_mv(wr[0], wext(wr[0])), pci['rear_r'], pal)
        lines += ['wheel game/assets/vehicles/%s_wheel.vox' % name, 'rearwheel game/assets/vehicles/%s_wheel_rear.vox' % name]
        hubs = []
        for k in ('front_r', 'front_l', 'rear_r', 'rear_l'):
            c, n = pieces[k][2], pieces[k][3]
            across = (c[0] - origin[0]) / VOX - bmid[0]
            along = bmid[2] - (c[2] - origin[2]) / VOX
            up = (c[1] - ground) / VOX
            hubs.append((k, along))
            lines.append('wheelpos %.2f %.2f %.2f %d' % (across, along, up, 1 if k.startswith('front') else 0))
        wr_m = pieces['front_r'][3] * VOX
        fz = np.mean([h[1] for h in hubs if h[0].startswith('front')])
        rz = np.mean([h[1] for h in hubs if h[0].startswith('rear')])
        lines += ['wheelr_m %.3f' % wr_m, 'wheelbase_m %.2f' % ((rz - fz) * VOX),
                  'drive_m %.2f %.2f %.2f %.2f %.2f' % cfg['drive'], 'steer %.2f %.2f %.2f' % cfg['steer']]
    if 'prop' in pieces:
        v = res['prop'][0]
        n = pieces['prop'][3]
        pext = (np.array([0, 0, v[:, 2].min()]), np.array([2 * n - 1, 2 * n - 1, v[:, 2].max()]))
        # (the prop's own .vox: x across, y = its thin axis along the plane, z up -- spun about y by the engine)
        write_vox(os.path.join(OUT, name + '_prop.vox'), to_mv(v, pext), pci['prop'], pal,
                  size=np.array([2 * n, int(v[:, 2].max() - v[:, 2].min()) + 1, 2 * n]))
        c = pieces['prop'][2]
        lines += ['prop game/assets/vehicles/%s_prop.vox' % name,
                  'proppos %.2f %.2f %.2f' % ((c[0] - origin[0]) / VOX - bmid[0], bmid[2] - (c[2] - origin[2]) / VOX,
                                             (c[1] - ground) / VOX)]
    if 'rotor' in pieces:
        v = res['rotor'][0]
        n = pieces['rotor'][3]
        y0, y1 = v[:, 1].min(), v[:, 1].max()
        pext = (np.array([0, y0, 0]), np.array([2 * n - 1, y1, 2 * n - 1]))
        # (its .vox: x across, y along, z up -- the 2n square round the hub, as thin as the blades and hub are tall)
        write_vox(os.path.join(OUT, name + '_rotor.vox'), to_mv(v, pext), pci['rotor'], pal,
                  size=np.array([2 * n, 2 * n, int(y1 - y0) + 1]))
        c = pieces['rotor'][2]
        lines += ['prop game/assets/vehicles/%s_rotor.vox' % name,
                  'proppos %.2f %.2f %.2f' % ((c[0] - origin[0]) / VOX - bmid[0], bmid[2] - (c[2] - origin[2]) / VOX,
                                             (c[1] - ground) / VOX)]
    if 'tail' in pieces:
        v = res['tail'][0]
        n = pieces['tail'][3]
        x0, x1 = v[:, 0].min(), v[:, 0].max()
        pext = (np.array([x0, 0, 0]), np.array([x1, 2 * n - 1, 2 * n - 1]))
        write_vox(os.path.join(OUT, name + '_tail.vox'), to_mv(v, pext), pci['tail'], pal,
                  size=np.array([int(x1 - x0) + 1, 2 * n, 2 * n]))
        c = pieces['tail'][2]
        # (voxels from the body's middle: across + right, along + aft, up -- as a sail's; it turns about across)
        ax, al, upm = (c[0] - origin[0]) / VOX - bmid[0], bmid[2] - (c[2] - origin[2]) / VOX, (c[1] - ground) / VOX - bmid[1]
        lines.append('sail game/assets/vehicles/%s_tail.vox %.2f %.2f %.2f %.2f %.2f %.2f 1 0 0' % (name, ax, al, upm, ax, al, upm))
    if cfg['kind'] == 'boat':
        # (it floats at its waterline, not its keel: the body's middle that far over the water; the sails' pieces with
        #  their middles, pivots and swing axes -- all from the body's middle, voxels: across + right, along + aft, up)
        lines[4] = 'bodyup %.2f' % (bmid[1] - cfg['draft_m'] / VOX)
        lines += ['draft_m %.2f' % cfg['draft_m'], 'drive_m %.2f %.2f %.2f %.2f %.2f' % cfg['drive'],
                  'steer %.2f %.2f %.2f' % cfg['steer']]
        for k, (v, rgb, piv, axis) in sail_pieces.items():
            rv, _ = res['sail_' + k]
            write_vox(os.path.join(OUT, '%s_%s.vox' % (name, k)), to_mv(rv, (rv.min(0), rv.max(0))), pci['sail_' + k], pal)
            pm = (rv.min(0) + rv.max(0) + 1) / 2.0
            lines.append('sail game/assets/vehicles/%s_%s.vox %.2f %.2f %.2f %.2f %.2f %.2f %.3f %.3f %.3f' % (
                name, k, pm[0] - bmid[0], bmid[2] - pm[2], pm[1] - bmid[1], piv[0] - bmid[0], bmid[2] - piv[2],
                piv[1] - bmid[1], axis[0], -axis[2], axis[1]))
            print('  sail %s: %d voxels' % (k, len(rv)))
    if cfg['kind'] in ('plane', 'heli'):
        f = cfg['fly']
        lines.append('fly_m %.1f %.1f %.1f %.1f %.2f %.2f %.2f' % (f['vr'], f['cruise'], f['top'], f['stall'], f['thrust'],
                                                                f['turn'], f['climb']))
    lines += ['box_m %.2f %.2f %.2f' % (bsize[1] * VOX / 2, bsize[0] * VOX / 2, bsize[2] * VOX / 2),
              'cam_m %.2f %.2f' % cfg['cam'], 'reach_m %.1f' % cfg['reach'], 'spin_dps 45']
    open(os.path.join(OUT, name + '.vehicle'), 'w', newline='\n').write('\n'.join(lines) + '\n')
    print('  ' + '\n  '.join(lines[2:]))
    preview(name, bvox, brgb)
    credits(name, cfg)


def preview(name, v, c):
    def view(drop, flip_cols=False, flip_rows=True, from_max=True):
        V = v - v.min(0)
        keep = [a for a in range(3) if a != drop]
        depth = V[:, drop] if from_max else -V[:, drop]
        dims = V.max(0) + 1
        img = np.zeros((dims[keep[1]], dims[keep[0]], 3), np.uint8) + 30
        o = np.argsort(depth)
        sh = 0.55 + 0.45 * (depth[o] - depth.min()) / max(1, depth.max() - depth.min())
        img[V[o, keep[1]], V[o, keep[0]]] = np.clip(c[o] * sh[:, None], 0, 255)
        if flip_rows:
            img = img[::-1]
        if flip_cols:
            img = img[:, ::-1]
        k = max(1, 4 if dims.max() < 200 else 2)
        return Image.fromarray(img).resize((img.shape[1] * k, img.shape[0] * k), Image.NEAREST)
    side = view(0, flip_cols=True).rotate(90, expand=True).transpose(Image.FLIP_TOP_BOTTOM)
    front = view(2, flip_cols=True)
    top = view(1, flip_rows=False).rotate(90, expand=True)
    W = max(side.width, top.width) + front.width + 30
    H = side.height + top.height + 30
    sheet = Image.new('RGB', (W, H), (20, 20, 22))
    sheet.paste(side, (10, 10))
    sheet.paste(top, (10, side.height + 20))
    sheet.paste(front, (max(side.width, top.width) + 20, 10))
    p = os.path.join(ROOT, 'source', 'vehicles', name, name + '_preview.png')
    sheet.save(p)
    print('  preview ->', p)


def credits(name, cfg):
    p = os.path.join(OUT, 'CREDITS.txt')
    txt = open(p).read() if os.path.exists(p) else ''
    tag = '[%s]' % name
    if tag in txt:
        return
    # (cfg licence: a model that is not CC-BY names its own -- the JetRanger's Sketchfab Free Standard, 2026-11-20)
    txt += ('\n%s (%s)\n    %s\n  Changed: voxelised at 10 cm by '
            'tools/voxelize_vehicle.py%s, the glass left out.\n') % (
        tag, cfg.get('licence', 'CC-BY 4.0 -- https://creativecommons.org/licenses/by/4.0/'), cfg['credit'],
        {'sports_car': ', repainted red', 'cessna172': ', repainted red', 'a320': ', its airline livery painted over (red)', 'sailboat': ', its navy hull painted red, its sails cut out as their own pieces', 'stearman': ', one plane of its formation, repainted red with a cream trim, its markings painted over',
         'ec135': ', its rescue livery repainted red (its lettering and badges painted over), its main rotor cut out to spin',
         'bell206': ', its blue repainted red-orange, its main rotor cut out to spin',
         'canoe': ', recoloured on one cedar ramp by brightness (its baked shading evened out), scaled to a 3.6 m canoe'}.get(name, ''))
    open(p, 'w', newline='\n').write(txt)


if __name__ == '__main__':
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(VEHICLES)
    for nm in names:
        build(nm, info='--info' in sys.argv)
