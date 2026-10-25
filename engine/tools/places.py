"""THE PLACES the world is built from (user 2026-10-24: "change our map plan to cover colorado, not california" ->
"begin with 50kmx50km" -> "I want a brand new dataset for colorado").

Every block tool (tahoe100_lidar, tahoe_sections, tahoe_finish, landfire_evt) reads its place from --place NAME
(default tahoe, so the Tahoe commands run as they always did):

    zone      UTM zone (north) of the place's grid -- its sections are named by their NW corner in this zone's km
    ce, cn    the world's middle (UTM metres; world x = E - ce, z = cn - N), a multiple of the 5 km section
    dir       source/places/<...>: dem/, naip/, fill10/, landfire/, trees/win_E_N (the sections), bake/
    prefix    the block files' name: bake/<prefix><km>.* -> engine/assets/dem/<prefix><km>.*
    main      the lidar survey a km is baked from wherever it flew (EPT names start with one of these)
    fillers   the surveys that fill only what main left empty (lpc2trees --fill-tag FILL_TAG)
    km        the block's default size
    spawn     world x, z the windows are baked nearest-first from
    place     the game's .vbplace keys (engine world/place.h); none = Tahoe's built-in numbers

ELK MOUNTAINS (Colorado, UTM 13) -- 20 km first (user: "can you just start with 20km so I can test, then expand upon
that"; "we need the most detailed and accurate data possible"). The middle is E 335000, N 4320000: the 20 km block
E 325000..345000, N 4310000..4330000 is the one 5 km-aligned square holding the Maroon Bells (Maroon Peak 39.0708 N
106.9892 W = E 327916 N 4326517, looked up 2026-10-24) that the 3DEP lidar covers (the USGS index's work-unit
outlines, 2026-10-24): CO_WestCentral_2019 (QL2) over most of it, CO_SanLuisJuanMiguel_2_2020 (QL2) its NE.
NEVER FLOWN BY ANYONE (no lidar in any survey, the index's only source there is the 1958 10 m DEM): the west half of the
Maroon Bells-Snowmass Wilderness (west of ~E 327000 north of N 4315000), and a 1-2 km seam between the two projects at
E 343000-345000, N 4316000-4337000 -- in this block ~16 km2 (4%) along its west and east edges. Grown to 50 km round
the same middle (E 310000..360000, N 4295000..4345000) it holds Kebler Pass (E 317738 N 4302194) and Crested Butte.
ALL ITS DATA FETCHED NEW (user: "I want a brand new dataset for colorado") -- nothing of Tahoe's or of the September
statewide DEM (C:/geo/dem/colorado) is reused.
"""
import sys

PLACES = {
    'tahoe': dict(zone=10, ce=756000, cn=4331000, dir='C:/voxelbit/source/places/tahoe100', prefix='tahoe', km=60,
                  main=('CA_SierraNevada_',), fillers=('NV_USFSR4_', 'NV_WestCentralEarthMRI_', 'USGS_LPC_NV_Reno_Carson_'),
                  fill_tag='_NV_', spawn=(-8593.0, 11585.0)),
    'colorado': dict(zone=13, ce=335000, cn=4320000, dir='C:/voxelbit/source/places/colorado', prefix='elk', km=20,
                     main=('CO_WestCentral_2019',), fillers=('CO_SanLuisJuanMiguel_2_2020',),
                     fill_tag='SanLuis', spawn=(0.0, 0.0),
                     # THE GAME'S .vbplace (engine world/place.h, written by tahoe_finish beside the block): the peaks'
                     # late-season snow above ~3,800 m (the Elks' north-face snowfields), no Great Basin desert, no lake
                     # in the middle; HOME by Maroon Lake (39.0970 N, 106.9452 W, TopoQuest -- world -3214, -9341),
                     # 250 m down its axis from the water, facing up the valley at the Bells (yaw -121)
                     place=dict(name='elk', snowline=3800, desert=0, lake=0, home=(-3000, -9471, -121))),
    # THE SONORAN DESERT, MEASURED (user 2026-10-24: "remove everything in the east side, and recreate the cactus biome
    # from v1.5" -> its real lidar): v1.5's block, the Ajo Range foothills in Organ Pipe Cactus National Monument
    # (32.045 N, 112.725 W -- engine assets/maps/sonoran.map.json at e3692b86), UTM 12; its survey
    # AZ_OrganPipeCactusNM_1_2020 (no vegetation class: lpc2trees' canopy class 1 takes it), Pima County's 2021 over the
    # strip north of it. 30 km, E 305..335 km, N 3540..3570 km -- MOVED 15 km WEST the same evening (user: "it seems like
    # there is missing data ... in the shrubbery"): the survey stops at the monument's east boundary (~E 337-344 km; the
    # Tohono O'odham Nation east of it was never flown -- E 340-350 km had ~50 thousand points a 5 km window against
    # 200-480 million), and it reaches west to ~E 303 km, so the whole east of Tahoe now lands on flown ground. Laid over Tahoe's east
    # WHOLE, its ground and its plants together (user: "I dont want the extremely flat terrain" -- tools/tahoe_desert_east.py),
    # so every cactus stands on its own wash or ridge. min_ndvi: the creosote and bursage are grey, as the sagebrush.
    'sonoran': dict(zone=12, ce=320000, cn=3555000, dir='C:/voxelbit/source/places/sonoran', prefix='son', km=30,
                    main=('AZ_OrganPipeCactusNM_',), fillers=('AZ_PimaCo_',), fill_tag='PimaCo', spawn=(0.0, 0.0),
                    min_ndvi=0.05),
}

NAME = sys.argv[sys.argv.index('--place') + 1] if '--place' in sys.argv else 'tahoe'
P = PLACES[NAME]
TAHOE = NAME == 'tahoe'   # (the Tahoe-only steps: tahoe40's square kept as shipped, its patches, its lake bed)
