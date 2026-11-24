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
                     place=dict(name='elk', snowline=3800, desert=0, lake=0, home=(-3000, -9471, -121), rock='redbeds')),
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
    # THE WEMINUCHE (user 2026-10-28: "restart our location to colorado ... pick the best area in colorado to use public
    # lidar" -> "we need national forests with no buildings what so ever" -> "ultimately we're going to need a
    # 100kmx100km, so pick the best section that would expand outwards nicely" -> "Weminuche core"): San Juan National
    # Forest's Weminuche Wilderness, Colorado's largest (OSM relation bounds 37.40..37.80 N, 107.79..106.79 W). Only a
    # narrow belt of it holds a 20 km square WHOLLY inside the wilderness (no road, rail or building -- the law's); the
    # best middle under lidar, 37.606 N 107.516 W (UTM 13 E 277907 N 4165078), snapped to the 5 km grid: E 280000
    # N 4165000 -- the upper Vallecito Creek country on the Needle Mountains' east side. Lidar there ~12-14 pts/m2
    # (CO_Southwest_NRCS_B2/B3_2018), the San Juan NF 2017 survey (~22) west of it the filler. Grown to 100 km round the
    # same middle it is most of the San Juans (Silverton, Lake City, Pagosa Springs, Durango's edge -- naturalized away)
    'weminuche': dict(zone=13, ce=280000, cn=4165000, dir='C:/voxelbit/source/places/weminuche', prefix='wem', km=20,
                      main=('CO_Southwest_NRCS_B2_2018', 'CO_Southwest_NRCS_B3_2018'),
                      fillers=('USGS_LPC_CO_SanJuan_NF_2017',), fill_tag='SanJuan', spawn=(0.0, 0.0),
                      place=dict(name='weminuche', snowline=3700, desert=0, lake=0, home=(-3750, 1350, 0))),   # (home: the lowest flat 100 m with 40+ trees within 4 km of the middle -- 2803 m, 96 a hectare; the middle is Mount Oso's bare summit)),
    # TRINITY LAKE (user 2026-10-28: "this isnt what I want. I want a new location" -> "Densest lidar anywhere" -> the
    # Trinity Alps -> "are we getting trinity lake?" -> "I want trinity lake to be at the center point"): Shasta-Trinity
    # NF, NW California, UTM 10. The reservoir (Clair Engle Lake, OSM/Nominatim outline: 58.7 km2, E 511-531 km,
    # N 4516-4544 km, middle E 522999 N 4528092) snapped to the 5 km grid: E 525000 N 4530000, the block E 515-535 km,
    # N 4520-4540 km -- 78% of the lake (its two ends, 28 km apart, run out of a 20 km square); Trinity Dam (E 520245
    # N 4516583) just off its south edge; the Trinity Alps Wilderness its west. Lidar over all of it:
    # CA_CarrHirzDeltaFires_1_2019 (~28 pts/m2). Built ground on its shores (Trinity Center, the marinas, Highway 3) --
    # naturalized; check the building returns. 20 km, grown later round the same middle.
    'trinity': dict(zone=10, ce=525000, cn=4530000, dir='C:/voxelbit/source/places/trinity', prefix='tri', km=20,
                    main=('CA_CarrHirzDeltaFires_1_2019',), fillers=('CA_NorthernCA_5_B22',), fill_tag='NorthernCA',
                    spawn=(0.0, 0.0),
                    # (home: the flattest well-forested ground 40-150 m off the shore nearest the middle -- the east
                    # shore, 728 m, 81 m from the water at full summer level 714 m, facing it; tri_home.py 2026-10-29)
                    place=dict(name='trinity', snowline=2600, desert=0, lake=1, home=(1882, 2952, -7))),
    # SEQUOIA NATIONAL PARK (user 2026-10-29: "is the sequoia closer to tahoe?" -> "start the new sequoia build"): 10 km
    # round Giant Forest -- General Sherman (E 343337 N 4049887), Moro Rock, Lodgepole, Tokopah Falls (UTM 11, looked up
    # 2026-10-29). CA_SierraNevada_14_B22 flies all of it. Rocks baked at 0.25 m (rock_cell) for the boulders' own shapes
    'sequoia': dict(zone=11, ce=345000, cn=4050000, dir='C:/voxelbit/source/places/sequoia', prefix='seq', km=10,
                    main=('CA_SierraNevada_',), fillers=(), fill_tag='_none_', spawn=(0.0, 0.0), rock_cell=0.25, max_chm=100,
                    place=dict(name='sequoia', snowline=3300, desert=0, lake=0, home=(-1663, 140, 0))),   # (home: 27 m south of General Sherman, E 343337 N 4049887, facing north at it)
    # YOSEMITE NATIONAL PARK (user 2026-10-29, after Sequoia: "what about doing yosemite national park?" -> "yes"): 10 km
    # from Half Dome (E 276808 N 4180644, its summit 0.6 km in from the south edge) to Tenaya Lake (E 283636 N 4189790,
    # on the north edge), Clouds Rest (E 280697 N 4182950) in the middle; UTM 11, looked up 2026-10-29. Its lidar is the
    # park's own survey, CA_YosemiteNP_2019_D19 (~0.5 GB a km2, 1 km tiles) -- on rockyweb only (tahoe100_lidar run),
    # B22 to fill any hole. No giant sequoias in it (the park's groves are outside). Rocks at 0.25 m, as Sequoia's.
    # ...50 km (user 2026-11-17: "start on the yosemite nationalpark bake. we want 50kmx50km"): middle MOVED to E 278000
    # N 4178000 -- E 253-303 N 4153-4203: the Valley, Half Dome, Tuolumne Meadows, Tioga Pass, Mt Lyell, and the Mariposa
    # Grove (giant sequoias, its middle E 270000 N 4154617) whole on the south edge; Hetch Hetchy just past the north.
    # rockyweb answered every request HTTP 429 that morning (one connection too), so the bake is the FAST MIX (user's
    # pick): the park's 1 m DEM (prd-tnm S3, from the 2019 survey) under all of it; Amazon's 2022 Sierra surveys
    # (CA_SierraNevada_11/13_B22 -- they skip the park: ~21% of the square) for crowns, shrubs and rocks where they flew;
    # Meta's canopy height (meta_canopy, calibrated on those) for the trees everywhere else. The 10 km's TNM keys kept.
    'yosemite': dict(zone=11, ce=278000, cn=4178000, dir='C:/voxelbit/source/places/yosemite', prefix='yos', km=50,
                     main=('CA_SierraNevada_11_B22', 'CA_SierraNevada_13_B22'), fillers=(), fill_tag='_none_',
                     tnm_main='CA_YosemiteNP_2019_D19', tnm_fillers=['CA_SierraNevada_B22'],
                     spawn=(3171.0, -9815.0), rock_cell=0.25, max_tall=1.6, grown_stones=True, city=True,
                     max_tree_slope=1.43, tree_min_multi=0.0, max_chm=100, ept_footprint=True,
                     place=dict(name='yosemite', snowline=3100, desert=0, lake=0, home=(3171, -9815, -149), town=1)),   # (home: OLMSTED POINT, E 281171 N 4187815, 2584 m, 2.2 deg, 97 m off the overlook, facing Half Dome 8.4 km SSW across Tenaya Canyon -- user 2026-10-29 "ok move the spawn"; was Tenaya Lake's SW shore, facing the map's edge 700 m off; scratchpad yos_home2.py. 50 km: the same point from the new middle)
    # MAROON BELLS (user 2026-10-29, Yosemite's rockyweb lidar at ~0.7 MB/s: "find me another iconic national forest using
    # amazon" -> "what about white river national forest?" -> "pursue doing a 10kmx10km"): White River NF's
    # Maroon Bells-Snowmass Wilderness, UTM 13, the block E 325-335 km N 4325-4335 km -- Maroon Lake (E 332187
    # N 4329511, 0.5 km in from the middle's NE), Crater Lake (E 329912 N 4327928), Maroon and North Maroon Peaks
    # (E 327934 N 4326516) and Pyramid Peak (E 331284 N 4326532), 1.5 km in from the south edge; Snowmass Lake 3 km off
    # the west edge. Amazon's EPT over all of it: CO_SanLuisJuanMiguel_2_2020 (~6.7 pts/m2, 90 of its 100 km2),
    # CO_WestCentral_2019 (~8.9) the filler. Rocks at 0.25 m, as Yosemite's.
    'maroon': dict(zone=13, ce=330000, cn=4330000, dir='C:/voxelbit/source/places/maroon', prefix='mar', km=10,
                   main=('CO_SanLuisJuanMiguel_2_2020',), fillers=('CO_WestCentral_2019',), fill_tag='WestCentral',
                   # (rock_cell 0.5, not Yosemite's 0.25 -- user 2026-10-29 "what about the rocks": at ~6.8 pts/m2 most 0.2-0.25 m
                   #  cells hold no return, the 3-of-8-neighbours test failed and the talus fans came out bare; still set, so
                   #  the rocks re-read the points on their own and keep the lidar shapes)
                   spawn=(0.0, 0.0), rock_cell=0.5,
                   place=dict(name='maroon', snowline=3700, desert=0, lake=0, home=(1912, 414, -126), rock='redbeds')),   # (rock: the Maroon Formation's red beds -- TraceGround's cliff faces) (home: THE POSTCARD -- Maroon Lake's north-shore meadow, E 331912 N 4329586, 12 m over the water and 120 m back from it, the lake on the left, facing the Bells between Maroon and North Maroon Peaks (E 328200 N 4326850), the line of sight clear of the ground; fitted from the 1 m DEM 2026-10-29 against the classic photograph. The lake: E 331532-332076 N 4329166-4329466, 2919.3 m)
    # CALAVERAS / STANISLAUS NF (user 2026-10-29: "I just want the single best pine forest in the us that has the best
    # data on a fast server like amazon" -> the Sierra's west-slope pine belt -> "stop and start stanislaus/calaveras"):
    # sugar pine (the world's tallest pine), ponderosa, incense cedar, white fir, and Calaveras Big Trees' two giant
    # sequoia groves -- North Grove E 735422-736451 N 4239943-4240781, South Grove E 739706-743330 N 4235838-4238214 (the
    # 2023 grove outlines, groves/groves_utm10.geojson -> burn_groves.py); the North Fork Stanislaus through the middle,
    # Dorrington and Big Trees Village inside (naturalize), Arnold 3 km off the west edge. UTM 10. Amazon's EPT
    # CA_SierraNevada_5_2022 (~29 pts/m2, polygon area) flies 100% of the 10 km; 100 km round the same middle (lon
    # -120.81..-119.71, lat 37.81..38.74) is 95% under the 2022 Sierra surveys (20-29 pts/m2; the 5% the far east crest
    # and a west sliver): the Gold Country foothills (towns -- naturalize) west, the pine belt, red fir and the granite
    # high country (Emigrant, Carson-Iceberg, Hetch Hetchy) east. max_chm 100: the sequoias and the tallest sugar pines
    # stand over lpc2trees' 60 m cut, as at Sequoia. Rocks at 0.25 m. Cliff rock the default granite.
    'calaveras': dict(zone=10, ce=740000, cn=4240000, dir='C:/voxelbit/source/places/calaveras', prefix='cal', km=10,
                      main=('CA_SierraNevada_5_2022',), fillers=('CA_SierraNevada_3_2022',), fill_tag='SierraNevada_3',
                      spawn=(0.0, 0.0), rock_cell=0.25, max_chm=100,
                      place=dict(name='calaveras', snowline=3300, desert=0, lake=0, home=(500, 2500, 90))),   # (home: provisional -- the South Grove's west end, E 740500 N 4237500, facing east into it; refit from the DEM and the lidar's crowns)
    # DESOLATION WILDERNESS (user 2026-10-29: "I want a new location ... I want to get close to lake tahoes scenery" ->
    # "I dont want lake tahoe in the map" -> "go ahead and do desolation wilderness"): Eldorado NF, the granite lake basins
    # west of Tahoe, UTM 10 -- Lake Aloha E 748606 N 4304809, Pyramid Peak E 746343 N 4303572, Mt Price E 748470
    # N 4307749, Lake of the Woods, Susie Lake, Upper Echo Lake (E 754923 N 4302899; Lower Echo's cabins 1.5 km off the
    # east edge), Horsetail Falls on the south edge, Fallen Leaf Lake's south tip in the NE corner; Lake Tahoe's nearest
    # shore 5 km past the north edge. Amazon's EPT: CA_UpperSouthAmerican_Eldorado_2019 (~43 pts/m2, polygon area) over
    # 66% of it, CA_SierraNevada_5_2022 (~29) the rest. GROWS SOUTH, never round this middle (recordings/92: a centred
    # 100 km holds all of Tahoe): E 700-800 N 4210-4310 -- Desolation, Silver and Caples Lakes, Carson Pass, the
    # Mokelumne, Calaveras Big Trees; ~5-7% unflown (its SE corner, Yosemite's north edge). Rocks at 0.25 m (dense lidar).
    'desolation': dict(zone=10, ce=750000, cn=4305000, dir='C:/voxelbit/source/places/desolation', prefix='des', km=10,
                       main=('CA_UpperSouthAmerican_Eldorado_2019',), fillers=('CA_SierraNevada_5_2022',),
                       fill_tag='SierraNevada_5', spawn=(0.0, 0.0), rock_cell=0.25,
                       place=dict(name='desolation', snowline=2800, desert=0, lake=0, home=(-970, -782, -120))),   # (home: Lake Aloha's east shore, E 749030 N 4305782, 4 m over the water and 25 m back, facing WSW across the lake with Pyramid Peak SW in clear sight -- fitted from des10's 1 m DEM 10-29)
    # BIG SUR (user 2026-11-04: "lets do a 10kmx10km of big sur california. make sure to get new data for the trees,
    # foilage, and rocks"): the Monterey coast, UTM 10, the 5 km-aligned square E 595-605 N 4020-4030 -- Bixby Creek's
    # canyon and mouth (the bridge E 598523 N 4025715 -- bare-earth ground, no deck), Rocky Creek, the Little Sur River's
    # mouth E 599683 N 4021567 and its redwood valley, the coast's cliffs and the Pacific along the west (~1/4 of it).
    # Point Sur (N 4018516) is 1.5 km past the south edge, Pico Blanco (E 606955) 2 km past the east (pyproj, 11-04).
    # Amazon's EPT: CA_FEMA_Z4_B1_2018 over 80% (polygon-checked, 500 m grid), ARRA-CA_CentralCoast-Z4_2010 the rest
    # (the shore strip); 24 of the 400 cells no survey = the sea. max_chm 100: the coast redwoods. No snow (coast, ~1 km
    # tops). Home PROVISIONAL: the Castle Rock viewpoint N of Bixby Creek (E 598411 N 4026068), facing SSW down the coast.
    'bigsur': dict(zone=10, ce=600000, cn=4025000, dir='C:/voxelbit/source/places/bigsur', prefix='bsr', km=10,
                   main=('CA_FEMA_Z4_B1_2018',), fillers=('ARRA-CA_CentralCoast-Z4_2010',), fill_tag='CentralCoast',
                   spawn=(0.0, 0.0), rock_cell=0.25, max_chm=100,
                   place=dict(name='bigsur', snowline=4000, desert=0, lake=0, home=(-1775, -900, 145))),   # (home: Bixby Creek's NORTH RIM, the bluff over the sea at 76 m (E 598225 N 4025900), facing SE: the canyon's mouth below at bearing ~120, the coast south -- fitted from bsr10's 1 m DEM 11-04; the 11-04 first guess (-1589, -1068) was 185 m up the hillside)
    # NEW YORK CITY (user 2026-11-04: "give me a 10kmx10km lidar scanned map of new york city. make the central square at
    # the center" -> Times Square, KEEP THE BUILDINGS): UTM 18, the middle ON Times Square (E 585633 N 4512388, pyproj) --
    # not 5 km-aligned, by the user's word; E 580633-590633 N 4507388-4517388: Midtown, Central Park to its north end
    # (E 588612 N 4516742), the Empire State Building (E 585628 N 4511322), Chelsea, the Village, SoHo to Tribeca (One WTC,
    # N 4507333, is 55 m past the south edge), the Hudson, Hoboken and Jersey City's shore west, Long Island City and
    # Williamsburg east. Amazon's EPT NY_NewYorkCity (4.76 G points, ~7 pts/m2) over 357 of the 400 half-km cells -- the
    # rest New Jersey (no survey on Amazon) and the rivers. city: the towns KEPT (no naturalize), the buildings stood from
    # the lidar's roofs (tools/city_buildings.py), the street and park trees NYC's own (pinegen's city kinds).
    'nyc': dict(zone=18, ce=585633, cn=4512388, dir='C:/voxelbit/source/places/nyc', prefix='nyc', km=10,
                main=('NY_NewYorkCity',), fillers=(), fill_tag='_none_', spawn=(0.0, 0.0), rock_cell=0.5, city=True,
                place=dict(name='nyc', snowline=4000, desert=0, lake=0, home=(0, 0, 29), life='songbirds', city=1)),   # (home: Times Square's middle, on the street, facing up the avenues (Manhattan's grid runs 29 deg east of north) to Duffy Square)
    # MAMMOTH LAKES -- THE DIGITAL TWIN'S FIRST PLACE, earth.bat (user 2026-11-09: "we want to create a digital twim now.
    # made of 10cm cubes" -> "restart on the terrain ... independentally of the lake tahoe map" -> a small US town, a new
    # pipeline built for streaming, "call this new version earth.bat"): the town of Mammoth Lakes, Mono County, UTM 11, a
    # 5 km block round its middle (Main St / Old Mammoth Rd, 37.6485 N 118.9721 W = E 326023 N 4168646, pyproj) snapped to
    # 500 m: E 323500-328500 N 4166000-4171000 -- the town, the Village at Mammoth (E 324891 N 4168947), Mammoth Creek,
    # the Jeffrey/lodgepole pine forest round it; Main Lodge 3 km past the west edge, Twin Lakes 1 km past the south.
    # Amazon's EPT CA_SierraNevada_13_B22 (2022) over all 100 half-km cells (polygon-checked 11-09). city=True on the TOOLS'
    # side only (the town KEPT -- no naturalize, its planted trees kept); the game's place gets 'town 1' (its built ground
    # not drawn as the woods' floor) but NOT 'city' (that would turn every Jeffrey pine into a New York street tree).
    # WASHINGTON PASS, NORTH CASCADES (user 2026-11-11: "could we do north cascades quickly?" -> the earth.bat live level
    # (220 m) -> "4x the surface area" + "run.bat has an insane amount of surface area though?" -> the run.bat pipeline,
    # "start now in background"): 5 km, UTM 10, the middle between the Washington Pass Overlook (OSM viewpoint
    # E 673712 N 5377422) and Liberty Bell (E 672928 N 5376213) -- the Overlook, the visitor centre, the Highway 20
    # hairpin, Liberty Bell and the Early Winters Spires (2380 m) all inside. Amazon's EPT WA_EasternCascades_6_2019
    # (~43 pts/m2) flies 93% of it, WA_NorthCentral_3_2021 the filler. The east slope's spruce-fir: LANDFIRE 7055/7056
    # -> treestream's Rockies table (Engelmann spruce, subalpine fir, Douglas-fir). No snow (summer: snowline over the
    # spires). Home: the Overlook's rim, facing Liberty Bell (bearing 213 = -147).
    # DIABLO LAKE, NORTH CASCADES NATIONAL PARK (user 2026-11-11, after MSFS's World Update 22 trailer: "where is this
    # water located?" -> "I want the center to be on diablo lake" -> "could you erase whats on earth.bat... and recenter
    # the map on the lake" + "keep the 10kmx10km"): UTM 10, the middle on the lake's middle (48.712, -121.105) -- Diablo
    # Dam (x -1869), Ross Dam (x 2694 z -2277), the Diablo Lake Overlook (x 609 z 289), Colonial Creek, Thunder Arm all
    # inside. Amazon's EPT has NOTHING here: the lidar is USGS TNM's WA_Western_WA_QL1_LiDAR_2016_B16 (rockyweb, 80 LAZ
    # tiles, 16.2 GB, 66% of the square -- the lake, both dams and the overlook under it; the edges ground + photo only).
    # 1 m DEM: WA Western North 2016. city=True TOOLS-side (no naturalize: the dams, Highway 20, Diablo town kept), place
    # `town 1`. Home: the Overlook's pull-off, facing west down the lake to Diablo Dam.
    'diablo': dict(zone=10, ce=639400, cn=5397200, dir='C:/voxelbit/source/places/diablo', prefix='dia', km=10,
                   main=(), tnm_main='WA_Western_WA_QL1_LiDAR_2016_B16',
                   # EVERY USEFUL SURVEY FILLS WHAT B16 DID NOT FLY (user 2026-11-20, for the 100 km: "impelement all useful
                   # and valid surveys you can" -- B16 is the valleys only, ~19% of the new ring): one filler a km, the
                   # first of these that flew it (source/places/diablo/lidar_inv100.py has where each comes from);
                   # tnm_ept: the ones whose points come from Amazon's EPT (by name prefix), clipped to their km and
                   # turned into UTM 10 LAS named FILL_* (fill_tag) so lpc2trees fills only B16's empty 1 m cells
                   tnm_fillers=['WA_CentralWildfire_D22', 'WA_NorthCentral_2021_B21', 'WA_EasternCascades_2019_B19',
                                'Glacier_Peak_WA_QL1_LiDAR', 'WA_MtBaker_2015'],
                   tnm_ept={'WA_CentralWildfire_D22': 'WA_CentralWildfire_', 'WA_NorthCentral_2021_B21': 'WA_NorthCentral_',
                            'WA_EasternCascades_2019_B19': 'WA_EasternCascades_',
                            'WA_MtBaker_2015': 'USGS_LPC_WA_MtBaker_2015'},   # (rockyweb gave ~17 KB/s a connection: days)
                   fill_tag='FILL_',
                   spawn=(609.0, 289.0), rock_cell=0.25, grown_stones=True, city=True, shrub_min_multi=0.0, rock_max_slope=3.0, max_tree_slope=1.43,
                   # (snowline 1600 since 2026-11-17 (1850 tried first: still bare tips in the renders) -- user: "make the tips of the mountains snowy. they dont seem so on washington": 2150 left 1.1% of the ground round the lake white; 1850 is the Cascades' real summer snow, ~8% there. Was 2150, user 2026-11-13 "can you snow on the peaks of the mountains" + "just like in run.bat":
                   #  the same ~3% of the map above it as Tahoe's 2,706 m line -- 2,300 m left 1.3%)
                   place=dict(name='diablo', snowline=1600, desert=0, lake=0, home=(609, 289, -90), town=1)),
    # GREAT SMOKY MOUNTAINS (user 2026-11-13: "could we do a 50kmx50km on the great smokey mountains" -> "put the smokies in
    # the same earth.bat as washington ... on a seperate level" -> "could you actually just do 10km first"): UTM 17, middle
    # E 277000 N 3943000 = the MAIN RIDGE -- the 10 km (-83.518..-83.405, 35.560..35.652) holds Clingmans Dome (x -3444
    # z 4669), Newfound Gap (3351, -512), the Chimney Tops (-1668, -3157), Alum Cave (1000, -2568); Mt LeConte is 363 m
    # past its north edge. (The first middle, 35.600 N 83.530 W, was for the 50 km: Cades Cove to Cherokee -- a 50 km
    # round THIS middle loses Cades Cove off its west edge.) ALL Amazon EPT (checked 11-13 in resources.geojson): Tennessee's Eastern B16 2016 (Del2 west, Del3 east),
    # North Carolina's Phase 5 2017 counties (Swain, Haywood, Graham, Jackson); Blount Co 2015 + TN 27-County blk1 fill.
    # (rockyweb's copies are State Plane ft -- lpc2trees refuses them -- and 429 us anyway.) Home NEWFOUND GAP (35.611 N
    # 83.425 W -> E 280351 N 3943512), facing north to LeConte. No snow: the peaks are ~2,000 m. Hardwoods: tree kinds of
    # their own (user: "build the new tree models for the smokies").
    'smokies': dict(zone=17, ce=277000, cn=3943000, dir='C:/voxelbit/source/places/smokies', prefix='smk', km=10,
                    main=('USGS_LPC_TN_Eastern_2_16_B16_Del2', 'USGS_LPC_TN_Eastern_2_16_B16_Del3', 'NC_Phase5_Swain',
                          'NC_Phase5_Haywood', 'NC_Phase5_Graham', 'NC_Phase5_Jackson'),
                    fillers=('USGS_LPC_TN_BlountCo_2015', 'USGS_LPC_TN_27County_blk1'), fill_tag='_2015_',   # (both fillers' names hold _2015_, no main one does)
                    spawn=(3351.0, -512.0), rock_cell=0.25, max_tall=1.6, grown_stones=True, city=True, max_tree_slope=1.43, tree_min_multi=0.0,
                    place=dict(name='smokies', snowline=3500, desert=0, lake=0, home=(3351, -512, 0), town=1)),
    # ROCKY MOUNTAIN NATIONAL PARK (user 2026-11-14: "can you start on the 50kmx50km of the rocky mountains. run more
    # connections in parrarelel to speed it up" -> "Rocky Mountain NP"): UTM 13, middle E 440000 N 4465000 (40.33 N
    # 105.71 W), the 50 km box -106.004..-105.411, 40.106..40.560 -- the whole park: Bear Lake (x 5119 z 2268), Longs
    # Peak (7691, 8769), Trail Ridge Road's high point (-3744, -8702), Estes Park (15714, -4755) east, Grand Lake
    # (-10001, 8926) west. Amazon EPT (resources.geojson, 11-14): CO_NWCO_2_2020 and CO_DRCOG_3_2020 both span the box
    # (QL2-ish, ~5-10 pts/m2); the Cameron Peak fire's 2021 re-flight fills what they leave (the South Platte 2013
    # lots and Grand County 2010 also meet the box -- left out: one filler tag). Home BEAR LAKE's trailhead, just off the water. Snow above 3,700 m (Longs is 4,346 m; the
    # tree line ~3,500). Towns kept (city), Tahoe's grown stones.
    'rmnp': dict(zone=13, ce=440000, cn=4465000, dir='C:/voxelbit/source/places/rmnp', prefix='rmn', km=50,
                 main=('CO_NWCO_2_2020', 'CO_DRCOG_3_2020'),
                 fillers=('CO_CameronPkFire_1_2021',), fill_tag='CameronPk',   # (one filler: lpc2trees tells it by one tag)
                 spawn=(5170.0, 2380.0), rock_cell=0.25, max_tall=1.6, grown_stones=True, city=True, max_tree_slope=1.43,
                 tree_min_multi=0.0,
                 place=dict(name='rmnp', snowline=3700, desert=0, lake=0, home=(5170, 2380, 0), town=1)),
    'wapass': dict(zone=10, ce=673400, cn=5376800, dir='C:/voxelbit/source/places/wapass', prefix='wap', km=5,
                   main=('WA_EasternCascades_6_2019',), fillers=('WA_NorthCentral_3_2021',), fill_tag='NorthCentral_3',
                   spawn=(0.0, 0.0), rock_cell=0.25,
                   # (user 2026-11-11: "we really are aiming to match the earth this time, no naturalization" -> city=True
                   #  TOOLS-SIDE, as Mammoth: the bake keeps the developed ground -- Highway 20, the car park, the visitor
                   #  centre's pad -- instead of growing forest over it; place `town 1` so the engine draws no litter there
                   #  and keeps the North Cascades' own trees, not a city's)
                   city=True,
                   place=dict(name='wapass', snowline=2600, desert=0, lake=0, home=(312, -622, -147), town=1)),
    'mammoth': dict(zone=11, ce=326000, cn=4168500, dir='C:/voxelbit/source/places/mammoth', prefix='mam', km=5,
                    main=('CA_SierraNevada_13_B22',), fillers=(), fill_tag='_none_', spawn=(0.0, 0.0), rock_cell=0.25,
                    city=True,
                    place=dict(name='mammoth', snowline=3400, desert=0, lake=0, home=(23, -146, -90), town=1)),   # (home PROVISIONAL: the town's middle, Main St at Old Mammoth Rd, facing west up the town toward Mammoth Mountain -- refit from the baked DEM)
    # YELLOWSTONE NATIONAL PARK (user 2026-10-29, after the Maroon Bells: "transition to yellow stone national park. get a
    # 10kmx10km area of a good center point for the 100km map"): the Grand Canyon of the Yellowstone, UTM 12 -- Lower
    # Falls E 539902 N 4951726, Upper Falls E 539660 N 4951080, Artist Point E 541230 N 4952012, Canyon Village
    # E 540539 N 4953640, Hayden Valley's north end on the south edge (pyproj, 2026-10-29). The park runs E 495-580 km,
    # N 4887-4986 km; 100 km round this middle (E 490-590, N 4900-5000) holds all of it but its south 13 km (Lewis and
    # Heart Lakes) -- Mammoth, the Lamar, Old Faithful, Norris, Yellowstone Lake, West Yellowstone (naturalize) -- 95% of
    # it under lidar (polygon-checked). Amazon's EPT: WY_YellowstoneNP_2_2020 flies all of the 10 km (~20+ pts/m2 est.);
    # NP_3 (the south half) the filler. Rocks at 0.25 m. Cliff faces the canyon's altered rhyolite (yellow, cream, orange).
    # ...50 km (user 2026-11-17: "I want you to start baking ... do 50kmx50km overnight. make sure to continue the use of
    # all the modern map techniques and rules" -> "wait I meant 50kmx50km for yellowstone"): the middle moved 5 km west
    # and 9 km south of the 10 km plan's (E 540000 N 4950000 -- a 50 km square on it misses Old Faithful by 1.5 km) to
    # E 535000 N 4941000: the box E 510-560 N 4916-4966, lon -110.8744..-110.2408, lat 44.3972..44.8449 -- Old Faithful
    # and the Upper Geyser Basin (x -21300 z 17700), Grand Prismatic, Madison, Norris, Gibbon Falls, the Grand Canyon of
    # the Yellowstone with both falls and Artist Point (the home), Hayden Valley, Mt Washburn, Fishing Bridge / Lake
    # Village and the lake's north-west half with West Thumb. Mammoth and the Lamar are off the north edge. Amazon's EPT
    # flies 100% of it (1 km grid, polygons -- scratch yelcov.py): YellowstoneNP_2 72%, NP_3 32%, GrandTetonNP_3_D22 9%
    # (the south edge); both fillers' names hold NP_3 and the main's does not. The Rockies' options (rmnp).
    'yellowstone': dict(zone=12, ce=535000, cn=4941000, dir='C:/voxelbit/source/places/yellowstone', prefix='yel', km=50,
                        main=('WY_YellowstoneNP_2_2020',), fillers=('WY_YellowstoneNP_3_2020', 'WY_GrandTetonNP_3_D22'),
                        fill_tag='NP_3',
                        spawn=(6230.0, -11012.0), rock_cell=0.25, max_tall=1.6, grown_stones=True, city=True,
                        max_tree_slope=1.43, tree_min_multi=0.0,
                        place=dict(name='yellowstone', snowline=3100, desert=0, lake=0, home=(6230, -11012, -102),
                                   rock='rhyolite', town=1)),   # (home: ARTIST POINT, E 541230 N 4952012, facing the Lower Falls 1.36 km WSW -- provisional, refit from the DEM)
    # THE GRAND CANYON (user 2026-10-30: "do we have good data on the grand canyon" -> its own map, "do 10km", "call it
    # canyon.bat"): the South Rim's middle, UTM 12. Amazon's EPT AZ_GrandCanyonNP_1_2019 (~15 pts/m2, polygon area) --
    # but it never flew the inner canyon WEST of the Bright Angel corridor (Plateau Point, the Tonto west of Indian
    # Garden: E ~395-399 N ~3993-4000, no other survey either), so the block is E 400-410 N 3990-4000, 99.8% under it
    # (the 0.2% a sliver at Mather's corner): Mather Point E 400124 N 3991361 (its west edge), Yaki Point E 402388
    # N 3990814, the South Kaibab Trail, the Colorado River, Phantom Ranch E 401476 N 3996171, Bright Angel Creek,
    # Zoroaster Temple E 405945 N 3997650 2174 m, Brahma Temple E 406535 N 3998915 2303 m (their summits found in gca10's
    # 1 m DEM -- the coordinates I first wrote were ~3 km off). Grand Canyon Village is
    # off its west edge. Rim 2,200 m, river ~750 m: no snow (place.py's 2706 + 110*(39.1-36.1) + 700 = 3736); the inner
    # gorge's scrub is LANDFIRE's desert types. Rock: 'strata' -- every wall and bare slope its formation's colour by
    # height (the photograph is a pale, shadowed October flight). Trees: pinyon + juniper on the rim, NO models of their
    # own yet (drawn as pines).
    'canyon': dict(zone=12, ce=405000, cn=3995000, dir='C:/voxelbit/source/places/canyon', prefix='gca', km=10,
                   main=('AZ_GrandCanyonNP_1_2019',), fillers=(), fill_tag='GrandCanyonNP_2', spawn=(0.0, 0.0),
                   rock_cell=0.25, river_only=765.0,   # (river_only: water only where it joins the Colorado -- canyon_water.py)
                   place=dict(name='canyon', snowline=3740, desert=1, lake=0, home=(-2540, 4020, 28),
                              rock='strata', life='songbirds')),   # (life: the songbirds, the chipmunk, the cobra and the green gecko alone -- and the canyon's own sound, 10-30)   # (rock: the canyon's beds by height -- TraceGround.slang canyonStrata, 10-30) (home: YAKI POINT's rim top, E 402460 N 3990980, 2214 m, level ground 25 m back from the edge, facing NNE with Zoroaster (7.4 km) and Brahma Temple lined up in clear sight over the canyon -- fitted from gca10's 1 m DEM 10-30)
    # BRYCE CANYON (user 2026-11-20: "can you start a 10kmx10km of canyon lands utah" -> "actually do bryce canyon utah"):
    # UTM 12, the middle on the BRYCE AMPHITHEATER (37.622 N 112.160 W) -- the box -112.216..-112.104, 37.576..37.668:
    # Sunrise Point (x -224 z -678), Sunset Point (-505, -93), Inspiration Point (-856, 479), Bryce Point (122, 2034), the
    # Navajo Loop / Queen's Garden down among the hoodoos, the visitor centre (-648, -2015) to the north; the rim ~2,400-
    # 2,500 m, the Paunsaugunt Plateau's ponderosa forest behind it, the Claron Formation's pink and orange hoodoos below.
    # Amazon EPT (resources.geojson, 11-20): USGS_LPC_UT_Southern_QL1_2018 over the amphitheater (QL1, ~8+ pts/m2),
    # UT_KaneCo_2019 over the whole square (the filler; the B2_2018 piece at the north edge is under it too). Home SUNSET
    # POINT, facing east into the amphitheater. No snow (the rim is far under 2706 + 110*(39.1-37.6) + 700 ~ 3570).
    'bryce': dict(zone=12, ce=397600, cn=4164500, dir='C:/voxelbit/source/places/bryce', prefix='bry', km=10,
                  main=('USGS_LPC_UT_Southern_QL1_2018_LAS_2019',), fillers=('UT_KaneCo_2019',), fill_tag='KaneCo',
                  spawn=(-505.0, -93.0), rock_cell=0.25, max_tall=1.6, grown_stones=True, city=True, max_tree_slope=1.43,
                  flat_water=True,   # (no rivers in the square: water_fix's level rule for every body -- 11-20)
                  place=dict(name='bryce', snowline=3600, desert=0, lake=0, home=(-505, -93, 90), town=1,
                             rock='hoodoos')),   # (the Claron's orange limestone -- TraceGround hoodooRock, 11-20)
    'sonoran': dict(zone=12, ce=320000, cn=3555000, dir='C:/voxelbit/source/places/sonoran', prefix='son', km=30,
                    main=('AZ_OrganPipeCactusNM_',), fillers=('AZ_PimaCo_',), fill_tag='PimaCo', spawn=(0.0, 0.0),
                    min_ndvi=0.05),
    # THE SUPERSTITION MOUNTAINS, SONORAN DESERT (user 2026-11-23: "give me Sonoran Desert again... we want mountains and
    # lots of different kinds of foliage... make the ground rocky... just do 10kmx10km", own launcher superstition.bat --
    # the references: Superstition Mountain's west face over the saguaro bajada at Lost Dutchman SP). UTM 12, middle
    # E 459000 N 3696800 (33.40975, -111.44095): lon -111.4950..-111.3870, lat 33.3644..33.4550 -- 100% under Amazon's EPT
    # AZ_MaricopaPinal_1_2020 (the survey's gap is the north-east, First Water; this square stops 500 m short of it).
    # Holds the summit (x -33 z -95), the Flatiron (x -2106 z -2110), the west-face bajada; Siphon Draw TH ~500 m north of
    # the edge, Weaver's Needle ~1 km east. Volcanic cliffs (rhyolite/dacite tuff): TraceGround's rhyolite faces
    'superstition': dict(zone=12, ce=459000, cn=3696800, dir='C:/voxelbit/source/places/superstition', prefix='sup', km=10,
                         main=('AZ_MaricopaPinal_1_2020',), fillers=(), fill_tag='_none_', spawn=(0.0, 0.0), rock_cell=0.25,
                         min_ndvi=0.05,
                         keep_planted=True,   # (tahoe_finish: no 'planted trees' drop -- it took a third of the crowns, the road cells' saguaros)
                         tree_min_multi=0.0,   # (the first bake kept 0 of ~260k tops a window: 212,682 "multi-return share < 0.10" -- a saguaro is a solid column, desert trees sparse; the steep-rock test stays)
                         place=dict(name='superstition', snowline=9000, desert=1, lake=0, home=(-4200, -1800, 90),
                                    rock='rhyolite', life='sonoran')),   # (life sonoran: the scorpion, cobra, desert gecko, camel + calf and the flies, nothing else -- place.h sonoranLife)   # (home PROVISIONAL: the bajada under the west face, facing east at the cliffs -- refit from sup10's DEM)
}

NAME = sys.argv[sys.argv.index('--place') + 1] if '--place' in sys.argv else 'tahoe'
P = PLACES[NAME]
TAHOE = NAME == 'tahoe'   # (the Tahoe-only steps: tahoe40's square kept as shipped, its patches, its lake bed)
