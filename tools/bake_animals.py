"""bake_animals.py -- the deer, the bear and the camel from rigged, animated
models, voxelised at 10 cm.

(user 2026-09-28: "do the recommended pipeline for the procedurally generated
life" -> Sketchfab scans chosen.)

SOURCES (C:/voxelbit/source/animals, CC-BY -- see CREDITS in game/assets/life):
  deer.glb   "Deer Animated Cel Shading 3D Model"  by WildMesh 3D  (55 animations)
  bear.glb   "Realistic Animated Bear 3D Model"    by WildMesh 3D  (81 animations)
  camel.glb  "Camel"                                by eb78         (idle x2, walk)

  1. tools/glb_frames.py (inside Blender) samples each chosen animation into
     posed meshes, with each triangle's colour read from the artist's texture.
  2. this: the animal is turned to face -y, stood on z = 0, scaled so its
     withers stand at the height the game wants (twice the real animal for the
     adult deer, bear and camel -- the user's "2x" -- the cub at 1x), and
     voxelised at 10 cm by COVERAGE (4x4x4 samples, 3-axis ray-parity vote).
     Each voxel takes the colour of the nearest triangles; the colours of the
     whole animal are reduced to a small palette so every frame shares it.
  3. <life>/<name>/<clip>/NN.vox + <life>/<name>/clips.json (frames, fps, the
     ground speed each cycle was animated at, scaled with the size).

  python tools/bake_animals.py [deer_doe deer_buck bear bear_cub camel alligator redfox]
"""
import json
import math
import os
import struct
import subprocess
import sys

import numpy as np
from scipy.spatial import cKDTree

SRC = 'C:/voxelbit/source/animals'
LIFE = 'C:/voxelbit/game/assets/life'
BLENDER = 'C:/Program Files/Blender Foundation/Blender 4.4/blender.exe'
V = 0.1          # THE RULE
SUB = 4

# name -> (source glb, spec, target withers height m, objects dropped, size factor for timing)
ANIMALS = {
    # mule deer, twice size: buck 2.0 m at the withers, the doe 0.9 of him
    # ...THE BUCK UPGRADED (user 2026-10-02: "upgrade the deer (buck) to the
    # buck located in the zip file"): WildMesh's purchased "Deer Animated"
    # (Animated Animals 1.0), 58 actions, the antlers its Chifre mesh. The doe
    # stays on the Sketchfab deer below; the old buck was
    #   'deer_buck': ('deer', 'deer.spec.json', 2.00, [], 2.0),
    'deer_buck': ('wildmesh/Deer 1.0/Deer Animated.fbx', 'deer_wm.spec.json', 2.00, [], 2.0),
    # ...THE DOE UPGRADED (user 2026-10-02: "work on the new doe. make sure to
    # keep the old doe and let me switch between them"): WildMesh's purchased
    # doe -- rigged, NO actions in its FBX (the .blend is from a newer Blender)
    # -- driven by its deer's 58 on the same Rig* skeleton (spec actions_from).
    # The old doe's frames were kept as life/deer_doe_old; it was
    #   'deer_doe':  ('deer', 'deer.spec.json', 1.80, ['Chifre_Chifre_0'], 2.0),
    'deer_doe':  ('wildmesh/Doe 1.0/Doe Animated.fbx', 'doe_wm.spec.json', 1.80, [], 2.0),
    # ELK (user 2026-10-02: "add the elk to the game. the birch forest and the pine
    # forest. and the oak forest"): WildMesh's purchased "Elk Animated", 57
    # actions on the deer's Rig* skeleton -- the deer's clip mapping. A bull:
    # Wikipedia's 1.3-1.5 m at the shoulder, ~1.4x a mule deer's -- 2.6 m here,
    # between the buck (2.0, drawn at 2x) and the moose (2.9) as in life.
    'elk':       ('wildmesh/Elk 1.0/Elk Animated.fbx', 'elk_wm.spec.json', 2.60, [], 1.8),
    # black bear: the adult twice size (1.8 m), the cub the real animal (0.9 m)
    # BY LENGTH (user 2026-09-28: "is the bear the right size? it looks a
    # little small"): the model is short for its height, so sized by its
    # shoulder it came out 2.7 m long where a doubled black bear is 3.3-3.6
    # (head and body 1.5-1.8 m). Now 3.3 m long, the shoulder ~2.3 m; the cub
    # is the real animal, 1.65 m.
    # ...UPGRADED (user 2026-10-04: "do the same for the bear", "make sure to use
    # \ to swap"): WildMesh 3D's realistic "Black Bear" (the 100 MODELS pack,
    # 136 actions) -- a true black bear, not the brown bear painted black. The
    # old pair re-bake to *_old, the backslash's model 2 (Bunnies::altLookDirOf).
    'bear':      ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 3.30), [], 2.0),
    'bear_cub':  ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 1.65), [], 1.0),
    # (bear_old / bear_cub_old, the brown bear painted black, were discarded
    #  2026-10-05: "bake in all of the newer animal models and discard the old ones")
    # dromedary, twice size: the band measured is the HUMP on a camel, so its
    # target is the hump's -- 2.2 m real, 4.3 m doubled (withers ~3.7)
    # ...BACK TO REAL SIZE (user 2026-09-28: "restore the camel to the correct
    # height"): the hump at 2.15 m, the withers ~1.85, ~3.1 m long.
    'camel':     ('camel', 'camel.spec.json', 2.15, [], 1.0),
    # AMERICAN ALLIGATOR (user 2026-09-28: "procedurally generate the alligator
    # too instead of the current one. same methods as everything else"): an
    # adult male, 3.7 m nose to tail -- a LENGTH, the one measure a reptile
    # lying on its belly has. "Alligator Animated" by Muhammad (CC-BY): its one
    # action is an in-place crawl that loops exactly every 20 frames from 20.
    # ...UPGRADED (user 2026-10-04: "swap out the alligator model for the new one,
    # make sure to use \ to swap"): WildMesh 3D's realistic "American Alligator"
    # (54 actions, its own texture -- no painted coat). Muhammad's re-bakes to
    # alligator_old, the backslash's model 2.
    'alligator': ('wildmesh100/WildMesh3D/Realistic Animals/AmericanAligator/SK_AmericanAligator.fbx', 'alligator_wm.spec.json', ('length', 3.70), [], 1.0),
    # (alligator_old, Muhammad's, discarded 2026-10-05 -- see bear_old)
    # MOOSE (user 2026-10-02: "replace our moose with wildmeshes moose and put
    # the toggle on the \ keybind", "make sure the moose comes with all the
    # animations"): WildMesh 3D's "Moose Animated" (bought: Animated Animals
    # 1.0), 58 actions in the FBX. A bull at the grown moose's size: 1.95 m at
    # the hump, at 1.5 -- 2.9 m. Its antlers are the Chifre_ mesh (left out of
    # the withers measure, as the buck's).
    'moose':     ('wildmesh/Moose 1.0/Moose Animated.fbx', 'moose.spec.json', 2.90, [], 1.5),
    # THE 100-MODEL PACK'S MOOSE, NOT SWAPPED IN (user 2026-11-18: "dont we have a better moose in wildmesh that we are not
    # using?" -> "dont swap the new moose in yet... put it in the asset editor first"): Realistic/Moose (SK_Moose, 99
    # actions, 105 bones -- the black bear's rig family), baked to life/moose_wm, which only asseteditor.bat shows; the
    # game's moose is still the row above. Same size as it (2.90 at 1.5); its Antler_Moose mesh is left out of the measure.
    'moose_wm':  ('wildmesh100/WildMesh3D/Realistic Animals/Moose/SK_Moose.fbx', 'moose_wm.spec.json', 2.90, [], 1.5),
    # A HIGH QUALITY CRAB (user 2026-11-18: "create me a new high quality crab"): WildMesh's Crab_Stylized (10 actions:
    # Walk, Strafe -- its sideways scuttle, the walk here -- Idle, Attack1-4, HitBack, Die, Defeated), 0.9 m across as drawn -- the beach crab's size (user 2026-11-18: "its way too big... revoxelize it to be smaller like the 27 crab") -- its skin drawn whole (spec surface)
    # (the generated beach crab is 0.9) so its legs and claws carry voxels; to life/crab_wm, the asset editor's only, until
    # it is put in the game's row.
    'crab_wm':   ('wildmesh100/WildMesh3D/Stylized Animals/Crab_Stylized/SK_Crab_Stylized.fbx', 'crab_wm.spec.json', ('length', 0.90), [], 1.0),
    # RED FOX (user 2026-10-02: "redo the redfox. find a high quality fox model
    # on sketchfab like you did the deer"). "Animated Red Fox - 3D Animal Model"
    # by AnimalMesh 3D (CC-BY, 65 actions); its fur cards (Object_98) are left
    # out in the spec. BY LENGTH, like the bear: at the grown fox's 0.6 m
    # shoulder the model came out 1.31 m nose to brush where the grown one is
    # ~1.85, and its legs fell under a voxel. 1.8 m is twice a real red fox
    # (Wikipedia: head and body 0.45-0.90 m, tail 0.30-0.50) -- the adults'
    # "2x", as the deer and the bear.
    # WildMesh's realistic fox (Fox_1) is the red fox now (user 2026-10-04: "can you use
    # wildmesh's realisitic fox"); the Sketchfab one baked before it is redfox_old
    'redfox':    ('wildmesh100/WildMesh3D/Realistic Animals/Fox_1/SK_Fox 1.fbx', 'redfox_wm.spec.json', ('length', 1.80), [], 2.0),
    # (redfox_old, the Sketchfab fox, discarded 2026-10-05 -- see bear_old)
    # THE JAGUAR AND THE BLACK PANTHER (user 2026-10-04: "go ahead and implement
    # the leopard", "replace the jaguar and panther"): WildMesh 3D's realistic
    # "Leopard" (purchased, the 100 MODELS pack; 29 actions) -- the one big
    # spotted cat in it. At the grown jaguar's size: 0.70 m at the shoulder,
    # drawn at 2 (Wikipedia: 0.57-0.81 m). The panther is the same bake laid
    # onto a near-black ramp, its rosettes left faintly in it as a black
    # jaguar's are.
    'jaguar':    ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 1.40, [], 2.0),
    'panther':   ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 1.40, [], 2.0),
    # THE TROPICS' WILD BOAR (user 2026-10-04: "upgrade the wild boar"): WildMesh
    # 3D's realistic "Wild Boar" (the 100 MODELS pack; 84 takes -- their names
    # lost on import, so the spec's actions are the take NUMBERS, see the spec).
    # At the grown boar's size: 0.80 m at the hump (Wikipedia 0.75-0.80), at 2.
    'wildboar':  ('wildmesh100/WildMesh3D/Realistic Animals/WildBoar/SK_WildBoar.fbx', 'wildboar_wm.spec.json', 1.60, [], 2.0),
    # THE PIG (user 2026-12-05: "can you create me a pink version of the wild boar and label it as pig"): the same
    # WildMesh boar, its rig and clips, repainted pink in code (paint_pig) -- to life/pig, the asset.bat life shelf's "pig"
    'pig':       ('wildmesh100/WildMesh3D/Realistic Animals/WildBoar/SK_WildBoar.fbx', 'wildboar_wm.spec.json', 1.60, [], 2.0),
    # THE TROPICS' GREEN IGUANA (user 2026-10-05: "replace the current iguana with
    # satishasc iguana. put it on the \", "make it green with a tan belly like the
    # croc"): satishasc's "Iguana" (Sketchfab, Free Standard), re-exported from its
    # .blend with every action (the FBX will not import in Blender 4.4) as
    # iguana/iguana_actions.glb. Its only real cycles are "Walk cycle.001" (32
    # frames) and "Fast Walk" (loops every 16); the grown iguana's other clips stand
    # in for the rest. At the grown one's size: 1.36 m drawn at 2.5x, 3.4 m long.
    # The tongue is inside the mouth. Painted with the alligator's coat.
    'iguana':    ('iguana/iguana_actions', 'iguana_ss.spec.json', ('length', 3.40), ['Tongue', 'Icosphere', 'Icosphere.001'], 2.5),
    # THE TROPICS' DOLPHIN (user 2026-10-05, "find me a free high quality dolphin
    # model" -> "its on the desktop"): nolanfa's "Dolphin - animated - marine
    # mammals series" (Sketchfab, CC-BY), a common dolphin with 12 actions. Only
    # its SWIM is baked, as a fish strip (LakeLife's dolphin_, species 21) -- at
    # the grown spinner's size, 3.3 m nose to flukes (1.7x life). Its "Plane" is
    # the splash sheet (Plane_0), and an Icosphere 2 m across is a helper.
    'dolphin':   ('dolphin/dolphin', 'dolphin.spec.json', ('length', 3.30), ['Plane_0', 'Icosphere'], 1.7),
    # THE TROPICS' SHARK (user 2026-10-05, "find me a high quality free shark" ->
    # "the shark file is on the desktop"): LasquetiSpice's "Animated Swimming
    # Great White Shark Loop" (Sketchfab, CC-BY), its 2 s "swimming" loop as a
    # fish strip (LakeLife's shark_, species 19), 3.6 m -- a little longer than
    # the dolphin, as a great white is.
    'shark':     ('shark/shark', 'shark.spec.json', ('length', 3.60), ['Icosphere'], 1.8),
    # THE TROPICS' SEA TURTLE (user 2026-10-05, "find me a high quality free sea
    # turtle" -> "look to the desktop for the turtle"): Eloi's "Sea Turtle"
    # (Sketchfab, CC-BY) -- an FBX, its one action's first 120 frames the swim
    # loop (the page says so), its 4K base colour from turtle/textures (the FBX
    # points at the artist's own disk). At the grown green turtle's 2.1 m.
    'turtle':    ('turtle/source/PBR_turtle.fbx', 'turtle.spec.json', ('length', 2.10), [], 1.6),
    # THE LAND TORTOISE (user 2026-12-08: "get me the land tortoise, bake it, then put it next to the current turtle in
    # asset.bat"): WildMesh's Tortoise_Stylized (100-model pack, 10 actions: Walk, Run, Idle, Idle_2, Yawn, Hide -- into the
    # shell, its alert -- Attack1-3, Onback). 0.9 m long, the desert tortoise at about twice its size, as the crab; to
    # life/tortoise, the asset editor's only.
    'tortoise':  ('wildmesh100/WildMesh3D/Stylized Animals/Tortoise_Stylized/SK_Tortoise_Stylized.fbx', 'tortoise_wm.spec.json', ('length', 0.90), [], 1.0),
    # THE TROPICS' RAY (user 2026-10-05: "check the stingray on the desktop and
    # use that one"): DigitalLife3D's "Model 84B - Manta Ray Swimming" (Sketchfab,
    # CC BY-NC -- NON-COMMERCIAL ONLY, see CREDITS.txt) in the stingray's place
    # (LakeLife's stingray_, species 22). Its one 577-frame swim repeats every 115
    # frames; 237-352 is the cleanest loop (measured). 1.8 m nose to tail, ~3 m
    # across the wings.
    'ray':       ('ray/source/manta-ray_animation_08.fbx', 'ray.spec.json', ('length', 2.60), [], 1.7),
    # THE BOUNDARY WATERS' WOLF (user 2026-10-04: "do the wolf"): WildMesh 3D's
    # realistic "Wolf_1" -- the grey timber wolf of the pack's two (the other is a
    # tan, coyote-coloured one); its fur cards' texture is not shipped. At the
    # grown wolf's size: 0.82 m at the withers, drawn at 2.
    'wolf':      ('wildmesh100/WildMesh3D/Realistic Animals/Wolf_1/SK_Wolf 1.fbx', 'wolf_wm.spec.json', 1.64, [], 2.0),
    # THE TROPICS' CHICKENS (user 2026-10-04: "add the chicken to the tropics.
    # using the wildmesh chicken. spawn 1-4 chickens together"): WildMesh 3D's
    # realistic "Chicken" (11 actions) -- Hawaii's feral moa. 1.0 m beak to
    # tail, twice life as the game's small animals are drawn.
    # THE BIRCH'S WHITE-TAILED BUCK (user 2026-10-04: "replace the birch deer with
    # wild mesh deer"): WildMesh 3D's realistic "Deer" (100 MODELS, 113 actions) --
    # a grey-brown buck with a white throat and belly, the whitetail's winter coat;
    # its second, smaller antler set left out. The grown one's size: 2.0 m at the
    # withers (drawn at 2, as the pine's mule deer). The DOE is the pine's own
    # WildMesh doe strip (deer_doe) -- the pack's Doe is that same mesh.
    'whitetail_buck': ('wildmesh100/WildMesh3D/Realistic Animals/Deer/SK_Deer.fbx', 'whitetail_wm.spec.json', 2.00, [], 2.0),
    # THE RACCOON (user 2026-10-04: "add the raccoon from wildmesh into the pine
    # and birch and oak forest"): WildMesh 3D's realistic "Racoon" (30 actions; no
    # plain walk -- its trot is the amble), 1.6 m nose to ringed tail, twice life
    # as the woods' small animals are drawn; its fur cards left out.
    'raccoon':   ('wildmesh100/WildMesh3D/Realistic Animals/Racoon/SK_Racoon.fbx', 'raccoon_wm.spec.json', ('length', 1.60), [], 2.0),
    # THE WILDMESH RABBIT (user 2026-12-08: "does wildmesh have a bunny?" -> "yes"): its own rig, clips and fur texture, at
    # the grown rabbit's length (0.9 m) -- to life/rabbit_wm, the asset.bat deck beside earth.bat's grown bunny to compare
    # (25% SMALLER -- user 2026-12-08: "can you revoxelize the bunny to be 25% smaller": 0.90 -> 0.675 m nose to tail)
    'rabbit_wm': ('wildmesh100/WildMesh3D/Realistic Animals/Rabbit/SK_Rabbit.fbx', 'rabbit_wm.spec.json', ('length', 0.675), [], 1.0),
    # ...IN THE GROWN RABBIT'S COATS (paint_rabbit -- user 2026-12-08), and its SNOW BUNNY: the same rig, winter white
    'snowrabbit_wm': ('wildmesh100/WildMesh3D/Realistic Animals/Rabbit/SK_Rabbit.fbx', 'rabbit_wm.spec.json', ('length', 0.90), [], 1.0),
    # THE COW (user 2026-10-04: "use wildmesh's cow model and put it in the tropics. put
    # them in groups of 2-4") -- Kualoa is a working cattle ranch
    'cow':       ('wildmesh100/WildMesh3D/Realistic Animals/Cow/SK_Cow.fbx', 'cow_wm.spec.json', 2.50, [], 2.0),
    # THE CALF (user 2026-11-18: "generate a calf next to the cow. high quality based off the mother"): the mother's own
    # model, spec and clean-up (cow_wm: the open throat's winding cut), at a calf's 1.4 m at the shoulder -- same frames npz,
    # so no bone_scale here (it would bake into the cow's cache too). To life/calf; asseteditor.bat's "cow and calf".
    # ...THE PACK'S OWN CALF (2026-11-18, same day): WildMesh Realistic/Calf (24 actions, the cow's clip names), a calf's
    # proportions rather than the cow's shrunk; same clean-up as the cow (calf_wm: solidify + the open throat's winding cut)
    'calf':      ('wildmesh100/WildMesh3D/Realistic Animals/Calf/SK_Calf.fbx', 'calf_wm.spec.json', 1.40, [], 2.0),
    # THE MOUNTAIN GOAT (user 2026-11-20: "add the mountain goat to the assets.bat... not earth.bat yet"): WildMesh
    # Realistic/MountainGoat (Oreamnos americanus, the North Cascades' own -- white, black horns and hooves; 119 bones),
    # 1 m at the shoulder drawn twice life as the woods' big game. To life/mountaingoat: asset.bat lists it, no row yet
    'mountaingoat': ('wildmesh100/WildMesh3D/Realistic Animals/MountainGoat/SK_MountainGoat.fbx', 'mountaingoat_wm.spec.json', 2.00, [], 2.0),
    # THE RAT FOR THE MOUSE (user 2026-11-22: "replace the current mouse with the wildmesh rat then take a png of it.... update
    # assets.bat as well"): WildMesh Realistic/Rat, withers 0.30 m -- big enough to read at 10 cm (the grown mouse was a
    # voxel-wide strip); the woods' mouse row (kMarchMouse) walks life/rat_wm
    'rat_wm': ('wildmesh100/WildMesh3D/Realistic Animals/Rat/SK_Rat.fbx', 'rat_wm.spec.json', 0.25, [], 1.0),   # (0.30 -> 0.42: "its very blocky", 2026-11-22)
    # THE CUBS AND THE BABY CAMEL (user 2026-11-18: "create jaguar cubs and black panther cubs" / "create a baby camel"): the
    # parents' own models, specs and coats at a cub's / a calf's size -- asseteditor.bat's families
    'jaguar_cub':  ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 0.70, [], 2.0),
    'panther_cub': ('wildmesh100/WildMesh3D/Realistic Animals/Leopard/SK_Leopard.fbx', 'leopard_wm.spec.json', 0.90, [], 2.0),   # (0.70 -> 0.90: "refine the black panthers cubs more", 2026-11-18 -- more voxels to the body, and its mother's eyes)
    'camel_calf':  ('camel', 'camel.spec.json', 1.15, [], 1.0),
    # THE POLAR BEAR (user 2026-11-18: "find me a high quality polar bear model and voxelize it ... and replace our current
    # model"): WildMesh Realistic/Bear (90 actions -- the stand-up onto its hind legs among them) in a polar bear's white
    # coat (paint_polar); to life/polarbear, which the wood's "polar bear" row (polarbear/walk) wears from now on instead of
    # the generator's. (Sketchfab's best, cedes' "Polar Bear", is CC BY-SA -- left out: share-alike in a sold game.)
    # ...THE GAME'S OWN BLACK BEAR, REPAINTED (user 2026-11-18, the same day: "the texturing on the polar bear seems off.. what
    # if you just used the existing bear and repaint it white"): WildMesh BlackBear with its spec -- the generated stand-up
    # (Gen_StandUp) and all -- at a polar bear's 3.8 m, in paint_polar's white. (The brown Bear's fur cards came out mottled;
    # its spec stays as polarbear_wm.spec.json, unused.)
    'polarbear': ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 3.80), [], 2.0),
    # THE MALLARDS (user 2026-12-03: "find high quality mallard ducks and replace our ingame ones" -> "Repaint the WildMesh
    # duck as a mallard drake and hen, and bake it through our animal pipeline"): WildMesh's Realistic "Duck" (a scaup-like
    # grey duck on a goose rig -- SwimMove, SwimSteady_1..7 on the water) repainted in code (paint_mallard): the drake's
    # green head, white collar, chestnut breast, grey flanks, black rump and white tail; the hen's mottled browns; both
    # with the blue speculum and orange feet. ~2x a real mallard (58 cm), as the chicken is. To life/mallard_drake and
    # life/mallard_hen: idle, swim, dabble (tipped up), preen (the wing stretch), look -- the lake's clips (ai/lake.cpp)
    'mallard_drake': ('wildmesh100/WildMesh3D/Realistic Animals/Duck/SK_Duck.fbx', 'mallard_wm.spec.json', ('length', 1.20), [], 1.0),
    'mallard_hen':   ('wildmesh100/WildMesh3D/Realistic Animals/Duck/SK_Duck.fbx', 'mallard_wm.spec.json', ('length', 1.10), [], 1.0),
    # ...AND THEIR DUCKLINGS (user 2026-12-03: "I want you to create ducklings for the adult ducks on asset.bat"): the same duck,
    # ~2x a real two-week duckling (~22 cm) as the adults are 2x theirs, in the down's colours (paint_mallard, duckling=True):
    # the dark olive-brown crown, back and tail, the yellow face, throat and belly, the dark stripe through the eye, a grey bill
    'mallard_duckling': ('wildmesh100/WildMesh3D/Realistic Animals/Duck/SK_Duck.fbx', 'mallard_wm.spec.json', ('length', 0.65), [], 1.0),
    # POLAR BEAR CUBS (user 2026-11-18: "also create polar bear cubs"): the same bear at a cub's 1.65 m, as bear_cub is
    'polarbear_cub': ('wildmesh100/WildMesh3D/Realistic Animals/BlackBear/SK_BlackBear.fbx', 'blackbear_wm.spec.json', ('length', 1.65), [], 1.0),
    # A HIGH QUALITY BASS AND OWL (user 2026-11-18): Sketchfab CC-BY scans, unrigged -- tools/fish_swim.py makes the bass's
    # swim, the owl stands (fish_swim --still). Credits: source/animals/<dir>/SOURCE.txt and game/assets/life/CREDITS.txt
    # A CHANNEL CATFISH (user 2026-11-18: "find me a high quality catfish and voxelize it and replace our current catfish"):
    # faerbogdan99's scan (CC BY, the bass's author), unrigged -- glb_static + fish_swim --amp 0.16; 1.0 m, as the bass
    'catfish_hq': ('fish_catfish/catfish', 'fish_catfish.spec.json', ('length', 1.50), [], 1.0),   # (1.0 -> 1.5 m, user 2026-12-02: "refine the catfish more, its too blocky" -- a big flathead's length, ~3x the voxels; then tools/fish_refine.py catfish_hq)
    'bass_hq':   ('fish_bass/bass', 'fish_bass.spec.json', ('length', 1.00), [], 1.0),   # (0.6 -> 1.0 m: "make the bass a little bigger for more detail", 2026-11-18; swim --amp 0.16)   # (REAL SIZE -- user 2026-11-18: "the bass is too big... it should match real size": a big adult largemouth; 3.6 m was 1240 vox, this ~25)   # (1.6 -> 2.4 m: "refine the bass model more", 190 -> ~480 voxels)
    'owl_hq':    ('owl_horton/owl', 'owl_hq.spec.json', ('length', 0.65), [], 1.0),   # (~0.7 m tall: 1.10 stood ~1.9 m -- "it should be much smaller")
    # A HIGH QUALITY TURKEY (user 2026-11-18): Sketchfab "Turkey (Rigged)" by Dreaming In Alternation 27 (CC-BY), a tom, two
    # walks (feathers down; tail fanned -- the strut, its idle and alert); its fence, ground and sky sphere left out.
    'turkey':    ('turkey/turkey', 'turkey.spec.json', ('length', 1.60), [], 2.0),
    # A HIGH QUALITY FLAMINGO (user 2026-11-18: "find me a high quality flamingo and voxelize it and replace our current
    # flamingo in the asset editor"): Sketchfab "Flamingosf" by kenchoo (CC-BY), rigged, one 386-frame animation sampled
    # in three stretches; a real flamingo's height (~1.3 m long). To life/flamingo_hq
    # A BETTER FLAMINGO (user 2026-11-18: "find me a new flamingo a better one"): s8819296's "Greater Flamingo" (CC BY),
    # a detailed rigged model with no clips -- glb_static (decimate 0.02 of ~2M faces) + owl_head.py --lo 0.70 --hi 0.80
    # --deg 45 (the head looks round); ~1.6 m tall. To life/flamingo_greater
    'flamingo_greater': ('flamingo_greater/flamingo', 'flamingo_greater.spec.json', ('length', 1.70), [], 1.0),   # (0.55 stood 0.65 m: its wings and neck make it as long as it is tall)
    # ...THE ONE KEPT: faerbogdan99's "Lesser flamingo" (CC BY, the bass's and catfish's author) -- upright, its neck up (the
    # greater's resting pose tucked the neck into a pink ball at 10 cm); glb_static + owl_head.py --lo 0.80 --hi 0.88
    # --deg 45; ~1.85 m tall. To life/flamingo_lesser
    'flamingo_lesser': ('flamingo_lesser/flamingo', 'flamingo_lesser.spec.json', ('length', 1.10), [], 1.0),
    # A PELICAN AND A WALRUS (user 2026-11-18: "find a high quality pelican and replace our current pelican" / "find me a new
    # walrus of high quality as well and bake it and replace it"): s8819296's Great White Pelican (CC BY, a gliding pose --
    # tools/bird_flap.py beats its wings) and MUVHN's walrus sculpture (CC BY, its ice base cut off -- owl_head.py turns its
    # head). To life/pelican_hq, life/walrus_hq
    'pelican_hq': ('pelican_wasis/pelican', 'pelican_hq.spec.json', ('length', 1.80), [], 1.0),   # (2026-11-19 "find me a new high quality pelican": wasis007's STANDING one, tools/pelican_walk.py's waddle -- was ('pelican_white/pelican', ..., ('length', 2.00)), s8819296's glider)   # (1.6 -> 2.0: "retry the pelican. it currently looks terrible", 2026-11-18 -- more voxels, and paint_pelican)
    'walrus_hq': ('walrus_rt/walrus', 'walrus_hq.spec.json', ('length', 3.00), [], 1.0),   # (2026-11-18 "the walrus looks terrible. try again": rt699448's walrus, CC BY -- the MUVHN sculpture, walrus_muvhn, dropped)
    'flamingo_hq': ('flamingo_kenchoo/flamingo', 'flamingo_hq.spec.json', ('length', 1.30), [], 1.0),
    # A SEAGULL (user 2026-11-18: "find me a high quality seagull and bake it. replace our current one with the new one"):
    # alex.andain.777's gull (CC BY), idle / walk / eat / look / take-off; a herring gull's ~0.6 m. To life/seagull_hq
    'seagull_hq': ('gull_andain/seagull', 'seagull_hq.spec.json', ('length', 0.85), [], 1.0),   # (0.62, a real gull, was 5 voxels tall and lost its beak: the old seagull's size)
    # (...AGAIN, 2026-11-18 ~11:40: "the cod and salmon look terrible... try again" -- now ffish.asia's CC0 PHOTO SCANS of real
    #  fish: "Pacific Cod, Gadus macrocephalus" and "Biwa Masu Salmon"; the earlier Amy Scott-Murray cod and kubAZ pink salmon
    #  kept beside them as *_unused.glb, their credits in SOURCE_previous.txt. 2.6 m: a slender fish at 2 m was 4 voxels tall)
    # HIGH QUALITY COD AND SALMON (user 2026-11-18: "find me a high quality cod and salmon fish and voxelize it. replace the
    # current models on the asset editor"): Sketchfab CC-BY scans -- "Cod" by Amy Scott-Murray, "salmon Fish" by Mostafa
    # (patroo); credits in source/animals/fish_*/SOURCE.txt -- unrigged, so tools/fish_swim.py made their swim and idle
    # (glb_static.py -> *_static.npz -> *_frames.npz). 2.0 m long (1.2 m was 3 voxels tall); spec surface keeps the fins; the salmon scene's board and garnish left out at export. To life/cod_hq, salmon_hq.
    # THE TROUT AS THE COD AND THE SALMON (user 2026-11-18, the third time: "find me new cod and salmon models. these look
    # terrible"): WildMesh Realistic/Trout (Swim, Swim_Fast) -- the pack's own quality and a real swim -- in each fish's
    # coat (paint_fish by name); cod_wm / salmon_wm
    'cod_wm':    ('wildmesh100/WildMesh3D/Realistic Animals/Trout/SK_Trout.fbx', 'trout_wm.spec.json', ('length', 0.80), [], 1.0),   # (real size, 2026-11-18: "way too big")
    'salmon_wm': ('wildmesh100/WildMesh3D/Realistic Animals/Trout/SK_Trout.fbx', 'trout_wm.spec.json', ('length', 0.80), [], 1.0),   # (real size)
    'trout_wm':  ('wildmesh100/WildMesh3D/Realistic Animals/Trout/SK_Trout.fbx', 'trout_wm.spec.json', ('length', 2.40), [], 1.0),
    # THE BLUEGILL (user 2026-12-09: "voxelize the bluegill and replace our vox file in asset.bat"): WildMesh Realistic/
    # BlueGill (Swim, Swim_Fast), its own texture, the cod's 0.8 m -- into life/blue_gill/{swim,run,idle} (the old 12-frame
    # hand strip 00-11.vox backed up to source/backup-bluegill-2026-12-09)
    'blue_gill': ('wildmesh100/WildMesh3D/Realistic Animals/BlueGill/SK_BlueGill.fbx', 'bluegill_wm.spec.json', ('length', 0.80), [], 1.0),
    # A BEAVER WITH A REAL TAIL (user 2026-11-18: "find me a different beaver model. the tail needs to be much larger. find a high
    # quality beaver model"): WildMesh Realistic/Beaver (20 actions), its tail grown 1.8x at Tail_1 (spec bone_scale -- the
    # whole paddle, every frame); to life/beaver_wm, the asset editor's, the wood's generated beaver row untouched
    'beaver_wm': ('wildmesh100/WildMesh3D/Realistic Animals/Beaver/SK_Beaver.fbx', 'beaver_wm.spec.json', ('length', 2.20), [], 2.0),
    # (a trout-as-bass, bass_wm, was tried 2026-11-18 for "refine the bass model more" -- too slim, a pike; the scan at 2.4 m
    #  (bass_hq, below) kept instead; paint_fish still knows the coat)
    'cod_hq':    ('fish_cod/cod', 'fish_cod.spec.json', ('length', 2.60), [], 1.0),
    'salmon_hq': ('fish_salmon/salmon', 'fish_salmon.spec.json', ('length', 2.60), [], 1.0),
    # THE HORSE (user 2026-10-19: "go ahead and voxelize me the horse. make sure to give me a /tp horse command"):
    # WildMesh 3D's realistic "Horse" (54 actions: walk, trot, canter, gallop, idles and fidgets), its two saddles
    # left out -- the Virginia Range's wild horses, over the hill from Tahoe. 2.8 m at the withers, between the elk
    # (2.6) and the moose (2.9), as the big game is drawn. No grazing clip in the pack: graze is its head-down fidget.
    'horse':     ('wildmesh100/WildMesh3D/Realistic Animals/Horse/SK_Horse.fbx', 'horse_wm.spec.json', 2.80, [], 2.0),
    'chicken':   ('wildmesh100/WildMesh3D/Realistic Animals/Chicken/SK_Chicken.fbx', 'chicken_wm.spec.json', ('length', 1.00), [], 2.0),
    # ...AND ONE ROOSTER TO EACH FLOCK (user 2026-10-04: "add the rooster from
    # wildmesh as well. always put one rooster with the chickens. not more then
    # 1"): WildMesh 3D's realistic "Rooster", in his own colours, a shade bigger.
    'rooster':   ('wildmesh100/WildMesh3D/Realistic Animals/Rooster/SK_Rooster.fbx', 'rooster_wm.spec.json', ('length', 1.10), [], 2.0),
}


# animals whose head is NOT the higher end of the body -- see the orientation
FLIP = {'gator_b'}   # by SOURCE: Muhammad's gator (the WildMesh one's head is the higher end)
FLIP.add('shark/shark')   # the great white's tail fin stands higher than its snout (2026-10-05)
# ...AND BY NAME: the cod and the salmon, the WildMesh trout in their coats -- its tail stands higher than its head, so the
# higher end put the head at the back and they swam tail first (user 2026-11-18: "the cod and salmon are going the wrong way")
FLIP_NAMES = {'cod_wm', 'salmon_wm', 'blue_gill'}   # (+ the bluegill, 2026-12-09: its eyes baked 8.6 of 13 back)


def export_frames(src, spec):
    npz = '%s/%s_frames.npz' % (SRC, src)
    sp = '%s/%s' % (SRC, spec)
    if not os.path.exists(npz) or os.path.getmtime(npz) < os.path.getmtime(sp):
        subprocess.run([BLENDER, '-b', '--factory-startup', '-P', 'C:/voxelbit/tools/glb_frames.py', '--',
                        '%s/%s' % (SRC, src if src.lower().endswith('.fbx') else src + '.glb'), npz, sp],
                       check=True, capture_output=True)
    return np.load(npz, allow_pickle=False)


# -- coverage voxelisation (as bake_player.py) --------------------------------
def parity_inside(T, P, axis):
    a1, a2 = [k for k in range(3) if k != axis]
    inside = np.zeros(len(P), bool)
    keys = np.round(P[:, [a1, a2]], 5)
    uniq, inv = np.unique(keys, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    t0, t1, t2 = T[:, 0], T[:, 1], T[:, 2]
    lo = np.minimum(np.minimum(t0, t1), t2)
    hi = np.maximum(np.maximum(t0, t1), t2)
    order = np.argsort(inv)
    starts = np.searchsorted(inv[order], np.arange(len(uniq)))
    ends = np.append(starts[1:], len(order))
    for ci, (u, v) in enumerate(uniq):
        m = (lo[:, a1] <= u) & (hi[:, a1] >= u) & (lo[:, a2] <= v) & (hi[:, a2] >= v)
        if not m.any():
            continue
        A, B, C = t0[m], t1[m], t2[m]
        v0 = B[:, [a1, a2]] - A[:, [a1, a2]]
        v1 = C[:, [a1, a2]] - A[:, [a1, a2]]
        v2 = np.array([u, v]) - A[:, [a1, a2]]
        den = v0[:, 0] * v1[:, 1] - v1[:, 0] * v0[:, 1]
        ok = np.abs(den) > 1e-12
        den = np.where(ok, den, 1.0)
        bb = (v2[:, 0] * v1[:, 1] - v1[:, 0] * v2[:, 1]) / den
        cc = (v0[:, 0] * v2[:, 1] - v2[:, 0] * v0[:, 1]) / den
        aa = 1 - bb - cc
        hit = ok & (aa >= 0) & (bb >= 0) & (cc >= 0)
        if not hit.any():
            continue
        zc = (aa * A[:, axis] + bb * B[:, axis] + cc * C[:, axis])[hit]
        pts = order[starts[ci]:ends[ci]]
        cnt = (zc[None, :] > P[pts, axis][:, None]).sum(1)
        inside[pts] = (cnt % 2) == 1
    return inside


def coverage(Vp, F, dims):
    SX, SY, SZ = dims
    T = Vp[F]
    g = (np.arange(SUB) + 0.5) / SUB
    xs = (np.arange(SX)[:, None] + g[None, :]).reshape(-1) * V
    ys = (np.arange(SY)[:, None] + g[None, :]).reshape(-1) * V
    zs = (np.arange(SZ)[:, None] + g[None, :]).reshape(-1) * V
    P = np.stack(np.meshgrid(xs, ys, zs, indexing='ij'), -1).reshape(-1, 3)
    bmin, bmax = Vp.min(0) - 1e-3, Vp.max(0) + 1e-3
    near = np.all((P >= bmin) & (P <= bmax), 1)
    ins = np.zeros(len(P), bool)
    Q = P[near]
    votes = sum(parity_inside(T, Q, ax).astype(int) for ax in range(3))
    ins[near] = votes >= 2
    return ins.reshape(SX, SUB, SY, SUB, SZ, SUB).sum((1, 3, 5)) / float(SUB ** 3)


def winding_number(Vp, F, Q, chunk=2048):
    """the generalised winding number of the mesh about each point of Q (Van Oosterom-Strackee solid angles / 4 pi);
    ~1 inside, ~0 outside, and it degrades gracefully where the mesh is open -- the parity vote does not"""
    T = Vp[F]
    out = np.zeros(len(Q))
    for i in range(0, len(Q), chunk):
        q = Q[i:i + chunk]
        a = T[None, :, 0, :] - q[:, None, :]
        b = T[None, :, 1, :] - q[:, None, :]
        c = T[None, :, 2, :] - q[:, None, :]
        la, lb, lc = np.linalg.norm(a, axis=2), np.linalg.norm(b, axis=2), np.linalg.norm(c, axis=2)
        num = np.einsum('ijk,ijk->ij', a, np.cross(b, c))
        den = la * lb * lc + np.einsum('ijk,ijk->ij', a, b) * lc + np.einsum('ijk,ijk->ij', b, c) * la +             np.einsum('ijk,ijk->ij', c, a) * lb
        out[i:i + chunk] = np.abs((2.0 * np.arctan2(num, den)).sum(1) / (4.0 * np.pi))
    return out


def surface_mask(Vp, F, dims):
    """every voxel the mesh's surface passes through -- each triangle sampled on
    a barycentric grid finer than half a voxel"""
    m = np.zeros(dims, bool)
    T = Vp[F]
    L = np.max(np.linalg.norm(T - np.roll(T, 1, axis=1), axis=2), axis=1)
    ks = np.clip(np.ceil(L / (0.4 * V)).astype(int), 1, 60)
    for k in np.unique(ks):
        tri = T[ks == k]
        i, j = np.meshgrid(np.arange(k + 1), np.arange(k + 1), indexing='ij')
        ok = (i + j) <= k
        a, b = (i[ok] / k)[None, :, None], (j[ok] / k)[None, :, None]
        pts = tri[:, 0:1] * (1 - a - b) + tri[:, 1:2] * a + tri[:, 2:3] * b
        q = np.floor(pts.reshape(-1, 3) / V).astype(int)
        q = q[np.all((q >= 0) & (q < np.array(dims)), 1)]
        m[q[:, 0], q[:, 1], q[:, 2]] = True
    return m


def solidify(m):
    """spec "solidify" (user 2026-10-04: "clean up the cow. the tail is messed up
    along with the underside of the cows head"): a frame's voxel mask made one
    solid animal. A thin fold of mesh -- the cow's dewlap and throat -- fills a
    few voxels a little and came out a holey lattice with loose dots; the tail's
    upper half is thinner than the keep bar, so its switch floated free behind
    the rump. 1) a CLOSING with the 6-neighbour cross fills the pinholes and
    one-voxel gaps without fattening the body; 2) every loose piece of 4+
    voxels is BRIDGED to the body by a voxel line between their nearest points
    -- the tail hangs from the rump again; 3) specks of 3 or fewer go."""
    from scipy.ndimage import binary_closing, binary_fill_holes, generate_binary_structure
    from scipy.ndimage import label as ndlabel
    cross = generate_binary_structure(3, 1)
    p = np.pad(m, 2)
    p = binary_closing(p, structure=cross)[2:-2, 2:-2, 2:-2] | m
    p = binary_fill_holes(p)
    lab, n = ndlabel(p, structure=np.ones((3, 3, 3)))
    if n <= 1:
        return p
    sz = np.bincount(lab.ravel())
    sz[0] = 0
    main = int(sz.argmax())
    body = np.argwhere(lab == main)
    tree = cKDTree(body)
    for k in range(1, n + 1):
        if k == main:
            continue
        pts = np.argwhere(lab == k)
        if len(pts) <= 3:
            p[tuple(pts.T)] = False
            continue
        d, j = tree.query(pts)
        a, b = pts[int(np.argmin(d))], body[j[int(np.argmin(d))]]
        steps = int(np.abs(b - a).max())
        for t in range(1, steps):
            q = np.rint(a + (b - a) * (t / steps)).astype(int)
            p[q[0], q[1], q[2]] = True
    return p


def write_vox(path, dims, vox, pal):
    def chunk(cid, content, children=b''):
        return cid + struct.pack('<II', len(content), len(children)) + content + children
    size = chunk(b'SIZE', struct.pack('<III', *dims))
    body = b''.join(struct.pack('<BBBB', x, y, z, c) for (x, y, z), c in sorted(vox.items()))
    xyzi = chunk(b'XYZI', struct.pack('<I', len(vox)) + body)
    rgba = b''
    for i in range(256):
        c = pal[i] if i < len(pal) else (0, 0, 0)
        rgba += struct.pack('<BBBB', int(c[0]), int(c[1]), int(c[2]), 255)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'wb').write(b'VOX ' + struct.pack('<I', 150) + chunk(b'MAIN', b'', size + xyzi + chunk(b'RGBA', rgba)))


def kmeans(X, k, it=20, seed=1):
    rng = np.random.default_rng(seed)
    C = X[rng.choice(len(X), size=min(k, len(X)), replace=False)].astype(np.float64)
    for _ in range(it):
        d = ((X[:, None, :] - C[None, :, :]) ** 2).sum(-1)
        a = d.argmin(1)
        for j in range(len(C)):
            if (a == j).any():
                C[j] = X[a == j].mean(0)
    return C


def paint_alligator(vox):
    """AN AMERICAN ALLIGATOR'S COLOURS, from the shape. The model (Muhammad's
    "Alligator Animated") carries no texture at all -- it is flat grey -- so the
    coat is generated: near-black olive along the back, a lighter olive down
    the flanks, cream along the belly and the underside of the jaw (the lowest
    voxel of every column), faint bands across the tail, and a scaly dither
    over all of it."""
    cols = {}
    for (x, y, z) in vox:
        lo, hi = cols.get((x, y), (z, z))
        cols[(x, y)] = (min(lo, z), max(hi, z))
    ys = [k[1] for k in vox]
    y0, y1 = min(ys), max(ys)
    back = [np.array(c, float) for c in ((30, 34, 26), (38, 42, 31), (46, 49, 36))]
    flank = [np.array(c, float) for c in ((62, 62, 44), (72, 70, 50))]
    belly = [np.array(c, float) for c in ((198, 188, 150), (182, 172, 134))]
    band = np.array((58, 60, 44), float)
    for (x, y, z) in list(vox):
        lo, hi = cols[(x, y)]
        h = (x * 73856093 ^ y * 19349663 ^ z * 83492791) & 0xFF
        if z == lo and hi > lo:
            c = belly[h & 1]
        elif z == lo:
            c = flank[h & 1]
        elif z < hi:
            c = flank[(h >> 1) & 1]
        else:
            c = back[h % 3]
            # the tail: the back half, a lighter band every three voxels
            if y > y0 + (y1 - y0) * 0.55 and (y // 3) % 2 == 0:
                c = band
        vox[(x, y, z)] = c


def paint_spots(Pm, F, Frgb, wh):
    """White spots, a fawn's: two rows either side of the spine from the
    shoulders to the rump and a scatter lower on the flanks -- on the upper body
    only (not the head, the legs, the belly or the tail). `Pm` the rest pose in
    the game's metres (facing -y, feet at z 0), `wh` the withers height."""
    cen = Pm[F].mean(1)
    y0, y1 = cen[:, 1].min(), cen[:, 1].max()
    L = y1 - y0
    xm = np.median(cen[:, 0])
    spots = []
    rng = np.random.default_rng(0xD0E)
    # the rows: along the back, a spot every ~0.16 m, either side of the spine
    for t in np.arange(0.30, 0.74, 0.085):
        for side in (-1, 1):
            for off, zf in ((0.07, 0.97), (0.15, 0.88)):
                j = rng.uniform(-0.02, 0.02, 3)
                spots.append(np.array([xm + side * off, y0 + t * L, wh * zf]) + j)
    # the scatter, lower on the flanks
    for _ in range(14):
        t = rng.uniform(0.32, 0.72)
        side = rng.choice([-1, 1])
        spots.append(np.array([xm + side * rng.uniform(0.17, 0.24), y0 + t * L, wh * rng.uniform(0.66, 0.80)]))
    S = np.array(spots)
    upper = (cen[:, 2] > 0.60 * wh) & (cen[:, 1] > y0 + 0.26 * L) & (cen[:, 1] < y0 + 0.78 * L)
    tree = cKDTree(S)
    dist, _ = tree.query(cen)
    hit = upper & (dist < 0.075)
    Frgb[hit] = (246, 243, 236)
    print('           white spots: %d spots, %d triangles' % (len(S), int(hit.sum())))


def _chash(ix, iy, iz, salt):
    """0..1 per integer cell, a cheap integer hash (numpy, vectorised)."""
    h = (ix.astype(np.int64) * 73856093) ^ (iy.astype(np.int64) * 19349663) ^ (iz.astype(np.int64) * 83492791) ^ salt
    h = (h ^ (h >> 13)) * 1274126177
    h = h ^ (h >> 16)
    return (h & 0xFFFF).astype(np.float64) / 65535.0


def cat_mark(L, cell, rosette, salt):
    """mammalgen.h catMark, vectorised: a 3-D cellular field fixed to the body,
    0 coat, 1 ring, 2 inside, 3 spot. `L` in the animal's own metres."""
    q = L / cell
    i0 = np.floor(q).astype(np.int64)
    best = np.full(len(L), 1e9)
    fh = np.zeros(len(L))
    off = np.zeros_like(L)
    for dz in (-1, 0, 1):
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                c = i0 + np.array([dx, dy, dz])
                fp = c + 0.15 + 0.7 * np.stack([_chash(c[:, 0], c[:, 1], c[:, 2], salt),
                                                _chash(c[:, 0], c[:, 1], c[:, 2], salt ^ 0x9E37),
                                                _chash(c[:, 0], c[:, 1], c[:, 2], salt ^ 0x7F4A)], 1)
                r = q - fp
                dd = np.linalg.norm(r, axis=1)
                w = dd < best
                best[w], off[w] = dd[w], r[w]
                fh[w] = _chash(c[w, 0], c[w, 1], c[w, 2], salt ^ 0x51ED)
    if not rosette:
        return np.where(best < 0.26 + 0.12 * fh, 3, 0)
    inner = 0.19 + 0.05 * fh
    out = np.zeros(len(L), np.int64)
    ring = (best >= inner) & (best < inner + 0.18)
    ang = np.arctan2(off[:, 2] + 0.5 * off[:, 0], off[:, 1])
    out[ring] = np.where(np.sin(3.0 * ang[ring] + 6.2831853 * fh[ring]) > 0.70, 2, 1)
    out[best < inner] = 2
    out[(best < 0.11) & (fh < 0.6)] = 3
    return out


# the grown cats' colours (mammalgen.h): coat x3, rosette black, rosette middle,
# pale belly x2, white
CAT_COLOURS = {
    'jaguar': dict(coat=[(206, 154, 74), (192, 140, 64), (216, 166, 86)], spot=(30, 24, 20), inside=(160, 108, 50),
                   pale=[(236, 224, 198), (224, 210, 182)], white=(242, 236, 222)),
    'panther': dict(coat=[(36, 32, 31), (28, 25, 25), (44, 39, 37)], spot=(12, 11, 11), inside=(48, 38, 33),
                    pale=[(42, 38, 36), (36, 33, 31)], white=(50, 45, 43)),
}


def _hex(h):
    return tuple(int(h[i:i + 2], 16) for i in (1, 3, 5))


# THE ALLIGATOR'S COLOURS (user 2026-10-04: "recolor the alligator to be a more
# green color #aec1ac -- use that hex code to create a nice color pallete", "make
# the belly of the alligator a tan peach color. #c5b898"). Each ramp runs from
# deep shade to highlight on the given colour's own hue.
GATOR_BACK = [_hex(h) for h in ('#28322a', '#3c4a3b', '#55654f', '#6f8169', '#8ea38b', '#aec1ac', '#c4d3c2')]
GATOR_BELLY = [_hex(h) for h in ('#8f8466', '#a99c7c', '#c5b898', '#d6cbb0')]
# THE IGUANA'S BACK, a lighter, livelier green than the gator's (user 2026-10-05:
# "make the iguana a lighter green on top"); the belly stays the gator's tan.
IGUANA_BACK = [_hex(h) for h in ('#41592f', '#55733b', '#6b8e47', '#82a656', '#9bbd68', '#b3d27f', '#c8e099')]
# ...AND ITS BELLY A WARM TAN (user 2026-10-05: "now make the belly a tan") -- the
# gator's is a grey sand, which read as no colour at all under the green
IGUANA_BELLY = [_hex(h) for h in ('#9a7a4c', '#b39160', '#c8a874', '#d9bd8a', '#e6cfa2')]


# THE CHICKEN'S COLOURS (user 2026-10-04: "make them white. with red on their
# head as you would expect with orange/yellow beak and feet/legs")
HEN_WHITE = [_hex(h) for h in ('#cfccc4', '#e2dfd8', '#efede8', '#f8f7f3', '#fdfdfb')]
HEN_RED = [_hex(h) for h in ('#a8161a', '#c8202a', '#de3a34')]
HEN_YELLOW = [_hex(h) for h in ('#d98a28', '#eba43a', '#f4bd4e')]


# THE MALLARDS' COLOURS (paint_mallard), each deep shade to highlight
MAL_GREEN = [_hex(h) for h in ('#0c3519', '#124a25', '#196232', '#237a40', '#2f8f4e')]
MAL_COLLAR = [_hex(h) for h in ('#e4e4de', '#f4f4ee')]
MAL_CHEST = [_hex(h) for h in ('#47231a', '#5a2d1f', '#6d3826', '#7f4530')]
MAL_FLANK = [_hex(h) for h in ('#9e9e98', '#b4b4ad', '#c6c6bf', '#d6d6d0')]
MAL_BACK = [_hex(h) for h in ('#564b40', '#685c4f', '#7b6e5e', '#8e806d')]
MAL_WING = [_hex(h) for h in ('#5e5853', '#716a64', '#847d76', '#978f88')]
MAL_SPECULUM = [_hex(h) for h in ('#262c86', '#3542ab', '#4558c6')]
MAL_RUMP = [_hex(h) for h in ('#101012', '#19191c', '#232327')]
MAL_TAILW = [_hex(h) for h in ('#d4d4ce', '#e8e8e2')]
MAL_DBILL = [_hex(h) for h in ('#b09c34', '#c8b542', '#dccb54')]
MAL_FEET = [_hex(h) for h in ('#c9601a', '#df7424', '#ec8a32')]
MAL_HBODY = [_hex(h) for h in ('#3b2818', '#563b24', '#755232', '#936b44', '#b08658', '#c69e6e')]
MAL_HHEAD = [_hex(h) for h in ('#6a4f34', '#876848', '#a3835c', '#bb9b70')]
MAL_HCROWN = [_hex(h) for h in ('#33251a', '#463424')]
MAL_HBILL = [_hex(h) for h in ('#bd6424', '#d27a2c', '#e08e3c')]
MAL_HSADDLE = [_hex(h) for h in ('#3e3024', '#4c3c2c')]
MAL_HTAIL = [_hex(h) for h in ('#a2845f', '#bea17a', '#d4bf9c')]
# (the duckling's down)
MAL_KDOWN = [_hex(h) for h in ('#2f2718', '#3f3420', '#51432a', '#625235')]
MAL_KYELLOW = [_hex(h) for h in ('#b89a2c', '#cfb03c', '#e0c452', '#eed66c')]
MAL_KBILL = [_hex(h) for h in ('#36322c', '#47423a')]
MAL_KFEET = [_hex(h) for h in ('#5e5a3c', '#746e4a')]


def paint_mallard(Pm, F, Frgb, d, drake=True, duckling=False):
    """WildMesh's grey duck as a MALLARD, on the rest-pose TRIANGLES (they ride every clip): the parts found by where
    they sit in the placed rest pose (facing -y, z up) -- the bone marks are too thinly weighted to carve with, all but
    the head's and the legs' -- the bill the front 14% of the length, the head above 77% of the height in the front third,
    the neck under it (the drake's white collar its lowest band), the breast the rest of the front third, the wings the
    wing bones' triangles (the speculum a patch on their outer, lower, middle-back part), the rump and tail the back 23%
    (white at the very tip on the drake), the flanks and back the rest; the feet the leg bones' under the belly. Each part
    keeps the texture's own light and dark by rank (_ramp)."""
    def has(key, n=1):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        return np.isin(F, d['mark_' + key]).sum(1) >= n
    C = Pm[F].mean(1)
    lo, hi = C.min(0), C.max(0)
    yn = (C[:, 1] - lo[1]) / max(1e-6, hi[1] - lo[1])   # 0 the bill's tip .. 1 the tail's
    zn = (C[:, 2] - lo[2]) / max(1e-6, hi[2] - lo[2])   # 0 the feet .. 1 the crown
    xn = np.abs(C[:, 0] - C[:, 0].mean()) / max(1e-6, 0.5 * (hi[0] - lo[0]))
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    legs = has('legs') & (zn < 0.22)
    front = yn < 0.33
    bill = front & (yn < 0.14) & (zn > 0.60) & ~legs
    head = front & (zn >= 0.77) & ~bill
    neck = front & (zn >= 0.63) & (zn < 0.77) & ~bill
    collar = neck & (zn < 0.69)
    chest = front & (zn < 0.63) & ~legs
    wing = (has('arms', 2) | has('wingf', 2)) & (zn > 0.30) & ~front & ~legs
    spec = wing & (yn > 0.54) & (yn < 0.70) & (zn < 0.50) & (xn > 0.55)
    tail = (yn > 0.77) & ~legs & ~wing
    tip = tail & (yn > 0.92)
    rest = ~(legs | bill | head | neck | chest | wing | tail)
    back = rest & (zn > 0.60)
    flank = rest & ~back
    if duckling:   # (the down: no speculum, no collar -- dark above, yellow below and on the face, a dark eye stripe)
        crown = head & (zn > 0.90)
        stripe = head & (zn > 0.82) & (zn <= 0.90) & (yn > 0.08)
        _ramp(Frgb, legs, MAL_KFEET, lum)
        _ramp(Frgb, bill, MAL_KBILL, lum)
        _ramp(Frgb, (head & ~crown & ~stripe) | neck | chest | flank, MAL_KYELLOW, lum)
        _ramp(Frgb, crown | stripe | back | wing | tail, MAL_KDOWN, lum)
        print('           mallard duckling: %d tris -- bill %d, head %d (crown %d, stripe %d), neck %d, breast %d, wing %d, tail %d, '
              'back %d, flank %d, feet %d' % (len(F), int(bill.sum()), int(head.sum()), int(crown.sum()), int(stripe.sum()), int(neck.sum()),
              int(chest.sum()), int(wing.sum()), int(tail.sum()), int(back.sum()), int(flank.sum()), int(legs.sum())))
        return
    _ramp(Frgb, legs, MAL_FEET, lum)
    _ramp(Frgb, spec, MAL_SPECULUM, lum)
    if drake:
        _ramp(Frgb, bill, MAL_DBILL, lum)
        _ramp(Frgb, head | (neck & ~collar), MAL_GREEN, lum)
        _ramp(Frgb, collar, MAL_COLLAR, lum)
        _ramp(Frgb, chest, MAL_CHEST, lum)
        _ramp(Frgb, wing & ~spec, MAL_WING, lum)
        _ramp(Frgb, back, MAL_BACK, lum)
        _ramp(Frgb, flank, MAL_FLANK, lum)
        _ramp(Frgb, tail & ~tip, MAL_RUMP, lum)
        _ramp(Frgb, tip, MAL_TAILW, lum)
    else:
        crown = head & (zn > 0.92)
        saddle = bill & (zn > 0.82)
        _ramp(Frgb, bill & ~saddle, MAL_HBILL, lum)
        _ramp(Frgb, saddle, MAL_HSADDLE, lum)
        _ramp(Frgb, (head & ~crown) | neck, MAL_HHEAD, lum)
        _ramp(Frgb, crown, MAL_HCROWN, lum)
        _ramp(Frgb, chest | back | flank | (wing & ~spec) | (tail & ~tip), MAL_HBODY, lum)
        _ramp(Frgb, tip, MAL_HTAIL, lum)
    print('           mallard %s: %d tris -- bill %d, head %d, neck %d (collar %d), breast %d, wing %d (speculum %d), '
          'tail %d (tip %d), back %d, flank %d, feet %d' % ('drake' if drake else 'hen', len(F), int(bill.sum()), int(head.sum()),
          int(neck.sum()), int(collar.sum()), int(chest.sum()), int(wing.sum()), int(spec.sum()), int(tail.sum()), int(tip.sum()),
          int(back.sum()), int(flank.sum()), int(legs.sum())))


PIG_BODY = [_hex(h) for h in ('#b97874', '#d4918b', '#e8a8a0', '#f3bdb4', '#f8cdc5')]
PIG_SNOUT = [_hex(h) for h in ('#c4706f', '#d98582', '#e89a94')]
PIG_HOOF = [_hex(h) for h in ('#4f423f', '#665652')]


def paint_pig(Pm, F, Frgb):
    """The wild boar as a PINK PIG (user 2026-12-05), on the rest-pose TRIANGLES (they ride every clip): placed facing -y,
    z up -- the snout the front 7% of the length (above the feet; the tusks, one mesh with the head, go with it), the hooves
    the lowest 7% of the height, the rest the pig's pink. Each part keeps the texture's own light and dark by rank (_ramp)."""
    C = Pm[F].mean(1)
    lo, hi = C.min(0), C.max(0)
    yn = (C[:, 1] - lo[1]) / max(1e-6, hi[1] - lo[1])   # 0 the snout's tip .. 1 the tail's
    zn = (C[:, 2] - lo[2]) / max(1e-6, hi[2] - lo[2])   # 0 the hooves .. 1 the back
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    hoof = zn < 0.07
    snout = (yn < 0.07) & ~hoof
    _ramp(Frgb, hoof, PIG_HOOF, lum)
    _ramp(Frgb, snout, PIG_SNOUT, lum)
    _ramp(Frgb, ~(hoof | snout), PIG_BODY, lum)
    print('           pig: %d tris -- snout %d, hooves %d' % (len(F), int(snout.sum()), int(hoof.sum())))


# THE GROWN RABBIT'S OWN COLOURS (engine/src/ai/mammalgen.h, the `rab` coat -- user 2026-12-08: "recolor the new bunny to
# match the existing bunny. also make a new snow bunny as well"): tan, a shade darker along the back, white beneath, cream
# feet, the ears tipped a deeper tan; the snow bunny's winter white, its ear tips black
RABBIT_COAT = [(189, 152, 104), (201, 164, 114), (212, 176, 126)]
RABBIT_BACK = [(168, 132, 88), (178, 140, 94)]
RABBIT_WHITE = [(232, 228, 216), (242, 238, 228), (246, 244, 238)]
RABBIT_FEET = [(214, 204, 184), (226, 216, 196)]
RABBIT_EARTIP = [(140, 104, 70)]
RABBIT_EYE = [(16, 12, 10)]
SNOWRABBIT_COAT = [(232, 231, 228), (244, 243, 238), (250, 249, 246)]
SNOWRABBIT_BACK = [(220, 219, 216), (226, 225, 222)]
SNOWRABBIT_WHITE = [(246, 245, 242), (250, 249, 246)]
SNOWRABBIT_FEET = [(206, 204, 200), (214, 212, 208)]
SNOWRABBIT_EARTIP = [(30, 28, 28)]


def paint_rabbit(Pm, F, Frgb, d, snow=False):
    """WildMesh's rabbit in the grown rabbit's coat, on the rest-pose TRIANGLES (they ride every clip): placed facing -y,
    z up. The feet the lowest 6% of the height; the ear tips the top 6%; white where the face looks down (the belly, the
    throat, under the tail) or where the texture is already pale (its chest, chin and cotton tail); the eyes where the
    texture is near black on the head; a darker band along the back (the top quarter, facing up); the rest the coat --
    each part keeping the texture's own light and dark by rank (_ramp)."""
    T = Pm[F]
    C = T.mean(1)
    lo, hi = C.min(0), C.max(0)
    yn = (C[:, 1] - lo[1]) / max(1e-6, hi[1] - lo[1])   # 0 the nose .. 1 the tail
    zn = (C[:, 2] - lo[2]) / max(1e-6, hi[2] - lo[2])   # 0 the feet .. 1 the ear tips
    N = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    N = N / np.maximum(np.linalg.norm(N, axis=1), 1e-12)[:, None]
    # (the mesh's winding: the faces near the top should look up -- if most look down, every normal is turned round)
    if N[zn > 0.80, 2].mean() < 0.0:
        N = -N
    ny, nz = N[:, 1], N[:, 2]
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    feet = zn < 0.06
    # (the ear tips are NOT painted by height -- a 10 cm voxel's colour vote took and lost them frame to frame, and the
    #  head lowered to graze dropped them under the band -- user 2026-12-08: "keep the tips of the ear on the snow bunny
    #  still" / "same goes for the tan bunny, but the tips are a darker tan": the spec's earTips stamp one a side, below)
    tips = np.zeros(len(F), bool)
    # (the eyes are NOT painted off the texture's dark triangles -- at 10 cm they won and lost their voxel frame to frame,
    #  the flicker -- user 2026-12-08: "they keep flickering"; the spec's eyesFromHead + eyesRow + markColour stamp one a side)
    eye = np.zeros(len(F), bool)
    # WHITE ON THE BELLY AND THE TAIL ONLY (user 2026-12-08: "the tan bunny as white on its back which is wrong, there
    # should only be white on its belly, like the old bunnies" / "and the tail should be white too"): the belly is what
    # faces down between the legs; the cotton tail is its own bones' (spec marks tail1/tail2 -- Tail1, Tail2) -- the
    # back end by position took the whole rump
    def has(key):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        m = np.zeros(max(F.max(), d['mark_' + key].max()) + 1, bool)
        m[d['mark_' + key]] = True
        return m[F].any(1)
    under = (nz < -0.30) & (zn < 0.50) & (yn > 0.12) & (yn < 0.88)
    tail = has('tail1') | has('tail2')
    white = (under | tail) & ~feet & ~eye & ~tips
    back = (zn > 0.50) & (nz > 0.35) & (yn > 0.25) & ~white & ~tips & ~eye & ~tail
    coat = ~(feet | tips | eye | white | back)
    _ramp(Frgb, feet, SNOWRABBIT_FEET if snow else RABBIT_FEET, lum)
    _ramp(Frgb, tips, SNOWRABBIT_EARTIP if snow else RABBIT_EARTIP, lum)
    _ramp(Frgb, eye, RABBIT_EYE, lum)
    _ramp(Frgb, white, SNOWRABBIT_WHITE if snow else RABBIT_WHITE, lum)
    _ramp(Frgb, back, SNOWRABBIT_BACK if snow else RABBIT_BACK, lum)
    _ramp(Frgb, coat, SNOWRABBIT_COAT if snow else RABBIT_COAT, lum)
    print('           %srabbit: %d tris (tail %d) -- white %d, back %d, feet %d, ear tips %d, eyes %d' % (
        'snow ' if snow else '', len(F), int(tail.sum()), int(white.sum()), int(back.sum()), int(feet.sum()), int(tips.sum()), int(eye.sum())))


def _ramp(Frgb, sel, cols, lum):
    ix = np.nonzero(sel)[0]
    if not len(ix):
        return
    r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
    cols = np.array(cols, np.float64)
    st = np.linspace(0.0, 1.0, len(cols))
    Frgb[ix] = np.stack([np.interp(r, st, cols[:, q]) for q in range(3)], 1)


def paint_chicken(Pm, F, Frgb, d, white_body=True):
    """WildMesh's brown hen as a white one, on the rest-pose TRIANGLES: the comb
    (its Queue-de-cheval bone) and whatever on the head the texture already has
    red (the wattles) red; the front of the head that is not red -- the beak --
    and the scaly shanks and feet (HorseLink, Foot, the toes) orange-yellow; the
    rest white, the texture's own shading kept as soft greys by rank."""
    def has(key):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        m = np.zeros(max(F.max(), d['mark_' + key].max()) + 1, bool)
        m[d['mark_' + key]] = True
        return m[F].any(1)
    head, comb, legs = has('head'), has('comb'), has('legs')
    rgb = Frgb.copy()
    lum = rgb @ np.array([0.299, 0.587, 0.114])
    mx, mn = rgb.max(1), rgb.min(1)
    sat = (mx - mn) / np.maximum(mx, 1.0)
    reddish = (rgb[:, 0] > rgb[:, 1] * 1.35) & (rgb[:, 0] > rgb[:, 2] * 1.35) & (sat > 0.35)
    cy = Pm[F][:, :, 1].mean(1)            # the bird faces -y
    cz = Pm[F][:, :, 2].mean(1)
    hy, hz = cy[head], cz[head]
    front = head & (cy < hy.min() + 0.35 * (hy.max() - hy.min())) if head.any() else head
    low = head & (cz < hz.min() + 0.35 * (hz.max() - hz.min())) if head.any() else head
    top = head & (cz > hz.min() + 0.62 * (hz.max() - hz.min())) if head.any() else head
    # THE COMB ON TOP AND THE WATTLES HANGING UNDER, nothing else red: the
    # texture's whole face is reddish, and taken as red it hid the beak (the
    # first bake was a red head on a white bird). (The "Queue-de-cheval" bone is
    # NOT the comb -- red on it alone left the crown white.)
    red = ((top | low) & reddish & ~front) | (low & reddish) | comb   # (the rooster's comb has its own bones)
    beak = front & ~red & ~low
    yellow = beak | (legs & ~head)
    white = ~(red | yellow)
    if white_body:   # (the rooster keeps his own plumage)
        _ramp(Frgb, white, HEN_WHITE, lum)
    _ramp(Frgb, red, HEN_RED, lum)
    _ramp(Frgb, yellow, HEN_YELLOW, lum)
    print('           chicken coat: %d tris -- red %d, beak %d, legs %d, white %d' % (
        len(F), int(red.sum()), int(beak.sum()), int((legs & ~head).sum()), int(white.sum())))


def paint_dolphin(Pm, F, Frgb):
    """THE DOLPHIN IN A DOLPHIN'S COLOURS (user 2026-10-05: "they have brown in
    them. make them the traditional dolphin colors of a light blue with a white
    belly. make everything blended nicely"). nolanfa's texture is a common
    dolphin's -- a dark cape over a tan hourglass -- so the coat is laid fresh on
    the TRIANGLES in the rest pose (it rides the body through the swim): blue over
    the back, fins and flukes, a paler blue down the flanks, white under, blended
    by where each triangle sits in its own slice of the body (centre line and
    half-height measured along it, so the line follows the beak, the melon and
    the tail stock rather than one level). The texture's brightness is kept as a
    light shade (+-8%, ranked so the old cape cannot show), and the eyes stay dark."""
    T = Pm[F]
    c = T.mean(1)
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    y = c[:, 1]
    y0, y1 = y.min(), y.max()
    nb = 40
    bi = np.clip(((y - y0) / max(1e-9, y1 - y0) * nb).astype(int), 0, nb - 1)
    zc, hh, ok = np.zeros(nb), np.ones(nb), np.zeros(nb, bool)
    for b in range(nb):
        m = bi == b
        if m.sum() < 3:
            continue
        zs = T[m][:, :, 2].reshape(-1)
        lo, hi = np.percentile(zs, 5), np.percentile(zs, 95)
        zc[b], hh[b], ok[b] = 0.5 * (lo + hi), max(1e-3, 0.5 * (hi - lo)), True
    xs = np.arange(nb)   # empty slices take their neighbours' line
    zc, hh = np.interp(xs, xs[ok], zc[ok]), np.interp(xs, xs[ok], hh[ok])
    v = np.clip((c[:, 2] - zc[bi]) / hh[bi], -1.5, 1.5)          # -1 belly .. +1 back
    # ...A BOTTLENOSE'S GREYS (same day, with a photograph: "can you actually
    # make the dolphin colors like this") -- a slate cape along the spine, a
    # softer grey down the flanks, a pale grey-white belly; the blend as before
    top = np.array(_hex('#4a545c'), float)        # the cape along the spine and fin
    back = np.array(_hex('#636e77'), float)       # slate grey
    flank = np.array(_hex('#929ca3'), float)      # the softer grey down the side
    belly = np.array(_hex('#dcdfe0'), float)      # pale grey-white

    def sm(a, b, t):
        t = np.clip((t - a) / (b - a), 0.0, 1.0)
        return (t * t * (3.0 - 2.0 * t))[:, None]
    col = belly + (flank - belly) * sm(-0.55, -0.05, v)
    col = col + (back - col) * sm(-0.05, 0.45, v)
    col = col + (top - col) * sm(0.55, 1.0, v)
    r = np.argsort(np.argsort(lum)) / max(1, len(lum) - 1)
    col *= (0.92 + 0.16 * r)[:, None]
    # the eyes: the darkest triangles on the face keep a near-black
    eye = (lum < np.percentile(lum, 2)) & ((y - y0) < 0.25 * (y1 - y0))
    col[eye] = _hex('#16181c')
    Frgb[:] = np.clip(col, 0, 255)
    print('           dolphin coat: %d tris, eyes %d' % (len(F), int(eye.sum())))


def paint_gator(Pm, F, Frgb, back=None, belly_cols=None, belly_nz=-0.35):
    """WildMesh's American alligator in the user's colours, laid on the
    TRIANGLES in the rest pose (so it rides the body through every clip): the
    underside -- belly, throat, the tail's underside, faces turned to the
    ground -- on the tan ramp, the rest on the green one. Where a triangle falls
    on its ramp is the texture's own brightness, ranked, so the scutes, the
    spots and the shading keep their pattern in the new colours."""
    T = Pm[F]
    n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    cz = T[:, :, 2].mean(1)
    zmin, zmax = cz.min(), cz.max()
    # place() MIRRORS (it turns the model to face -y by negating y), which turns
    # every triangle's winding and so its normal: the first bake painted the
    # BACK tan. Whichever way the normals point, "down" is the side lower down.
    if cz[n[:, 2] < -0.5].mean() > cz[n[:, 2] > 0.5].mean():
        n = -n
    # the TRUE underside only: a gator is so flat that "a side face in its lowest
    # fifth" took its whole flank, seen from above, as belly (first bake)
    # (belly_nz: how far round the flank the belly reaches -- the iguana's is
    # higher, so its tan shows from the side)
    belly = (n[:, 2] < belly_nz) | ((n[:, 2] < 0.0) & (cz < zmin + 0.08 * (zmax - zmin)))
    lum = Frgb @ np.array([0.299, 0.587, 0.114])

    def ramp(sel, cols):
        ix = np.nonzero(sel)[0]
        if not len(ix):
            return
        r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
        cols = np.array(cols, np.float64)
        st = np.linspace(0.0, 1.0, len(cols))
        Frgb[ix] = np.stack([np.interp(r, st, cols[:, q]) for q in range(3)], 1)
    ramp(~belly, back if back is not None else GATOR_BACK)
    ramp(belly, belly_cols if belly_cols is not None else GATOR_BELLY)
    print('           alligator coat: %d tris, belly %d' % (len(F), int(belly.sum())))


LEG_COVERAGE = {'camel_calf': 0.03, 'jaguar_cub': 0.04, 'panther_cub': 0.04, 'calf': 0.02, 'polarbear_cub': 0.04}   # (calf: "missing voxels in its leg as well" at the spec's 0.04)   # (rows baked small: thin legs -- see the voxel loop)
LEG_SKIN = {'calf'}   # (the legs' skin filled: only these -- the cubs' legs went to blobs with it, user 2026-11-18)
CAT_COLOURS['jaguar_cub'] = CAT_COLOURS['jaguar']    # (the cubs wear their parents' coats -- 2026-11-18)
CAT_COLOURS['panther_cub'] = CAT_COLOURS['panther']


# THE TROUT IN A COD'S OR A SALMON'S COAT (user 2026-11-18: "find me new cod and salmon models. these look terrible" -- the
# WildMesh trout is the pack's quality and swims; see the cod_wm / salmon_wm rows). Painted on the TRIANGLES in the rest
# pose, by height in the body (the back over ~62% of it, the belly under ~33%), the texture's own light and dark kept as a
# modulation: the SALMON a steel blue-grey back with black X-spots over the lateral line, silver flanks, a white belly; the
# COD a mottled olive-brown back, a pale lateral line, a cream belly
# THE CATFISH DARK GREY (user 2026-11-18: "make the catfish a dark grey.... add white whiskers"): on the TRIANGLES in the
# rest pose, by height in the body -- a dark slate back, a grey flank, a pale grey belly -- the scan's own light and dark
# kept as a modulation (the whiskers are voxels, spec "whiskers")
def paint_catfish(Pm, F, Frgb):
    z = Pm[F].mean(1)[:, 2]
    z0, z1 = np.percentile(z, 2), np.percentile(z, 98)
    h = np.clip((z - z0) / max(1e-6, z1 - z0), 0.0, 1.0)[:, None]
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    mod = np.clip(0.85 + 0.30 * (lum - lum.mean()) / max(1.0, lum.std() * 2.0), 0.72, 1.12)[:, None]
    back, flank, belly = np.array([46, 48, 52.0]), np.array([74, 76, 80.0]), np.array([150, 150, 148.0])
    t_back = np.clip((h - 0.50) / 0.20, 0.0, 1.0)
    t_belly = np.clip((0.30 - h) / 0.15, 0.0, 1.0)
    col = flank * (1.0 - t_back) + back * t_back
    col = col * (1.0 - t_belly) + belly * t_belly
    Frgb[:] = np.clip(col * mod, 0, 255)
    print('           catfish: dark grey coat')


def paint_fish(name, Pm, F, Frgb):
    cen = Pm[F].mean(1)
    z = cen[:, 2]
    z0, z1 = np.percentile(z, 2), np.percentile(z, 98)
    h = np.clip((z - z0) / max(1e-6, z1 - z0), 0.0, 1.0)
    lum = Frgb @ np.array([0.299, 0.587, 0.114])
    mod = np.clip(0.80 + 0.40 * (lum - lum.mean()) / max(1.0, lum.std() * 2.0), 0.65, 1.15)[:, None]
    # a cell noise over the body, for the spots and the mottle (metres, the rest pose)
    cell = np.floor(cen / np.array([0.07, 0.07, 0.07])).astype(np.int64)
    hsh = ((cell[:, 0] * 73856093) ^ (cell[:, 1] * 19349663) ^ (cell[:, 2] * 83492791)) & 1023
    r = hsh / 1023.0
    # (2026-11-18, "salmon should be a reddish color with a greenish head and the cod should be a tanish color": the salmon a
    #  spawning sockeye -- red body, a darker red back, a green head; the cod tan)
    if name == 'salmon_wm':
        back, flank, belly, spot = np.array([128, 34, 30.0]), np.array([190, 52, 42.0]), np.array([214, 168, 150.0]), np.array([96, 24, 22.0])
    elif name in ('bass_wm', 'bass_hq'):   # the largemouth: a dark olive back, green-gold flanks, a broken black stripe along the side
        back, flank, belly, spot = np.array([48, 70, 34.0]), np.array([128, 146, 72.0]), np.array([232, 228, 200.0]), np.array([28, 34, 20.0])
    else:   # cod_wm -- tan
        back, flank, belly, spot = np.array([146, 122, 84.0]), np.array([198, 174, 130.0]), np.array([234, 224, 200.0]), np.array([112, 92, 60.0])
    t_back = np.clip((h - 0.52) / 0.18, 0.0, 1.0)[:, None]
    t_belly = np.clip((0.40 - h) / 0.14, 0.0, 1.0)[:, None]
    col = flank * (1.0 - t_back) + back * t_back
    col = col * (1.0 - t_belly) + belly * t_belly
    if name == 'salmon_wm':
        spots = (h > 0.58) & (r < 0.06)   # (a sockeye in red: few spots)
    elif name in ('bass_wm', 'bass_hq'):
        spots = (np.abs(h - 0.50) < 0.09) & (r < 0.62)   # (the lateral blotches, a broken band at mid-height)
    else:
        spots = (h > 0.45) & (r < 0.34)            # the cod's mottle, denser
        line = np.abs(h - 0.48) < 0.035              # ...and its pale lateral line
        col[line] = np.array([214, 206, 176.0])
    col[spots] = spot * (1.0 if name == 'salmon_wm' else 1.15)
    # THE SOCKEYE'S GREEN HEAD: the front ~22% of the length -- the LOW y end of the placed pose, the nose's, now that
    #  FLIP_NAMES turns the trout head-first (it was the high end while the fish swam tail first), darker on top
    if name == 'salmon_wm':
        y = cen[:, 1]
        a = (y - y.min()) / max(1e-6, y.max() - y.min())
        head = a < 0.22
        green = np.array([66, 96, 56.0]) * (1.0 - t_belly[:, 0])[:, None] + np.array([170, 176, 150.0]) * t_belly
        col[head] = green[head] * np.where(h[head] > 0.6, 0.85, 1.0)[:, None]
        print('           salmon: %d head triangles green' % int(head.sum()))
    if name == 'bass_hq':   # (the scan's own texture kept under it, half and half -- its gill plate, its fins' edges)
        Frgb[:] = np.clip(0.5 * Frgb + 0.5 * col * mod, 0, 255)
    else:
        Frgb[:] = np.clip(col * mod, 0, 255)
    print('           %s coat: %d spots, back %d, belly %d' % (name, int(spots.sum()), int((h > 0.62).sum()), int((h < 0.33).sum())))


# A POLAR BEAR'S BLACK NOSE AND SOLES (user 2026-11-18, with a photo): on the TRIANGLES in the placed rest pose -- the nose the
# front ~4% of the length at head height (the rest pose faces -y), the soles the bottom ~3.5% of the height
def paint_polar_marks(Pm, F, Frgb):
    cen = Pm[F].mean(1)
    y0, y1 = cen[:, 1].min(), cen[:, 1].max()
    z1 = cen[:, 2].max()
    nose = (cen[:, 1] < y0 + 0.04 * (y1 - y0)) & (cen[:, 2] > 0.30 * z1)
    soles = cen[:, 2] < 0.035 * z1
    Frgb[nose] = np.array([18.0, 16.0, 16.0])
    Frgb[soles] = np.array([30.0, 27.0, 26.0])
    print('           polar marks: nose %d, soles %d triangles black' % (int(nose.sum()), int(soles.sum())))


# THE TURKEY'S LEGS LIGHT ORANGE (user 2026-11-18: "make the turkeys legs a light orange"): every triangle under ~28% of its
# height in the placed rest pose -- the shanks and feet; the fan and the wattle are high
def paint_turkey_legs(Pm, F, Frgb):
    cen = Pm[F].mean(1)
    legs = cen[:, 2] < 0.28 * cen[:, 2].max()
    lum = Frgb[legs] @ np.array([0.299, 0.587, 0.114])
    Frgb[legs] = np.clip(np.array([236.0, 162.0, 98.0])[None, :] * (0.88 + 0.12 * lum[:, None] / max(1.0, float(lum.max()))), 0, 255)
    print('           turkey: %d leg triangles light orange' % int(legs.sum()))


class _NpzDict(dict):   # (a loaded npz turned editable, its .files kept)
    @property
    def files(self):
        return list(self.keys())


def _paint_mod(lum, c):
    """"paintContrast": c -- HOW MUCH OF THE TEXTURE'S LIGHT AND DARK A PAINTED PART KEEPS (user 2026-12-08, the tortoise:
    "put more texture on the turtle. a little more contrast"): each triangle's brightness against its part's average,
    scaled by c (0 = flat colour, 1 = the texture's own swing), held to 0.45..1.55"""
    m = max(1.0, float(np.median(lum)))
    return np.clip(1.0 + c * (lum / m - 1.0), 0.45, 1.55)


def specj_early(spec):
    return json.load(open('%s/%s' % (SRC, spec)))


def paint_cat(name, Pm, F, Frgb, d, size):
    """THE JAGUAR'S COAT on the leopard (user 2026-10-04): the texture's
    rosettes are a quarter of a voxel and average to mud at 10 cm, so the coat
    is the grown jaguar's -- mammalgen's catMark field at its cell sizes -- laid
    on the TRIANGLES in the rest pose, so it rides the body through every clip.
    The texture still decides where the cat is pale (the belly, chest, inner
    legs, chin) and how dark its coat runs. Regions from the rig's bones: the
    head's solid spots, the tail's spots to a black tip, the legs' spots, the
    back's elongated ones, rosettes on the flanks, blotches on the belly."""
    col = CAT_COLOURS[name]
    L = Pm[F].mean(1) / size                       # the cat's own metres
    rgb = Frgb.copy()
    lum = rgb @ np.array([0.299, 0.587, 0.114])
    mx, mn = rgb.max(1), rgb.min(1)
    sat = (mx - mn) / np.maximum(mx, 1.0)
    pale = (lum >= 150) & (sat < 0.30)

    def has(key):
        if ('mark_' + key) not in d or not len(d['mark_' + key]):
            return np.zeros(len(F), bool)
        m = np.zeros(max(F.max(), d['mark_' + key].max()) + 1, bool)
        m[d['mark_' + key]] = True
        return m[F].any(1)
    head, tail, tip, legs = has('head'), has('tail'), has('tailtip'), has('legs')
    # coat tone from the texture's own shading, by rank (darker over the back)
    r = np.argsort(np.argsort(lum)) / max(1, len(lum) - 1)
    tone = np.where(r < 0.33, 1, np.where(r < 0.75, 0, 2))
    out = np.array([col['coat'][t] for t in tone], np.float64)
    out[pale] = [col['pale'][0] if v > 0.5 else col['pale'][1] for v in r[pale]]
    spot = np.array(col['spot'], np.float64)
    zmax = L[:, 2].max()
    body = ~(head | tail | legs)
    # flanks: rosettes (cell 0.30), the middle a deeper tawny
    mk = cat_mark(L, 0.30, True, 0x7A62)
    fl = body & ~pale
    out[fl & ((mk == 1) | (mk == 3))] = spot
    out[fl & (mk == 2)] = col['inside']
    # along the spine: spots drawn out along it, often into a stripe
    spine = body & (L[:, 2] > 0.86 * zmax) & (np.abs(L[:, 0] - np.median(L[:, 0])) < 0.06)
    m2 = cat_mark(L * np.array([1.0, 0.45, 1.0]), 0.14, False, 0x7A61)
    out[spine & (m2 == 3)] = spot
    # the belly: blotches
    out[body & pale & (cat_mark(L, 0.12, False, 0x7A63) == 3)] = spot
    # the head: small solid spots, the chin white
    out[head & ~pale & (cat_mark(L, 0.075, False, 0x7A64) == 3)] = spot
    out[head & pale] = col['white']
    # the legs and the tail: solid spots; the tail's end black
    out[legs & ~pale & (cat_mark(L, 0.11, False, 0x7A65) == 3)] = spot
    out[tail & (cat_mark(L, 0.11, False, 0x7A67) == 3)] = spot
    out[tip] = spot
    Frgb[:] = out
    print('           %s coat: %d tris, rosette %d, pale %d, head %d, tail %d, legs %d' % (
        name, len(F), int((fl & (mk > 0)).sum()), int(pale.sum()), int(head.sum()), int(tail.sum()), int(legs.sum())))


# BAKE_PREVIEW=clip:frame:out.png -- ONE frame voxelised and drawn, side and front, to a PNG (hair-card voxels -- most
# of their nearest triangles "surface_materials" or M_Hair -- in magenta), and nothing written to the game's assets: a
# bake checked before its 40 minutes are spent (user 2026-10-20: "before you rebake the horse you need to confirm
# with a png that the artifact is gone")
PREVIEW = None
if os.environ.get('BAKE_PREVIEW'):
    _pc, _pf, _pp = os.environ['BAKE_PREVIEW'].split(':', 2)
    PREVIEW = (_pc, int(_pf), _pp)


def preview_png(vox, dims, F, P, tm, mats, tree):
    from PIL import Image
    hair = [mats.index(m) for m in mats if 'Hair' in m]
    S = 8
    SX, SY, SZ = dims
    side = Image.new('RGB', (SY * S, SZ * S), (40, 44, 52))
    front = Image.new('RGB', (SX * S, SZ * S), (40, 44, 52))
    best_s, best_f = {}, {}
    for (x, y, z), col in vox.items():
        if (y, z) not in best_s or x < best_s[(y, z)][0]:
            best_s[(y, z)] = (x, col, (x, y, z))
        if (x, z) not in best_f or y < best_f[(x, z)][0]:
            best_f[(x, z)] = (y, col, (x, y, z))
    def tint(k, col):
        q = np.array([(k[0] + 0.5) * V, (k[1] + 0.5) * V, (k[2] + 0.5) * V])
        _, idx = tree.query(q, k=6)
        if hair and np.isin(tm[idx], hair).sum() >= 4:
            return (255, 0, 255)
        return tuple(int(v) for v in col)
    from PIL import ImageDraw
    ds, df = ImageDraw.Draw(side), ImageDraw.Draw(front)
    for (y, z), (_, col, k) in best_s.items():
        ds.rectangle([y * S, (SZ - 1 - z) * S, y * S + S - 2, (SZ - 1 - z) * S + S - 2], fill=tint(k, col))
    for (x, z), (_, col, k) in best_f.items():
        df.rectangle([x * S, (SZ - 1 - z) * S, x * S + S - 2, (SZ - 1 - z) * S + S - 2], fill=tint(k, col))
    out = Image.new('RGB', (side.width + front.width + S * 2, SZ * S), (20, 20, 24))
    out.paste(side, (0, 0))
    out.paste(front, (side.width + S * 2, 0))
    out.save(PREVIEW[2])
    print('PREVIEW', PREVIEW[0], PREVIEW[1], len(vox), 'voxels ->', PREVIEW[2])


def bake(name, only_clip=None, meta_only=False):
    src, spec, withers, drop, size = ANIMALS[name]
    d = export_frames(src, spec)
    specj = json.load(open('%s/%s' % (SRC, spec)))
    # "hover": [clip, ...] -- A CLIP HELD WHERE IT STARTED, UP AND DOWN (user 2026-11-18, the seagull: its take-off climbs
    # ~15 m, and the one grid every frame shares grew 154 voxels tall): each frame's vertices moved so their median height
    # is the clip's first frame's -- it flaps and lifts its feet where it stands, as the editor plays everything stationary
    if specj_early(spec).get('hover'):
        d = _NpzDict({k: d[k] for k in d.files})
        for c in specj_early(spec)['hover']:
            k = 'clip_' + c
            if k in d and len(d[k]):
                A = np.array(d[k], np.float64)
                z0 = np.median(A[0][:, 2])
                A[:, :, 2] -= (np.median(A[:, :, 2], axis=1) - z0)[:, None]
                d[k] = A.astype(np.float32)
                print('           hover %s: held at its first frame height' % c)
    tris, trgb, tobj, objs = d['tris'], d['tri_rgb'], d['tri_obj'], [str(o) for o in d['objs']]
    keep = np.array([objs[o] not in drop for o in tobj])
    # "dropMarks": [mark, ...] -- A PART LEFT OUT by its vertex group (exported as a mark): every triangle touching it goes
    # (user 2026-11-18, the turkey: "the turkey still has some loose voxels here" -- its chest beard, a hair tuft far under a
    # voxel, hung in loose voxels and touched the body at a corner, so dropSpecks kept it)
    for mk in specj.get('dropMarks', []):
        if ('mark_' + mk) in d and len(d['mark_' + mk]):
            keep &= ~np.isin(tris, d['mark_' + mk]).any(1)
            print('           dropped the %s: %d triangles' % (mk, int(np.isin(tris, d['mark_' + mk]).any(1).sum())))
    F = tris[keep]
    Frgb = trgb[keep].astype(np.float64)
    # "material_tint": {material: [r, g, b]} -- each multiplies its triangles' texture colour, as the pack's own
    # materials do: WildMesh's realistic horse ships GREY masks (body 156, hair a flat 180) meant to be tinted, so
    # untinted every horse came out grey (user 2026-10-20: "bake the horses with the correct color"). Needs tri_mat
    # (glb_frames.py, 2026-10-20).
    mats = [str(m) for m in d['mats']] if 'mats' in d else []
    tm = d['tri_mat'][keep] if 'tri_mat' in d else np.zeros(len(F), np.int32)
    # "surface_materials": [material, ...] -- OPEN SHEETS (hair cards) kept out of the inside vote and drawn as the
    # voxels their surface passes through instead (user 2026-10-20: "the square artifact is still hanging off the
    # neck" -- the inside vote counts crossings, and a ray through one open card flips inside and out, so the horse's
    # mane cards filled a solid block beyond them whatever the alpha cut kept)
    sheet = np.isin(tm, [mats.index(m) for m in specj.get('surface_materials', []) if m in mats])
    if specj.get('material_tint') and 'tri_mat' in d:
        for mname, tint in specj['material_tint'].items():
            if mname in mats:
                sel = tm == mats.index(mname)
                Frgb[sel] = np.clip(Frgb[sel] * np.array(tint, np.float64), 0, 255)
                print('           tint %s x(%.2f %.2f %.2f) on %d triangles' % ((mname,) + tuple(tint) + (int(sel.sum()),)))
    # "paintMarks": {mark: [r, g, b]} -- A PART PAINTED BY ITS VERTEX GROUP (exported as a mark): every triangle with two
    # of its corners in the group takes the colour, the texture's light and dark kept as a slight modulation (user
    # 2026-11-18: "work on the red fox.... refine it" -- its black stockings, black ear backs and white tail tip, which
    # the texture has but which a 10 cm voxel's colour average lost into the orange)
    for mk, rgb in specj.get('paintMarks', {}).items():
        if ('mark_' + mk) in d and len(d['mark_' + mk]):
            sel = np.isin(F, d['mark_' + mk]).sum(1) >= 2
            lum = Frgb[sel] @ np.array([0.299, 0.587, 0.114])
            mod = (0.92 + 0.16 * lum / max(1.0, float(lum.max()))) if len(lum) else lum
            if specj.get('paintContrast') and len(lum):   # (see paintContrast below)
                mod = _paint_mod(lum, float(specj['paintContrast']))
            Frgb[sel] = np.clip(np.array(rgb, np.float64)[None, :] * mod[:, None], 0, 255)
            print('           paint %s (%d %d %d) on %d triangles' % ((mk,) + tuple(rgb) + (int(sel.sum()),)))
    # "paintShell": {"top": [r, g, b], "under": [r, g, b], "skip": [mark, ...], "underZ": -0.35} -- THE REST OF THE ANIMAL
    # IN TWO COLOURS, BY WHICH WAY IT FACES (user 2026-12-08, the tortoise: "make the shell more brown. make the belly tan"):
    # every triangle not in a skipped mark (painted above -- its head and legs) takes "top", or "under" where its face points
    # down (normal z under underZ, in the first clip's first frame, Blender's z up) -- the plastron; the texture's light and
    # dark kept as paintMarks keeps them, a little stronger, so the plates still read
    shellTri = None   # (the paintShell triangles -- its dropBumps, below)
    if specj.get('paintShell'):
        ps = specj['paintShell']
        skip = np.zeros(len(F), bool)
        for mk in ps.get('skip', []):
            if ('mark_' + mk) in d and len(d['mark_' + mk]):
                skip |= np.isin(F, d['mark_' + mk]).sum(1) >= 2
        P0 = np.array(d['clip_' + next(iter(specj['clips']))][0], np.float64)
        nrm = np.cross(P0[F[:, 1]] - P0[F[:, 0]], P0[F[:, 2]] - P0[F[:, 0]])
        nz = nrm[:, 2] / np.maximum(np.linalg.norm(nrm, axis=1), 1e-12)
        under = ~skip & (nz < float(ps.get('underZ', -0.35)))
        top = ~skip & ~under
        shellTri = top | under
        lum = Frgb @ np.array([0.299, 0.587, 0.114])
        for sel, rgb in ((top, ps['top']), (under, ps['under'])):
            if sel.any():
                mod = 0.84 + 0.32 * lum[sel] / max(1.0, float(lum[sel].max()))
                if specj.get('paintContrast'):
                    mod = _paint_mod(lum[sel], float(specj['paintContrast']))
                Frgb[sel] = np.clip(np.array(rgb, np.float64)[None, :] * mod[:, None], 0, 255)
        print('           paintShell: top (%d %d %d) on %d triangles, under (%d %d %d) on %d'
              % (tuple(ps['top']) + (int(top.sum()),) + tuple(ps['under']) + (int(under.sum()),)))
    # "paletteFrom": {"npz": <another bake's frames npz, under SRC>, "split": [keyword, ...]} -- ANOTHER MODEL'S COLOURS,
    # PUT WHERE THEY WERE ON IT (user 2026-11-18: "take the mooses color on 51 and apply those colors to the new moose on
    # 52"): both models' first idle (or walk) frame turned head-forward the way orient() turns them (long axis, the head the
    # higher end) and scaled into one box; every triangle here takes the colour of the NEAREST triangle there, part to part
    # (a part: the objects a keyword names -- the antlers, Antler_Moose here and Chifre_Moose there -- and the rest). A
    # brightness-rank match was tried first and inverted the coat: this texture's legs are its lightest part.
    if specj.get('paletteFrom'):
        pf = specj['paletteFrom']
        od = np.load('%s/%s' % (SRC, pf['npz']), allow_pickle=False)
        oobjs = [str(o) for o in od['objs']]
        keys = pf.get('split', [])

        def boxed(P):
            xy = P[:, :2] - P[:, :2].mean(0)
            ev, evec = np.linalg.eigh(np.cov(xy.T))
            ax = evec[:, np.argmax(ev)]
            t = xy @ ax
            lo, hi = np.percentile(t, 12), np.percentile(t, 88)
            if P[t > hi, 2].mean() < P[t < lo, 2].mean():
                ax = -ax
            side = np.array([-ax[1], ax[0]])
            Q = np.stack([xy @ side, xy @ ax, P[:, 2]], -1)
            return (Q - Q.min(0)) / np.maximum(Q.max(0) - Q.min(0), 1e-6)

        def first(dd):
            return dd['clip_idle'][0] if 'clip_idle' in dd else dd['clip_walk'][0]

        nP, oP = boxed(first(d)), boxed(first(od))
        nC = nP[tris[keep]].mean(1)
        oC = oP[od['tris']].mean(1)
        newObjOf = tobj[keep]
        for kw in (True, False):
            sel = np.array([any(k in objs[o] for k in keys) == kw for o in newObjOf])
            osel = np.array([any(k in oobjs[o] for k in keys) == kw for o in od['tri_obj']])
            # (...NOT ITS MOUTH: the old one's tongue and gums -- a strong red -- put a red patch on the new muzzle)
            orgb = od['tri_rgb'].astype(np.float64)
            osel &= ~((orgb[:, 0] > 1.8 * orgb[:, 1]) & (orgb[:, 2] >= 0.8 * orgb[:, 1]) & (orgb[:, 0] > 70))   # (its crimson, ~(83, 23, 27): blue up with green, where the fur's reds have it well under)
            if not sel.any() or not osel.any():
                continue
            _, idx = cKDTree(oC[osel]).query(nC[sel], k=3)
            Frgb[sel] = od['tri_rgb'][osel].astype(np.float64)[idx].mean(1)
            print('           palette from %s: %s %d triangles from the nearest of %d' % (
                pf['npz'], 'the ' + '/'.join(keys) if kw else 'the rest', int(sel.sum()), int(osel.sum())))
    # THE POLAR BEAR'S COAT (see its row): the brown bear's texture kept for its light and dark, the hue taken off -- a
    # warm white by the fur's brightness, the darkest (the nose, the eyes, the claws, the lips) left dark
    if name in ('polarbear', 'polarbear_cub'):
        lum = Frgb @ np.array([0.299, 0.587, 0.114])
        fur = lum >= 0   # (ALL of it cream: the texture's darkest 7%, kept dark, sat scattered in the fur and averaged to grey blotches -- the eyes, nose and soles are painted after, paint_polar_marks)
        rel = np.clip(lum / max(1.0, float(np.percentile(lum[fur], 75))), 0.0, 1.15)
        # (CREAM -- user 2026-11-18 with a photo: "make the polar bear a cream color ... black eyes a black nose and black on
        #  their feet" -- the warm yellow-white of the fur; the eyes, the nose and the soles are paint_polar_marks')
        Frgb[fur] = np.clip(np.array([238.0, 226.0, 196.0])[None, :] * (0.88 + 0.12 * rel[fur, None]), 0, 255)
        Frgb[~fur] = np.minimum(Frgb[~fur], 40.0) * 0.6
        print('           polar bear: %d fur triangles to white, %d left dark' % (int(fur.sum()), int((~fur).sum())))
    # THE CALF HAS NO UDDER (it is the mother's model -- see its row): her pink udder's triangles (pink: red over green,
    # blue up with green, light) take the cream of her belly
    if name == 'calf' and 'Cow/' in src:
        pink = (Frgb[:, 0] > 1.18 * Frgb[:, 1]) & (Frgb[:, 2] >= 0.85 * Frgb[:, 1]) & (Frgb @ np.array([0.299, 0.587, 0.114]) > 95)
        Frgb[pink] = np.array([214.0, 204.0, 188.0])
        print('           calf: %d pink (udder) triangles to the belly cream' % int(pink.sum()))
    clips = [c for c in specj['clips'] if 'clip_' + c in d]
    # (the in-betweens glb_frames made -- spec "transitions": trans_<a>_<b>, each its own folder; their spec is a one-pass clip)
    clips += sorted(k[5:] for k in d.files if k.startswith('clip_trans_'))
    for c in clips:
        if c.startswith('trans_'):
            specj['clips'].setdefault(c, {'loop': False})
    # -- ORIENTATION AND SIZE, from the first frame of the idle (or walk) ----
    ref = d['clip_' + ('idle' if 'idle' in clips else 'walk')][0]
    used = np.unique(F)
    # MEASURED WITHOUT THE ANTLERS: they sweep back over the shoulders, and a
    # buck measured with them came out a quarter too small beside his doe
    mF = tris[np.array([not (objs[o].startswith('Chifre') or 'Antler' in objs[o]) and objs[o] not in drop for o in tobj])]   # (+ WildMesh's Deer_Antler, 2026-10-04)
    R = ref[np.unique(mF)]
    # the long horizontal axis is the body; the HEAD end is the higher one
    xy = R[:, :2] - R[:, :2].mean(0)
    ev, evec = np.linalg.eigh(np.cov(xy.T))
    ax = evec[:, np.argmax(ev)]
    t = xy @ ax
    lo, hi = np.percentile(t, 12), np.percentile(t, 88)
    headHigh = R[t > hi, 2].mean() > R[t < lo, 2].mean()
    # "forward": [x, y] -- THE WAY IT FACES, given (the pelican, 2026-11-18: its wingspan is its longest axis, so the long
    # axis and the higher end would have flown it sideways): the raw model's horizontal direction of its head
    if specj.get('forward'):
        ax = np.array(specj['forward'], np.float64)
        ax = ax / np.linalg.norm(ax)
        t = xy @ ax
        headHigh = True
    fwd = ax if headHigh else -ax
    # ...EXCEPT THE ALLIGATOR, whose tail rides higher than its flat head: the
    # rule put its tail tip in front and walked it backwards
    if src in FLIP or name in FLIP_NAMES:
        fwd = -fwd
    yaw = math.atan2(fwd[0], fwd[1])   # turn fwd onto +y, then flip to -y

    def orient(P):
        c, s = math.cos(yaw), math.sin(yaw)
        x = P[..., 0] * c - P[..., 1] * s
        y = P[..., 0] * s + P[..., 1] * c
        return np.stack([x, -y, P[..., 2]], -1)   # facing -y
    Ro = orient(R)
    ground = Ro[:, 2].min()
    # WITHERS: the top of the back just behind the shoulders -- the highest
    # body point in the slab 30-42% of the length back from the nose, which
    # clears the raised head and neck in front and (for the camel) the hump
    ys = Ro[:, 1]
    L = ys.max() - ys.min()
    slab = (ys > ys.min() + 0.40 * L) & (ys < ys.min() + 0.55 * L)
    wz = np.percentile(Ro[slab, 2], 98) - ground
    k = (withers[1] / L) if isinstance(withers, tuple) else withers / wz
    print('%-9s withers %.2f model units -> x%.3f; length %.2f m' % (name, wz, k, L * k))
    legZ = 0.45 * wz * k   # the band "legCoverage" applies to: under the belly

    def place(P, keep=False):
        # IN PLACE: an animation that travels (root motion) is re-centred on
        # its own middle every frame -- the game moves the animal, not the clip
        # ...EXCEPT a clip in spec "noRecentre" (`keep`): one with no root motion whose middle MOVES as it should -- the
        # bear rising onto its hind legs (2026-11-18): re-centred, its feet slid back as its body went up
        Q = orient(P)
        Q[..., 2] -= ground
        if not keep:
            Q[..., :2] -= Q[..., :2].reshape(-1, 2).mean(0) - Ro[:, :2].mean(0)
        return Q * k
    # -- THE DOE'S WHITE SPOTS (user 2026-10-02: "add white spots to the doe")
    #    Painted on the TRIANGLES, in the rest pose, so they ride the body
    #    through every clip (spots stamped on the voxels would slide about).
    if name == 'deer_doe':
        paint_spots(place(ref), F, Frgb, withers if not isinstance(withers, tuple) else 1.8)
    # -- THE JAGUAR'S AND THE PANTHER'S COATS (see paint_cat) ---------------
    if name in ('polarbear', 'polarbear_cub'):
        paint_polar_marks(place(ref), F, Frgb)
    if name == 'turkey':
        paint_turkey_legs(place(ref), F, Frgb)
    # THE PELICAN WHITE (user 2026-11-18: "retry the pelican. it currently looks terrible" -- the scan's white plumage came
    # out a muddy beige-grey at 10 cm): every pale, unsaturated triangle a clean white with a little of its own shading;
    # the black flight feathers, the yellow-orange pouch and bill and the orange legs (saturated) are left their own, the
    # pouch and legs brightened
    if name == 'pelican_hq':
        lum = Frgb @ np.array([0.299, 0.587, 0.114])
        mx, mn = Frgb.max(1), Frgb.min(1)
        sat = (mx - mn) / np.maximum(mx, 1.0)
        plume = (sat < 0.38) & (lum > 70)
        Frgb[plume] = np.clip(np.array([244.0, 242.0, 236.0])[None, :] * (0.88 + 0.12 * np.clip(lum[plume, None] / 180.0, 0, 1)), 0, 255)
        warm = (sat >= 0.38) & (Frgb[:, 0] > Frgb[:, 2] + 40)
        Frgb[warm] = np.clip(Frgb[warm] * 1.25, 0, 255)
        dark = lum <= 70
        Frgb[dark] = np.minimum(Frgb[dark], 40.0)
        print('           pelican: %d white, %d pouch/legs, %d black' % (int(plume.sum()), int(warm.sum()), int(dark.sum())))
    if name in ('cod_wm', 'salmon_wm', 'bass_wm', 'bass_hq'):
        paint_fish(name, place(ref), F, Frgb)
    if name == 'catfish_hq':
        paint_catfish(place(ref), F, Frgb)
    if name in CAT_COLOURS:
        paint_cat(name, place(ref), F, Frgb, d, size)
    # -- THE ALLIGATOR'S GREEN AND ITS TAN BELLY (see paint_gator) -----------
    if name == 'alligator' and src != 'gator_b':
        paint_gator(place(ref), F, Frgb)
    # ...AND THE IGUANA IN THE SAME COAT, its body only (the eyes keep theirs)
    if name == 'iguana':
        body = np.array([objs[o] == 'Retopo_Iguana' for o in tobj[keep]])
        sub = Frgb[body].copy()
        paint_gator(place(ref), F[body], sub, back=IGUANA_BACK, belly_cols=IGUANA_BELLY, belly_nz=-0.15)
        Frgb[body] = sub
    # -- THE DOLPHIN: light blue, white belly (see paint_dolphin) ----------
    if name == 'dolphin':
        paint_dolphin(place(ref), F, Frgb)
    # -- THE CHICKEN'S WHITE HEN (see paint_chicken) ----------------------
    if name == 'chicken':
        paint_chicken(place(ref), F, Frgb, d)
    # ...AND THE ROOSTER'S comb, wattles, beak and legs, on his own plumage
    if name == 'rooster':
        paint_chicken(place(ref), F, Frgb, d, white_body=False)
    if name in ('mallard_drake', 'mallard_hen', 'mallard_duckling'):
        paint_mallard(place(ref), F, Frgb, d, drake=name == 'mallard_drake', duckling=name == 'mallard_duckling')
    if name == 'pig':
        paint_pig(place(ref), F, Frgb)
    if name in ('rabbit_wm', 'snowrabbit_wm'):
        paint_rabbit(place(ref), F, Frgb, d, snow=name == 'snowrabbit_wm')
    # -- EYES FOUND ON THE HEAD, for a rig with no eye bones (the chicken) ----
    # spec "eyesFromHead": [back, up] -- the eye stands `back` of the head's
    # length behind its front (the beak's tip) and `up` of its height up; each
    # eye is the few head vertices nearest that point on the head's own side,
    # in the rest pose, so it rides the head through every clip.
    eyeMarks = {}
    if specj.get('eyesFromHead') and ('mark_head' in d) and len(d['mark_head']):
        back, up = specj['eyesFromHead']
        Pr = place(ref)
        hv = d['mark_head']
        H = Pr[hv]
        y = H[:, 1].min() + back * (H[:, 1].max() - H[:, 1].min())
        z = H[:, 2].min() + up * (H[:, 2].max() - H[:, 2].min())
        for mk, xs in (('eyeL', H[:, 0].max()), ('eyeR', H[:, 0].min())):
            dd = ((H - np.array([xs, y, z])) ** 2).sum(1)
            eyeMarks[mk] = hv[np.argsort(dd)[:3]]
        print('           eyes from the head at %.0f%% back, %.0f%% up' % (back * 100, up * 100))
    # -- spec "eyesAt": [back, up] -- EYES FOUND ON THE BODY, for a scan with no rig at all (the bass, user 2026-11-18: "make
    #    the basses eye black"): `back` of the body's length behind its front (the placed rest pose faces -y) and `up` of its
    #    height; each eye the few vertices nearest that point on the body's own side, at its outer surface there
    if specj.get('eyesAt'):
        back, up = specj['eyesAt']
        Pr = place(ref)
        uv = np.unique(F)
        Q = Pr[uv]
        y0, y1, z0, z1 = Q[:, 1].min(), Q[:, 1].max(), Q[:, 2].min(), Q[:, 2].max()
        ey, ez = y0 + back * (y1 - y0), z0 + up * (z1 - z0)
        sl = (np.abs(Q[:, 1] - ey) < 0.05 * (y1 - y0)) & (np.abs(Q[:, 2] - ez) < 0.12 * (z1 - z0))
        mx = Q[:, 0].mean()
        for mk, sd in (('eyeL', 1.0), ('eyeR', -1.0)):
            S = Q[sl & (sd * (Q[:, 0] - mx) > 0)]
            xs = (S[:, 0].max() if sd > 0 else S[:, 0].min()) if len(S) else mx
            dd = ((Q - np.array([xs, ey, ez])) ** 2).sum(1)
            eyeMarks[mk] = uv[np.argsort(dd)[:3]]
        print('           eyes on the body at %.0f%% back, %.0f%% up' % (back * 100, up * 100))
    markIdx = lambda mk: eyeMarks[mk] if mk in eyeMarks else d['mark_' + mk]
    # spec "headFeatures": [{"name", "back", "up", "side": -1|0|1, "rgb", "size": [w, h]}] -- PARTS THAT RIDE THE HEAD
    # (user 2026-11-22, the rat: "the nose and ears need to be more steady... when its standing up the front of the face is
    # all pink and flat... make the ears large... like 2x2 squares"): each a point on the head (mark_head's rest-pose box:
    # `back` of its length behind its front, `up` of its height, on its left / right side or its middle) found as the few
    # head vertices nearest it, so it follows the head through every clip; each frame its voxel -- and a w x h square grown
    # outward from it (side) and upward -- takes the colour, added where the grid is empty (an ear standing off the head)
    featIdx = {}
    if specj.get('headFeatures') and ('mark_head' in d) and len(d['mark_head']):
        Pr = place(ref)
        hv = d['mark_head']
        H = Pr[hv]
        for ft in specj['headFeatures']:
            sd = ft.get('side', 0)
            fx = H[:, 0].max() if sd > 0 else H[:, 0].min() if sd < 0 else H[:, 0].mean()
            fy = H[:, 1].min() + ft['back'] * (H[:, 1].max() - H[:, 1].min())
            fz = H[:, 2].min() + ft['up'] * (H[:, 2].max() - H[:, 2].min())
            dd = ((H - np.array([fx, fy, fz])) ** 2).sum(1)
            featIdx[ft['name']] = hv[np.argsort(dd)[:3]]
        print('           head features: %s' % ', '.join(featIdx))
    hasMark = lambda mk: mk in eyeMarks or (('mark_' + mk) in d and len(d['mark_' + mk]) > 0)
    # -- spec "earTips": THE EAR TIPS STAMPED, one voxel an ear (user 2026-12-08, the WildMesh rabbits: "keep the tips of
    #    the ear ... still"): each ear's tip is the vertex of its last bone's mark farthest from the head, in the rest
    #    pose, so it rides the ear through every clip; its path is smoothed as the eyes' are, and each frame the nearest
    #    solid voxel takes the row's tip colour ("rows" -- the snow bunny's black, the tan one's darker tan)
    earTipIdx, earTipCol = {}, {}
    et = specj.get('earTips')
    if et and ('mark_head' in d) and len(d['mark_head']):
        Pr = place(ref)
        hc = Pr[d['mark_head']].mean(0)
        for mk in et['marks']:
            if ('mark_' + mk) in d and len(d['mark_' + mk]):
                ev = d['mark_' + mk]
                earTipIdx[mk] = ev[np.argsort(-((Pr[ev] - hc) ** 2).sum(1))[:3]]
        col = tuple(int(x) for x in et.get('rows', {}).get(name, et['rgb']))
        earTipCol = {mk: col for mk in earTipIdx}
        # -- spec "noseTip": THE NOSE the same way (user 2026-12-08: "can you also give the bunnies a pink nose"): its bone's
        #    vertices if weighted, else the head's foremost three (the placed rest pose faces -y)
        nt = et.get('nose')
        if nt:
            hv = d['mark_head']
            nv = d['mark_nose'] if ('mark_nose' in d and len(d['mark_nose'])) else hv
            nv = nv[np.argsort(Pr[nv][:, 1])[:3]]
            earTipIdx['nose'] = nv
            earTipCol['nose'] = tuple(int(x) for x in nt)
        print('           stamped tips: %s' % ', '.join('%s %s' % (k, earTipCol[k]) for k in earTipIdx))
    # -- ONE GRID FOR EVERY CLIP, centred on the idle body ------------------
    keepc = set(specj.get('noRecentre', []))
    allP = np.concatenate([place(fr, c in keepc) for c in clips for fr in d['clip_' + c]], 0)
    cx, cy = place(R)[:, 0].mean(), place(R)[:, 1].mean()
    # ...THE BOX'S MIDDLE for the shark: its head is dense with teeth, eye and lip
    # vertices, so the mean sat a metre forward and the grid carried 2 m of empty
    # rows past the snout (and the strip was drawn off its own centre)
    if name == 'shark':
        Rp = place(R)
        cx, cy = 0.5 * (Rp[:, 0].min() + Rp[:, 0].max()), 0.5 * (Rp[:, 1].min() + Rp[:, 1].max())
    half = np.max(np.abs(allP[:, :2] - [cx, cy]), 0) + 0.15 + 0.1 * int(specj.get('whiskers', {}).get('len', 0)) + 0.1 * int(specj.get('tailFin', {}).get('len', 0))   # (room for drawn whiskers)
    dims = (int(math.ceil(2 * half[0] / V)) | 1, int(math.ceil(2 * half[1] / V)), int(math.ceil(allP[:, 2].max() / V)) + 1)
    off = np.array([dims[0] * V * 0.5 - cx, dims[1] * V * 0.5 - cy, 0.0])
    print('           grid %s' % (dims,))
    # WHERE THE EYES ARE, in the grid's voxels, for code that places things at
    # them (the cub's tears -- Bunnies::cubCryTick): up from the feet, back from
    # the grid's front (the nose end, y = 0), out from the middle
    if all(('mark_' + e) in d and len(d['mark_' + e]) for e in ('eyeL', 'eyeR')):
        P0 = place(d['clip_' + clips[0]][0]) + off
        for e in ('eyeL', 'eyeR'):
            q = P0[d['mark_' + e]].mean(0) / V
            print('           %s at %.1f up, %.1f back from the front, %+.1f across (grid %s)' % (
                e, q[2], q[1], q[0] - dims[0] * 0.5, dims))
    # -- THE MANIFEST: timing, ground speed, body --------------------------
    # The clip plays at the artist's timing, slowed by sqrt(size) for a body
    # grown `size` times (dynamic similarity; the spec's "speedup" scales it on
    # top -- the bear's rise onto its hind legs is quickened to game time). The
    # ground speed is measured, not assumed: the median rearward speed of the
    # points of the body touching the ground, in the in-place clip -- which is
    # exactly the speed at which the game must move the animal so the planted
    # feet do not skate.
    man = {}
    for c in clips:
        cs = specj['clips'][c]
        fr = d['clip_' + c]
        n = len(fr)
        secs, first = (float(d['dur_' + c][0]), int(d['dur_' + c][1])) if ('dur_' + c) in d else (n / 16.0, n)
        # (a one-frame clip holds still: any rate will do, not n/0)
        fps = (n / secs if secs > 1e-3 else 1.0) / math.sqrt(size) * float(cs.get('speedup', 1.0))
        loop = 0
        if 'parts' in cs:
            loop = first
        elif not cs.get('loop', True):
            loop = n // 2
        speed = 0.0
        # (a clip SPED UP from another -- the alligator's charge is its crawl
        # at 2.5x -- has no ground speed of its own worth measuring; the row's
        # speed stands)
        if c in ('walk', 'run') and not cs.get('speedup'):
            vs = []
            for f in range(n):
                A = place(fr[f])
                B = place(fr[(f + 1) % n])
                # TOUCHING THE GROUND: within 10 cm of it, in the placed
                # metres. (This was 0.18 m times the scale factor -- over a
                # metre for the alligator, whose whole body then "touched" and
                # measured a ground speed of nothing.)
                g = (A[used, 2] < 0.10) & (B[used, 2] < 0.10)
                if g.any():
                    vs.extend(list(B[used][g, 1] - A[used][g, 1]))
            if vs:
                speed = float(np.median(vs)) * fps
        man[c] = {'frames': int(n), 'fps': round(float(fps), 3), 'loopFrom': int(loop),
                  'speed': round(float(max(0.0, speed)), 3)}
        # RISE / HOLD / DOWN: the hold is one still frame and the way down is
        # the artist's own -- not the rise played backwards, which sank the
        # bear through the rise's crouch before it dropped to all fours
        if ('parts_' + c) in d and len(d['parts_' + c]) == 3:
            pl = [int(v) for v in d['parts_' + c]]
            man[c]['hold'] = pl[0]
            man[c]['down'] = pl[0] + pl[1]
    Pi = place(R)
    man['body'] = {'hx': round(float(np.percentile(np.abs(Pi[:, 0] - Pi[:, 0].mean()), 97)), 3),
                   'hz': round(float((Pi[:, 1].max() - Pi[:, 1].min()) * 0.5), 3),
                   'withers': float(withers[1] if isinstance(withers, tuple) else withers), 'scale': round(float(k), 4)}
    if not PREVIEW:
        os.makedirs('%s/%s' % (LIFE, name), exist_ok=True)
        json.dump(man, open('%s/%s/clips.json' % (LIFE, name), 'w'), indent=1)
    print('           ' + ', '.join('%s %.1f fps%s' % (c, m['fps'], (' %.2f m/s' % m['speed']) if m['speed'] else '')
                                     for c, m in man.items() if c != 'body'))
    if meta_only:
        return man, dims, k
    # -- VOXELS, THEN ONE PALETTE ------------------------------------------
    per = {}
    allrgb = []
    marks = {}   # clip -> frame -> {voxel: rgb} -- see MARKS
    for c in clips:
        if only_clip and c != only_clip:
            continue
        fr = d['clip_' + c]
        # THE HEAD FEATURES' PATHS, SMOOTHED (user 2026-11-22: "try to keep the nose steady" -- the snout's point sat on voxel
        # lines and the nose hopped a voxel frame to frame): each feature's point in every frame of the clip first, then a
        # 5-frame running mean round the loop -- its voxel is taken from that
        featPath = {}
        if featIdx or specj.get('markColour') or earTipIdx:
            raw = {nm: np.array([(place(fr[ff], c in keepc) + off)[ix].mean(0) for ff in range(len(fr))]) for nm, ix in featIdx.items()}
            nF = len(fr)
            # (...and the EYES' marks the same way -- the nose held still while the eyes hopped a voxel round it)
            for mk in specj.get('markColour', {}):
                if hasMark(mk):
                    raw['eye:' + mk] = np.array([(place(fr[ff], c in keepc) + off)[markIdx(mk)].mean(0) for ff in range(len(fr))])
            for mk, ix in earTipIdx.items():
                raw['tip:' + mk] = np.array([(place(fr[ff], c in keepc) + off)[ix].mean(0) for ff in range(len(fr))])
            for nm, arr in raw.items():
                featPath[nm] = np.array([arr[[(ff + k) % nF for k in (-2, -1, 0, 1, 2)]].mean(0) for ff in range(nF)]) if nF >= 5 else arr
        out = []
        for f in range(len(fr)):
            if PREVIEW and (c != PREVIEW[0] or f != PREVIEW[1]):
                continue
            P = place(fr[f], c in keepc) + off
            cov = coverage(P, F[~sheet] if sheet.any() else F, dims)
            cen = P[F].mean(1)
            tree = cKDTree(cen)
            vox = {}
            # 12%: at 10 cm a leg is about a voxel thick and fills none of them
            # much; a higher bar left the animals standing on hooves alone
            # "legCoverage": a lower bar under the belly only. A fox's leg is
            # ~6 cm through, half a voxel, and at 12% the legs broke into
            # floating dots mid-stride; lowering it everywhere would fatten
            # the whole body by a layer.
            keepm = cov >= 0.12
            # (...AND A ROW'S OWN, for a model baked small from a parent's spec -- LEG_COVERAGE: the baby camel's legs, under a
            #  voxel through at half the camel's size, broke at the 12% bar -- user 2026-11-18: "the baby camel has missing voxels
            #  in its leg"; the camel's spec, and so the camel, untouched)
            legCov = LEG_COVERAGE.get(name, specj.get('legCoverage'))
            if legCov is not None:
                zlim = int(round(legZ / V))
                keepm[:, :, :zlim] |= cov[:, :, :zlim] >= float(legCov)
                # ...AND, FOR THOSE ROWS, THE LEGS' SKIN ITSELF under the belly: a calf's shin is far under a voxel through, and
                # no coverage bar held it whole ("the cow baby is missing voxels in its leg as well" at 0.02) -- every voxel the
                # skin passes through below the leg band's top is kept
                if name in LEG_SKIN:
                    keepm[:, :, :zlim] |= surface_mask(P, F, dims)[:, :, :zlim]
            # "surface": every voxel the SKIN passes through, everywhere -- for an
            # animal thinner than half a voxel (2026-10-05, the manta: its wings
            # are a few centimetres through, the inside vote kept the body's
            # middle and nothing of the wings)
            if specj.get('surface'):
                keepm |= surface_mask(P, F, dims)
            if specj.get('solidify'):
                # ...and where the mesh is OPEN -- the cow's head and throat, its
                # tail -- the inside vote fails however much mesh there is: the
                # SURFACE is drawn in too, in the front quarter and the last tenth
                # only (everywhere would fatten the body by a layer)
                surf = surface_mask(P, F, dims)
                y0, y1 = P[:, 1].min(), P[:, 1].max()
                yc = (np.arange(dims[1]) + 0.5) * V
                region = (yc < y0 + 0.25 * (y1 - y0)) | (yc > y1 - 0.10 * (y1 - y0))
                keepm |= surf & region[None, :, None]
                # the DEWLAP hangs under the neck as a picket of strips one or two
                # voxels apart: closed in its own plane (across y and z, not x),
                # in the front quarter only, it is one hanging flap
                # ("dewlapClose": false -- user 2026-11-18: "theres a square of pixels hanging off the neck": the closing
                #  bridged the throat's strips into a flat slab down to the belly line; off, the throat is its skin)
                from scipy.ndimage import binary_closing as _bc
                front = np.zeros_like(keepm) if specj.get('dewlapClose', True) else None
                if front is not None:
                    front[:, yc < y0 + 0.25 * (y1 - y0), :] = True
                    pad = np.pad(keepm & front, 3)
                    keepm |= _bc(pad, structure=np.ones((1, 5, 5), bool))[3:-3, 3:-3, 3:-3] & front
                keepm = solidify(keepm)
            if sheet.any():
                keepm |= surface_mask(P, F[sheet], dims)
            # "dropSpecks": n -- LOOSE BITS OFF (user 2026-11-18, the turkey: "theres also some voxels floating right here" -- its
            # chest beard, a hair tuft far under a voxel, broke into loose voxels under the body): every piece of n voxels or
            # fewer not joined to the rest (26-connected) goes
            if specj.get('dropSpecks'):
                from scipy.ndimage import label as _lab2
                lab, nlab = _lab2(keepm, structure=np.ones((3, 3, 3), bool))
                if nlab > 1:
                    sizes = np.bincount(lab.reshape(-1))
                    small = np.nonzero(sizes <= int(specj['dropSpecks']))[0]
                    small = small[small > 0]
                    if len(small):
                        keepm &= ~np.isin(lab, small)
            # "winding": w -- THE OPEN HEAD'S LEAK, cut by the generalised winding number (user 2026-11-18, the cow: "theres a
            # square of pixels hanging off the neck. we encountered this problem with the horses"): the head and throat
            # mesh is OPEN, so the parity vote counted a vertical ray through the head as inside all the way down and the
            # solidify pass closed that into a flat slab from the chin to the belly line. In the front 35%, above the leg
            # band, a voxel stays only if the mesh wraps its centre by more than w (an open mesh still wraps its own
            # inside ~1; the air under the chin ~0); one wrapped past 0.5 that the vote missed comes in.
            if specj.get('winding'):
                wcut = float(specj['winding'])
                y0, y1 = P[:, 1].min(), P[:, 1].max()
                zlim = int(round(legZ / V))
                xs, ys, zs = np.meshgrid(np.arange(dims[0]), np.arange(dims[1]), np.arange(dims[2]), indexing='ij')
                cen = (np.stack([xs, ys, zs], -1).reshape(-1, 3) + 0.5) * V
                # (the front 30% to the ground -- no legs there, only the chin's strip at the belly line -- and on to 35%
                #  above the leg band)
                sel = (cen[:, 1] < y0 + 0.30 * (y1 - y0)) | ((cen[:, 1] < y0 + 0.35 * (y1 - y0)) & (zs.reshape(-1) >= zlim))
                w = np.zeros(len(cen))
                w[sel] = winding_number(P, F, cen[sel])
                w = w.reshape(dims)
                selm = sel.reshape(dims)
                keepm = np.where(selm, (keepm & (w > wcut)) | (w > 0.5), keepm)
                # (...the front legs' skin back after the cut, for the rows baked small: the cut runs to the ground in the front
                #  30% and shaved a calf's forelegs -- its legs' skin is never the open head's leak)
                if name in LEG_SKIN:
                    keepm[:, :, :zlim] |= surface_mask(P, F, dims)[:, :, :zlim]
                # ...and what the cut left loose there (a speck under the chin) goes: pieces of 8 voxels or fewer
                from scipy.ndimage import label as _lab
                lab, nlab = _lab(keepm, structure=np.ones((3, 3, 3), bool))
                if nlab > 1:
                    sizes = np.bincount(lab.reshape(-1))
                    for li in range(1, nlab + 1):
                        if sizes[li] <= 8 and (selm & (lab == li)).any():
                            keepm[lab == li] = False
            for x, y, z in zip(*np.nonzero(keepm)):
                q = np.array([(x + 0.5) * V, (y + 0.5) * V, (z + 0.5) * V])
                _, idx = tree.query(q, k=6)
                col = Frgb[idx].mean(0)
                vox[(int(x), int(y), int(z))] = col
            # "paintShell": {"dropBumps": true} -- A LONE VOXEL OFF THE SHELL, GONE (user 2026-12-08, the tortoise: "theres also
            # one voxel on the shell that pops up when the turtle goes through its animations. remove it"): the dome's crown
            # crosses the coverage vote's line as it bobs, and one voxel stands on it in a few frames. Each frame, a voxel of
            # the shell (its nearest triangles mostly paintShell's) with nothing beside it and nothing over it, standing on one
            # below, is taken off -- the head and legs (skipped marks) are left as they are
            if shellTri is not None and specj['paintShell'].get('dropBumps'):
                bumps = []
                for (bx, by, bz) in vox:
                    if (bx, by, bz + 1) in vox or (bx, by, bz - 1) not in vox:
                        continue
                    if any((bx + ddx, by + ddy, bz) in vox for ddx, ddy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
                        continue
                    _bd, bidx = tree.query(np.array([(bx + 0.5) * V, (by + 0.5) * V, (bz + 0.5) * V]), k=6)
                    if shellTri[bidx].mean() > 0.5:
                        bumps.append((bx, by, bz))
                for bk in bumps:
                    del vox[bk]
            if PREVIEW:
                preview_png(vox, dims, F, P, tm, mats, tree)
                return None
            if src == 'gator_b':   # the untextured model's painted coat
                paint_alligator(vox)
            # MARKS (spec "markColour", user 2026-10-02: "add black eyes to this
            # recently generated fox"): a feature far under a voxel -- the fox's
            # eye is 2 cm -- never wins the coverage vote or the colour average.
            # Each frame, the voxel holding the mark's centre (or the nearest
            # solid one) takes its colour; two marks in one voxel (eyes on a
            # head two voxels wide) push the second to the nearest free solid
            # voxel on its own side.
            # ON THE SURFACE, ON ITS OWN SIDE: the nearest voxel whose
            # neighbour outward across the head (away from the marks' middle)
            # is empty -- the right eye first landed inside the head and could
            # not be seen from the right.
            taken = set()
            mcs = specj.get('markColour', {})
            # (user 2026-10-04: "remove the black eyes" -- the specs carry no eye
            # colour any more; only the panther keeps its own yellow-green eyes)
            if name in ('panther', 'panther_cub'):
                mcs = {'eyeL': (180, 176, 56), 'eyeR': (180, 176, 56)}
            if name in ('polarbear', 'polarbear_cub'):   # (black eyes on the cream -- the user's photo)
                mcs = {'eyeL': (14, 13, 13), 'eyeR': (14, 13, 13)}
            mpts = {mk: (featPath['eye:' + mk][f] if ('eye:' + mk) in featPath else P[markIdx(mk)].mean(0)) for mk in mcs if hasMark(mk)}
            midx = np.mean([p[0] for p in mpts.values()]) if mpts else 0.0
            # -- spec "eyesRow": THE TWO EYES ON ONE ROW OF THE HEAD (user
            #    2026-10-04: "keep the eyes stead on the chicken. the black voxel
            #    goes ontop of the head sometimes"). On a head two voxels wide the
            #    nearest-exposed search below wandered: side by side one frame,
            #    STACKED the next (one on the crown), on the head's top row in
            #    124 of 129 frames. Here the eyes' midpoint picks the head's row
            #    (y, z); the eyes are that row's two OUTER ends, level, one a
            #    side -- and a row with nothing over it (the top of the head)
            #    gives way to the row under it.
            if specj.get('eyesRow') and 'eyeL' in mpts and 'eyeR' in mpts:
                m = 0.5 * (mpts['eyeL'] + mpts['eyeR'])
                ky, kz = int(m[1] // V), int(m[2] // V)
                kx = int(m[0] // V)

                def run(yy, zz):
                    xs = sorted(k[0] for k in vox if k[1] == yy and k[2] == zz)
                    if not xs:
                        return []
                    # the contiguous stretch nearest the head's middle, not a wing
                    segs, cur = [], [xs[0]]
                    for x in xs[1:]:
                        if x == cur[-1] + 1:
                            cur.append(x)
                        else:
                            segs.append(cur)
                            cur = [x]
                    segs.append(cur)
                    return min(segs, key=lambda sg: min(abs(x - kx) for x in sg))
                pickrow = None
                # the first row whose BOTH ends have head over them (an end past a
                # narrower top shows black from above); else the first row at all.
                # The eyes are always the row's two ends -- a middle voxel of a
                # 3-wide head is inside it and seen from nowhere (the WildMesh fox)
                for yy, zz in ((ky, kz), (ky, kz - 1), (ky - 1, kz), (ky + 1, kz), (ky - 1, kz - 1),
                               (ky + 1, kz - 1), (ky, kz - 2), (ky, kz + 1)):
                    xs = run(yy, zz)
                    if not xs:
                        continue
                    if pickrow is None:
                        pickrow = (yy, zz, xs)
                    if (xs[0], yy, zz + 1) in vox and (xs[-1], yy, zz + 1) in vox:
                        pickrow = (yy, zz, xs)
                        break
                if pickrow:
                    yy, zz, xs = pickrow
                    marks.setdefault(c, {}).setdefault(f, {})[(xs[-1], yy, zz)] = tuple(mcs['eyeL'])
                    marks[c][f][(xs[0], yy, zz)] = tuple(mcs['eyeR'])
                    taken.update({(xs[-1], yy, zz), (xs[0], yy, zz)})
                    mpts.pop('eyeL')
                    mpts.pop('eyeR')
            keys = np.array(list(vox.keys()), np.float64) if vox else np.zeros((0, 3))
            cen = (keys + 0.5) * V
            for mk, mp in mpts.items():
                sx = 1 if mp[0] >= midx else -1
                dd = ((cen - mp) ** 2).sum(1)
                pick = None
                for j in np.argsort(dd):
                    kk = tuple(int(v) for v in keys[j])
                    if kk in taken:
                        continue
                    if pick is None:
                        pick = kk   # the fallback: nearest free, exposed or not
                    if (kk[0] + sx, kk[1], kk[2]) not in vox:
                        pick = kk
                        break
                if pick is None:
                    continue
                taken.add(pick)
                marks.setdefault(c, {}).setdefault(f, {})[pick] = tuple(mcs[mk])
            # "behindEyes": [r, g, b] -- A VOXEL JUST BEHIND EACH EYE (user 2026-12-08, the tortoise: "put a red voxel behind both
            # eyes" -- the slider's red ear patch): each frame, the solid voxel one step toward the tail from each eye (the placed
            # pose faces -y), at the eye's height -- or the one over that -- takes the colour. And on a SHELLED animal
            # (paintShell), an eye whose voxel is the shell's -- the head drawn in, its alert -- is left off, and its patch with it
            if specj.get('behindEyes') or shellTri is not None:
                mf = marks.get(c, {}).get(f, {})
                ecol = {tuple(mcs[mk]) for mk in ('eyeL', 'eyeR') if mk in mcs}
                for ek in [kk for kk, col in mf.items() if col in ecol]:
                    if shellTri is not None:
                        _ed, eidx = tree.query(np.array([(ek[0] + 0.5) * V, (ek[1] + 0.5) * V, (ek[2] + 0.5) * V]), k=6)
                        if shellTri[eidx].all():   # (all its nearest triangles the shell's: an eye by the shell's rim stays)
                            del mf[ek]
                            continue
                    if specj.get('behindEyes'):
                        # the row of voxels just behind the eye, at its height (or the one over it): its OUTER END on the eye's
                        # side -- or both ends, for one eye voxel standing for both (a head one voxel wide there), so each side
                        # shows its patch whatever the width of the neck behind
                        others = [kk for kk in mf if mf[kk] in ecol and kk != ek]
                        for zz in (ek[2], ek[2] + 1):
                            row = sorted(k3[0] for k3 in vox if k3[1] == ek[1] + 1 and k3[2] == zz)
                            if not row:
                                continue
                            if others:
                                ends = [row[-1]] if others[0][0] < ek[0] else [row[0]]
                            else:
                                ends = sorted({row[0], row[-1]})
                            for bx in ends:
                                bk = (bx, ek[1] + 1, zz)
                                if bk not in taken:
                                    taken.add(bk)
                                    mf[bk] = tuple(int(t) for t in specj['behindEyes'])
                            break
            # (THE EAR TIPS -- see earTipIdx: the nearest solid voxel to each tip's smoothed point, not one already taken)
            if earTipIdx and vox:
                for mk in earTipIdx:
                    tp = featPath['tip:' + mk][f]
                    dd = ((cen - tp) ** 2).sum(1)
                    for j in np.argsort(dd):
                        kk = tuple(int(v) for v in keys[j])
                        if kk not in taken:
                            taken.add(kk)
                            marks.setdefault(c, {}).setdefault(f, {})[kk] = earTipCol[mk]
                            break
            # (the HEAD FEATURES -- see featIdx: each frame, the feature's voxel and its square, on the head)
            fpos = {}
            for ft in specj.get('headFeatures', []):
                if ft['name'] in featIdx:
                    mp = featPath[ft['name']][f] if ft['name'] in featPath else P[featIdx[ft['name']]].mean(0)
                    fpos[ft['name']] = [int(mp[0] // V), int(mp[1] // V), int(mp[2] // V)]
            # (A PAIR STAYS APART -- user 2026-11-22: "keep the ears seperated... in some frames they touch": a side +1 and a
            #  side -1 feature on the same head -- the ears -- keep at least one empty column between their inner edges)
            lefts = [ft['name'] for ft in specj.get('headFeatures', []) if ft.get('side', 0) > 0 and ft['name'] in fpos]
            rights = [ft['name'] for ft in specj.get('headFeatures', []) if ft.get('side', 0) < 0 and ft['name'] in fpos]
            for ln, rn in zip(lefts, rights):
                gap = fpos[ln][0] - fpos[rn][0] - 1   # (empty columns between: left grows +x from its x, right -x from its)
                if gap < 1:
                    need = 1 - gap
                    fpos[ln][0] += (need + 1) // 2
                    fpos[rn][0] -= need // 2
            for ft in specj.get('headFeatures', []):
                if ft['name'] not in fpos:
                    continue
                kx, ky, kz = fpos[ft['name']]
                # "onTop": ON THE HEAD'S CROWN (user 2026-11-22: "when the mouses is standing the ear comes below the head" --
                # sitting up, the head tips back and the ear's point on it swung to the skull's back, under its top): raised to
                # the highest solid voxel round its spot (3 x 3 columns), so the ear always stands up out of the head
                if ft.get('onTop'):
                    tops = [k[2] for k in vox if abs(k[0] - kx) <= 1 and abs(k[1] - ky) <= 1 and abs(k[2] - kz) <= 4]
                    if tops:
                        kz = max(kz, max(tops))
                fw, fh = ft.get('size', [1, 1])
                sd = ft.get('side', 0)
                fcol = tuple(int(v) for v in ft['rgb'])
                for i in range(fw):
                    for j in range(fh):
                        kk = (kx + (i * sd if sd else i - (fw - 1) // 2), ky, kz + j)
                        if 0 <= kk[0] < dims[0] and 0 <= kk[1] < dims[1] and 0 <= kk[2] < dims[2] and kk not in taken:
                            marks.setdefault(c, {}).setdefault(f, {})[kk] = fcol
                            taken.add(kk)
            # "beakMark": {"mark": m, "rgb": [r, g, b]} -- A BEAK THAT STICKS OUT (user 2026-11-18: "can you add a beak to the
            # seagull" -- a 4 cm beak never wins a 10 cm voxel, and growing it shrank the bird, its length taken nose to
            # tail): each frame, the voxels at the beak's middle and at its tip (the beak vertex farthest from the body's
            # middle) are set to the colour, added where the grid was empty -- a one-or-two-voxel beak out of the head
            # "whiskers": {"rgb": [r, g, b], "len": n} -- A CATFISH'S BARBELS (user 2026-11-18: "add white whiskers"): a
            # 1 cm barbel is far under a voxel, so they are drawn as voxels -- each frame, from the mouth's two corners (the
            # outer voxels of the lowest row of the front two slices -- the nose is the grid's y = 0 end) n voxels out to
            # the side and back along the head, the last one dropping a row; and one under the chin each side
            # ...REDONE (user 2026-11-20: "redo the whiskers on the catfish... they look they are added ontop of the fish... make
            # them dynamic instead of stiff"): they were three voxels set diagonally from the mouth, the same in every frame --
            # touching the head at an edge only, so they read as stuck on, and never moving. Now each is a CURVE from the
            # mouth's corner -- out to the side and sweeping back -- walked into a FACE-CONNECTED chain of voxels (a step
            # that changes two axes is split into two), so it grows out of the head's side as one piece; and through the
            # clip it carries a WAVE travelling from the root to the tip (the swim's drag): the tips swing side to side,
            # both together, the way a barbel trails a turning head, and lift a row now and then. `len` sets the reach
            wk = specj.get('whiskers')
            if wk and vox:
                ks = np.array(list(vox.keys()))
                y0 = ks[:, 1].min()
                fr2 = ks[ks[:, 1] <= y0 + 1]
                zlo = fr2[:, 2].min()
                row = fr2[fr2[:, 2] <= zlo + 1]
                wcol = tuple(int(x) for x in wk['rgb'])
                n = int(wk.get('len', 3))
                nf = max(1, int(specj['clips'][c].get('frames', 16)))
                ph = 2.0 * np.pi * f / nf
                out_v, back_v = 0.75 * n + 0.2, 1.2 * n   # (voxels: how far out to the side, how far back, at the tip)
                for side, xe in ((-1, row[:, 0].min()), (1, row[:, 0].max())):
                    yc = int(row[row[:, 0] == xe][:, 1].min())
                    zc = int(row[row[:, 0] == xe][:, 2].min())
                    chain, prev = [], (int(xe), yc, zc)
                    for u in np.linspace(0.0, 1.0, 41):
                        sway = 0.9 * u * u * np.sin(ph - 2.4 * u)                     # the wave, root to tip
                        lift = 0.5 + 0.5 * np.sin(ph + 1.1 - 2.2 * u)
                        x = xe + 0.5 + side * (0.5 + out_v * u) + sway
                        y = yc + 0.5 + back_v * u * u + 0.4 * u
                        z = zc + 0.5 + (1.0 if 0.9 * u * lift > 0.55 else 0.0)
                        cell = (int(np.floor(x)), int(np.floor(y)), int(np.floor(z)))
                        while prev != cell:   # one axis at a time: face to face, never edge to edge
                            ax = next(i for i in range(3) if prev[i] != cell[i])
                            step = list(prev)
                            step[ax] += 1 if cell[ax] > prev[ax] else -1
                            prev = tuple(step)
                            chain.append(prev)
                    for kk in chain:
                        if not all(0 <= kk[i] < dims[i] for i in range(3)):
                            break
                        if kk not in vox:
                            marks.setdefault(c, {}).setdefault(f, {})[kk] = wcol
            # "tailFin": {"rgb": [r, g, b], "len": n} -- A FISH'S TAIL FIN AS VOXELS (user 2026-11-18: "add a tail to the
            # catfish" -- the scan's caudal fin is a sheet far thinner than a voxel and came out a stub): each frame, behind
            # the body's last slice (the grid's high-y end), n slices of fin centred on that slice's middle (so it swings
            # with the swim), widening upward like a fan -- 2 voxels tall, then 3, ...
            tf = specj.get('tailFin')
            if tf and vox:
                ks = np.array(list(vox.keys()))
                y1 = ks[:, 1].max()
                last = ks[ks[:, 1] >= y1 - 1]
                xc = int(round(last[:, 0].mean()))
                zc = int(round(last[:, 2].mean()))
                tcol = tuple(int(x) for x in tf['rgb'])
                for i in range(int(tf.get('len', 2))):
                    for z in range(zc - (i + 1) // 2, zc + 2 + i):
                        kk = (xc, int(y1) + 1 + i, z)
                        if all(0 <= kk[q] < dims[q] for q in range(3)) and kk not in vox:
                            marks.setdefault(c, {}).setdefault(f, {})[kk] = tcol
            bk = specj.get('beakMark')
            if bk and hasMark(bk['mark']) and vox:
                Bp = P[markIdx(bk['mark'])]
                body = (np.array(list(vox.keys()), np.float64) + 0.5).mean(0) * V
                tip = Bp[np.argmax(((Bp - body) ** 2).sum(1))]
                for pt in (Bp.mean(0), tip):
                    kk = tuple(int(x) for x in np.floor(pt / V))
                    if all(0 <= kk[i] < dims[i] for i in range(3)):
                        marks.setdefault(c, {}).setdefault(f, {})[kk] = tuple(int(x) for x in bk['rgb'])
            allrgb.extend(vox.values())
            out.append(vox)
        per[c] = out
    pal = kmeans(np.array(allrgb), 24)
    ptree = cKDTree(pal)
    # -- A BLACK BEAR (user: "a bear in the pine forest" -- the black bear, and
    #    its research said black). WildMesh's coat is a brown bear's; the
    #    PATTERN is kept -- the palette is ranked by brightness and laid onto a
    #    black bear's ramp, near-black fur to the tan of the muzzle, which is
    #    the lightest thing on the texture as it is on the animal.
    if src == 'bear':
        lum = pal @ np.array([0.299, 0.587, 0.114])
        rank = np.argsort(np.argsort(lum)) / max(1, len(pal) - 1)
        ramp = np.array([(14, 12, 12), (24, 21, 20), (32, 28, 26), (40, 34, 31), (52, 43, 37),
                         (96, 76, 58), (150, 118, 86)], np.float64)
        stops = np.array([0.0, 0.25, 0.5, 0.7, 0.82, 0.92, 1.0])
        pal = np.stack([np.interp(rank, stops, ramp[:, j]) for j in range(3)], 1)
    # each mark colour its OWN palette entry, after the k-means ones -- a 2-voxel
    # feature would be averaged away into the coat by the clustering
    mcols = sorted({col for cm in marks.values() for fm in cm.values() for col in fm.values()})
    if mcols:
        pal = np.concatenate([pal, np.array(mcols, np.float64)], 0)
    # -- THE GROWN FOX'S ORANGE (user 2026-10-02: "make the recently
    #    generated fox orange like the fox before it"). AnimalMesh's texture
    #    comes out a dull tan at 24 colours. Each entry is classed -- dark
    #    stockings, pale fur, the grey-brown between, the coat -- and laid by
    #    brightness rank onto mammalgen's kRedFox colours (coat, back, pale,
    #    dark), so the texture's pattern stays and only the hue is the grown
    #    one's. The tongue (a red entry) and the eye marks are left alone.
    if name in ('redfox', 'redfox_old'):
        lum = pal @ np.array([0.299, 0.587, 0.114])
        mx, mn = pal.max(1), pal.min(1)
        sat = (mx - mn) / np.maximum(mx, 1.0)
        red = (pal[:, 0] > pal[:, 1] * 1.6) & (np.abs(pal[:, 1] - pal[:, 2]) < 12)   # the tongue
        red[len(pal) - len(mcols):] = True   # ...and the marks (the eyes): never recoloured
        def ramp(sel, cols):
            ix = np.nonzero(sel)[0]
            if not len(ix):
                return
            r = np.argsort(np.argsort(lum[ix])) / max(1, len(ix) - 1)
            cols = np.array(cols, np.float64)
            st = np.linspace(0.0, 1.0, len(cols))
            for j, i in enumerate(ix):
                pal[i] = [np.interp(r[j], st, cols[:, q]) for q in range(3)]
        dark = (lum < 55) & ~red
        pale = (sat < 0.2) & (lum >= 140)
        grey = (sat < 0.3) & (lum >= 55) & (lum < 140) & ~red
        coat = ~(dark | pale | grey | red)
        ramp(dark, [(24, 18, 16), (34, 26, 22), (48, 36, 30)])
        ramp(grey, [(70, 50, 38), (120, 70, 40), (200, 190, 178)])
        ramp(pale, [(230, 222, 208), (242, 236, 224), (246, 242, 234)])
        ramp(coat, [(158, 68, 28), (170, 74, 30), (184, 82, 34), (198, 92, 40), (210, 104, 48)])
    meta = {}
    for c, frames in per.items():
        # A CLIP THAT GOT SHORTER LEAVES ITS OLD TAIL BEHIND, and the engine
        # reads NN.vox until one is missing -- the fox's graze went 48 -> 30
        # frames and played 18 stale ones. Clear the clip's frames first.
        cdir = '%s/%s/%s' % (LIFE, name, c)
        if os.path.isdir(cdir):
            for fn in os.listdir(cdir):
                if fn.endswith('.vox'):
                    os.remove(os.path.join(cdir, fn))
        for f, vox in enumerate(frames):
            q = {}
            for kk, col in vox.items():
                q[kk] = int(ptree.query(col)[1]) + 1
            for kk, col in marks.get(c, {}).get(f, {}).items():
                q[kk] = len(pal) - len(mcols) + mcols.index(col) + 1
            write_vox('%s/%s/%s/%02d.vox' % (LIFE, name, c, f), dims, q, pal)
        cs = specj['clips'][c]
        meta[c] = {'frames': len(frames), 'voxels': [len(v) for v in frames]}
    print('           %s' % ', '.join('%s %d (%d vox)' % (c, m['frames'], int(np.mean(m['voxels']))) for c, m in meta.items()))
    return meta, dims, k


def main():
    meta = '--meta' in sys.argv
    names = [a for a in sys.argv[1:] if not a.startswith('--')] or list(ANIMALS)
    for n in names:
        bake(n, meta_only=meta)


if __name__ == '__main__':
    main()
