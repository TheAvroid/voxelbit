# Terrain data

The `.vbdem` (elevation) and `.vbcov` (land cover) files are **not in git**. They
are derived, and they are large -- the 60 km Front Range window is 130 MB, which
is past GitHub's 100 MB per-file hard limit. They rebuild from source in minutes.

## What v2 expects by default

    rmnp50.vbdem    50 km on Rocky Mountain National Park (Options::demPath)
    rmnp50.vbcov    the land cover for it
    deception17.vbdem  the ARCTIC's island (Options::arcticDemPath)

## The puzzle and the arctic -- `deception17.vbdem`

Since 2026-09-26 the biomes are **puzzle pieces, not bands**: a warped Voronoi of
~1.2 km pieces (`VoxelTerrain::regionAt`), and wherever two different biomes meet
there is a ~80 m river. `VoxelTerrain::carveWorld` writes that into rmnp50's own
DEM and cover at load (2.5 s on 16 threads):

* **the ground picks each piece's biome**: pieces are ranked by the height of
  their middle -- top 16% arctic, next 20% pine, the middle third oak (steeper) or
  birch (gentler), the bottom third cherry or desert (flatter) -- frozen before
  anything is carved (`assignBiomesByGround`);
* **the rivers meander**: the border is pushed up to 55 + 20 m either side by two
  scales of noise (`kMeanderM`, `kMeanderFineM`), faded out where a junction hands
  one neighbour over to the next;
* **the water is one continuous sheet**: a map of the low ground (a 90 m minimum,
  a 180 m blur, never above a lightly smoothed minimum) read IN PLACE by every
  posting (`buildWaterLevels`, `waterLevelAsl`). Rivers run downhill along their
  length -- a rapid where the ground is steep, never a wall. Each arctic zone is
  pinned flat at the mean level of the ground round it and eased out over 400 m
  (`settleWaterLevels`). Terraces, per-channel centre-line levels and a shared
  lowest arctic sea were all tried first; the probe found walls up to 92 m in them;
* **the banks are beaches**: 16 m of near-flat sand at the water, then a rise of
  at most 0.3 grade over up to 220 m into the untouched ground;
* `V2_CARVE_PROBE=1` counts every step over 4 m the carve made (the islands' own
  relief excluded), lists the worst, and measures the river tilt bank to bank.
  At the time of writing: 18 steps, the worst 4.2 m; the median river falls 3.8 m
  across its width, 1 in 10 more than 12 m;
* any Colorado lake the reshaping would tilt is dried whole (279k cells);
* every **arctic** piece is Deception Island, centred on the piece.

The island source is **Copernicus GLO-30** (30 m DSM, EGM2008, the ocean written
as exactly 0.0), public on AWS:

    base=https://copernicus-dem-30m.s3.amazonaws.com
    for t in S63_00_W061 S64_00_W061; do
      curl -o cop_$t.tif $base/Copernicus_DSM_COG_10_${t}_00_DEM/Copernicus_DSM_COG_10_${t}_00_DEM.tif
    done
    engine/tools/dem2raw.exe --dir <tiles> --index --center -60.62651 -62.95705 --km 17 \
        --step-m 10.29 --out engine/assets/dem/deception17.vbdem

Centred on the island's bounding box (12.7 x 14.7 km). It is loaded at
**`VoxelTerrain::kArcticShrink` = 14:1 horizontally** so the whole island fits one
piece, at the world's own vertical scale, standing on its zone's flat sea
(`settleWaterLevels`), which the rivers ease into. There is no .vbcov:
the sea is `asl <= 0.5`, written into the cover as Water; land is Snow (bare),
and the floor is chosen by grade and distance to the sea in `arcticFloor`.

The first arctic dataset, a 6 km strip of the Danco Coast (`danco_strip.vbdem`,
cut with `engine/tools/demcrop.py`), was replaced the same day at the user's word
("I dont like the layout").

## THE COVER'S BLOCKS OVERLAP AND FADE, AND THAT MATTERS

`exportImage` caps a request at 2048 px and RESAMPLES per request, so the blocks
this fetches come back about two levels apart -- and the classifier turns two
levels into seventeen points of class change, correlated along the whole row.
Measured on the old rmnp50: **48.6% of the columns change class across row
4095/4096 against 18% at an ordinary row**, which in the game is a dead straight
shoreline running the width of the world.

Measured, fetching the same 512 m as two requests and as one:

    separate requests, across the join   39.5% of pixels change class
    ONE request, across the same join    22.5%   <- the natural variation
    a +2 DN shift on r, g, b              4.0%

So: the blocks are 2048 px but STEP 1856, every join has 192 px of ground both
blocks saw, and the pixels are cross-faded across it -- a straight
discontinuity becomes a gradient a kilometre wide, over ground that already
varies 22% row to row. Each block is also mapped onto one low-resolution
reference fetch of the whole window first, with a single `bytes.translate`
table, so the two sides start within a level of each other.

**A single coarse request was tried first and reverted**: it has no seam and
gives 24.4 m a sample, which at shrink 6 is four world metres of flat colour --
reported as "the data appears as squares that are visible".

**`front60`, `elbert40` and `cheesman30` were built with the old block code and
still carry those seams.** Rebuild them with the command above if you use one.

## THE DEM GETS THE LAST WORD ON WATER, BOTH WAYS

`naip2cov.py` runs two passes over the finished classification, and between
them they are the answer to "detect and fix the terrain artifacts". Neither is
a heuristic on colour; both ask the elevation a question the photograph cannot
answer.

**USGS hydro-flattens water.** Every posting inside a mapped water body is
written at one elevation, to the bit -- which is a thing that does not
otherwise happen in a measured surface, where even a car park wanders by
centimetres. So:

* **Flat means water.** Flood the DEM for connected regions of exactly equal
  float, keep the ones of 60 postings or more, and mark them water whatever the
  imagery said. On rmnp50: **225 bodies, 323,846 samples, 3,429 ha**, of which
  **136,367 samples** had been called something else. The largest is Lake
  Granby at 178,647 samples, and the photograph had only 75.8% of it.
* **Not flat means not water.** Flood the *water mask* into connected bodies
  and drop any body that is not anchored to hydro-flattened ground. On rmnp50:
  **336 bodies kept, 20,225 dropped (78,968 samples, 17.7% of all the water)**.
  Those were cloud shadow, wet talus and above all snow in shadow, which sits
  where deep water sits in colour space. Found by standing at 4,103 m asl --
  above every lake in Colorado -- in an ocean with waves on it.

Two things worth knowing if you touch this.

**The drain test is about DEPTH, not count.** The first cut refused any flat
region with a lower neighbour, on the reasoning that water sits in a hollow,
and it threw away every lake in the window. A reservoir's drawdown zone is
exposed lake bed, so 43% of Granby's 38,468 rim cells read *below* full pool --
by a centimetre or two. Measured across all 225 regions the worst drop on any
rim is under 5 cm, while a bench cut into a slope falls metres within one
posting. So the test is a drop threshold, and on this window it rejects nothing
at all, which is the point.

**The anchor test is anchoring, not slope.** A slope threshold eats the shore
of every real lake, because a rim cell's central difference straddles the bank.
Anchoring separates cleanly instead: the 336 kept bodies are 70-97% flat cells
each, the 20,225 dropped ones are *zero*, at a median of four samples a body.
Nothing was a close call.

## TERRACES ARE A QUANTISING ARTEFACT, SO THE QUANTISING IS DITHERED

Stepped contour rings on bare ground are not the data and not the
interpolation. Quantising any smooth ramp onto 0.1 m voxels steps a whole voxel
at a time, so a constant grade gives treads of constant width lying along the
contours: the snowfield at world (1050, 1275) is a 1.83% grade, which is a step
every 5.5 world metres, and it photographed as concentric rings.

**Smoothstep in `DemField::heightM` was tried and reverted.** Making the cell
joins C1 is a real improvement to the surface and does nothing at all to this --
built, rendered, rings unchanged -- because the quantising happens afterwards
either way. It is also slightly worse where it matters, since zero slope at
each posting puts the widest tread of all right on the sample.

`VoxelWorld::heightM` dithers instead, which is the standard answer to banding:
half a voxel of hash per column, gated on the grade so level ground and steep
ground both get nothing. Amplitude is **0.55 voxels peak to peak** and that
number was set by eye -- at a full voxel every column can flip and the slope
becomes speckle; at 0.55 only a column already near a voxel boundary moves, so
the tread stays flat and its edge frays. Every column still lands within half a
voxel of the measured surface, which is strictly closer than the terracing it
replaces.

## Could the data be better? Yes -- and the projection blocker is now gone

3DEP publishes **1 m lidar-derived bare earth** over both windows. At
`--dem-scale 6` a 10.29 m posting is 1.7 world metres, or seventeen voxels, so
everything between postings is interpolation; at **`--dem-scale 1`, which is
what Acadia and Ouachita both run, it is 103 voxels**. That is the number worth
keeping in mind: the two newest worlds are the most interpolated ones there are.

    posting     voxel columns invented between two measurements, at scale 1
    10.29 m     103
     1 m         10
     0.35 m       3.5   (QL1 lidar's own point spacing -- not a raster)
     0.1 m        1     (nothing with coverage reaches this)

**`tools/dem2raw.cpp` now reads the 1 m product.** Two things had to change and
both are done:

* **Projection.** The 1 m tiles are UTM in metres; the 1/3" tiles are geographic
  in degrees. A tile now carries its own CRS, read from the GeoTIFF key
  directory, and every lookup converts lon/lat into that tile's space first.
  Geographic and UTM are handled; anything else is refused by name.
* **Naming.** 1 m tiles are named for the project that flew them
  (`USGS_one_meter_x46y382_AR_Ouachita_B5_2016.tif`), not on a clean degree
  grid, so the directory is INDEXED BY WHAT EACH FILE SAYS IT COVERS rather
  than by a name. `--index` forces that; it is also chosen automatically when
  the name-derived tile for the window centre does not exist.

**`--step-m` sets the output posting.** Without it the tool is byte-for-byte
what it was -- verified by rebuilding `ouachita12.vbdem` and comparing.

    tools/dem2raw.exe --dir C:/geo/dem/ouachita/1m \
                      --center -93.3000 34.6600 --km 12 --step-m 1 \
                      --out assets/dem/ouachita12_1m.vbdem

### It was checked against the product it replaces, not just run

A wrong zone, a transposed tie point or a datum muddle all produce a `.vbdem`
that opens cleanly, has the right extent in its header, and is full of
plausible elevations. Nothing downstream can tell. Two checks:

* `tools/dem2raw.exe --utm-test` -- the easting on a central meridian is exactly
  500000 by construction, a round trip over CONUS zones 10-19 is under a
  millimetre, and Mount Elbert lands on its published grid reference.
* `python tools/demcmp.py a.vbdem b.vbdem` -- asks a SECOND, independently
  georeferenced product what the ground is doing at the same place. Over a 2 km
  window at Ouachita, 10.29 m against 1 m:

      mean   +0.00 m     <- no datum or tie-point offset
      rms     0.23 m     <- resolution, which is what it should be
      worst  +-2.2 m     <- on the steepest ground, where a 10 m cell averages

  A mean over a couple of metres means the datum. An rms in the tens of metres
  means the projection, not the resolution.

### Two ways a 1 m window looks empty when the data is right there

Both cost a rebuild here, and both present identically: a clean band of holes
and a bare total like `holes 52522508 samples with no data`. **`dem2raw` now
prints a per-tile sample count and the window's own lon/lat bounds**, which
turns each of these into something you can read off in one line.

**1. A TILE IS NAMED FOR ITS NORTH-WEST CORNER** -- the same convention as the
1/3" tiles, and easy to assume otherwise because the name looks like a grid
index:

    x46y385  ->  easting  459994..470006    (x names the WEST edge)
                 northing 3839994..3850006  (y names the NORTH edge)

Read `y` as the south edge and you fetch a row of tiles one step too far south.
The window loses its whole top -- 36.5% of it, and the relief comes out 116 m
instead of 339 m, which reads as a flat world rather than a missing one. The
give-away in the new report is a tile with **0 samples**:

    1m\USGS_one_meter_x46y382_AR_Ouachita_B5_2016.tif         0 samples
    1m\USGS_one_meter_x47y384_AR_Ouachita_B5_2016.tif  85213709 samples

**2. A TILE THAT COVERS A POINT IS NOT A TILE THAT HAS IT.** The 1 m product is
published per ACQUISITION LOT, and a lot's tiles are full rectangles with
nodata wherever that lot did not fly. So two lots publish tiles at the SAME
grid reference, each holding part of the ground: `AR_Ouachita_B5_2016` and
`_B6_2016` both have `x47y384`, B5's footprint stopping around northing
3837000 and B6's carrying on north. Fetch only B5 and a 2.7 km band across the
middle of the window is empty -- 25% of it.

`Mosaic::sample` therefore **falls through nodata to the next covering tile**,
so overlapping lots merge with no ordering rule and no preference, and only a
point that *every* covering tile calls nodata is a hole.

**Pick one campaign if you can.** `AR_Eastern_D23` also publishes `y385` over
this window and was not used: mixing acquisitions puts a point-density and date
seam through the middle of the world, which is the one cost of 1 m data that
the seamless 1/3" product does not have.

### What it costs

    window        posting    samples      .vbdem
    12 km         10.29 m    1166^2         5 MB
    12 km          1 m      12000^2       576 MB
    50 km          1 m      50000^2        10 GB   <- does not fit DemField

**The scale-1 worlds are the small ones, which is the whole reason this is
practical.** Acadia at 10 km and Ouachita at 12 km are 400 MB and 576 MB, which
v2 can hold beside its usual 6-9 GB. rmnp50 at 1 m is 10 GB and also needs it
least, since at shrink 6 its posting is already seventeen voxels. The
high-resolution inset idea in the note this section replaces is still the answer
for a 50 km window; it is not needed for a 12 km one.

**The cover does NOT have to match.** `CoverField` indexes by world position
through its own header, so a 1 m `.vbdem` pairs with the existing 10.29 m
`.vbcov`. They are built on the same grid by default and nothing requires it.

## THE WATERLINE IS A SIGNED CONTOUR, NOT A RASTER EDGE

A shoreline that steps in rectangles is not the class mask being read
nearest-neighbour -- `waterHere` has read an interpolated plane for a while.
It is the plane being **one-sided**. `naip2cov.py` bakes distance-to-shore as
zero on every land cell and metres offshore in the water, so across the bank it
reads 0.00 and then 35 to 90 m one cell later. Asking for the `kShoreEdgeM`
contour of that picks a level one part in fifty up a cliff, which pins the
waterline to the raster boundary -- and at a 10.29 m posting and `--dem-scale
6` that boundary is a staircase with **17-voxel treads**.

`CoverField::buildShoreField` runs the chamfer transform **both ways** at load
and stores the difference, biased by 128: negative on land, positive in water,
zero at the line. The contour is then a real crossing between two cells and can
sit anywhere inside one. Measured on Lake Granby, longest straight run of
waterline:

| shore | before | after |
| --- | --- | --- |
| south | 17.6 m | 3.0 m |
| east | 3.9 m | 1.7 m |

It is built at load rather than baked on purpose: the engine already owns the
transform (`despeckleWater` has to re-run it after it cleans the mask), it
costs **132 ms** on the 4,859^2 window, and it keeps all five baked `.vbcov`
files valid. Bumping the format would have meant a NAIP refetch for each.

On top of that the lookup position is **warped** by about 0.7 of a cell of
value noise, faded out within two cells of the line. Signing removes the steps
but leaves the raster's corners rounded over one cell, which from above still
reads as a grid; the warp decides which way the edge wanders, which is the one
thing about a coastline that does not have to be measured to be right. The
fade matters -- the same field is the bed's depth ramp, so warping it in open
water would put lumps across the bottom.

## Rebuilding

Needs the USGS 3DEP tiles at `C:/geo/dem/colorado/13arcsec_10m` (1/3 arc-second,
28 one-degree tiles covering the state; the download URL is in dem2raw.cpp).

    cd v2
    g++ -O2 -std=c++17 -o tools/dem2raw.exe tools/dem2raw.cpp -lz
    tools/dem2raw.exe --center -105.1565 39.0219 --km 60 \
                      --out assets/dem/front60.vbdem
    python tools/naip2cov.py assets/dem/front60.vbdem assets/dem/front60.vbcov

The DEM takes about five seconds. The cover pulls USGS NAIP aerial imagery over
the same window and classifies it, which takes about four minutes for 34 M
samples and needs no credentials.

## If they are missing

v2 prints `[dem] FAILED to load ...` and falls back to the procedural landform,
which still works -- `--no-dem` selects it deliberately. Nothing crashes.

## Other windows

    --center -106.4453 39.1178 --km 40    Mount Elbert, the Sawatch
    --center -105.2706 39.2028 --km 30    Cheesman Lake alone

Point v2 at one with `--dem <file> --cover <file>`.

## Acadia National Park -- `--acadia`

    acadia10.vbdem   10 km on -68.2700, 44.3550 -- Mount Desert Island's ridge:
                     Cadillac (465.6 m), Sargent, Penobscot, Eagle Lake and
                     Jordan Pond, and 7.8% open sea at the edges
    acadia10.vbcov   used for the WATER ONLY -- see below

Its tile is a different state, so it is a different download:

    mkdir -p C:/geo/dem/acadia/13arcsec_10m
    curl -L -o C:/geo/dem/acadia/13arcsec_10m/USGS_13_n45w069.tif       https://prd-tnm.s3.amazonaws.com/StagedProducts/Elevation/13/TIFF/current/n45w069/USGS_13_n45w069.tif
    tools/dem2raw.exe --dir C:/geo/dem/acadia/13arcsec_10m --prefix USGS_13                       --center -68.2700 44.3550 --km 10 --out assets/dem/acadia10.vbdem
    python tools/naip2cov.py assets/dem/acadia10.vbdem assets/dem/acadia10.vbcov

One tile covers the whole park: USGS names a tile by its NORTHWEST corner, so
`n45w069` is lat 43.998..45.002, lon -69.002..-67.998.

`--acadia` runs it at **true scale, birch-pinned, with the imagery believed
about the water and not about the ground** (`--cover-water`). The reasoning for
each is written out over the flag in `main.cpp`; the measurements behind it:

  * the stand table floors at 120 stems/ha below 1800 m, and dividing that by a
    shrink of 6 would thin the island to a seventh of a wood -- so scale 1;
  * the classifier is tuned on Colorado and calls **41.9% of the island bare
    rock at a median 64 m**, where the granite domes are all above 250 m.
    Rendered with it trusted: 2,867 trees on a lavender waste, against 9,162
    with it ignored;
  * its WATER is right, though -- 13.0% of the window, half under 3 m (the
    sea), the rest clustered at 83 m where Eagle Lake and Jordan Pond are, mean
    grade 5%. And on a DEM world the imagery is the ONLY source of water
    (`waterAt` returns kNoWater), so dropping the cover entirely costs an island
    its coast and every water animal with it.

`--cover-water` works on any window whose ground the classifier gets wrong:

    v1.exe --dem <file> --cover <file> --cover-water

and `--acadia --cover-ground` puts the classifier's ground back, which is what
the 2,867-tree render above was. Last flag wins.

## Lake Ouachita, Arkansas -- `--ouachita`

    ouachita12.vbdem  12 km on -93.3000, 34.6600 -- the Ouachita National
                      Forest north of Lake Ouachita: 339.1 m of relief
                      (173.6 .. 512.7 m asl), no holes
    ouachita12.vbcov  79.1% forest, 14.3% water, 3.6% rock, 2.9% meadow

The oak wood's own ground, the way `--acadia` is the birch's. One tile:

    mkdir -p C:/geo/dem/ouachita/13arcsec_10m
    curl -L -o C:/geo/dem/ouachita/13arcsec_10m/USGS_13_n35w094.tif https://prd-tnm.s3.amazonaws.com/StagedProducts/Elevation/13/TIFF/current/n35w094/USGS_13_n35w094.tif
    tools/dem2raw.exe --dir C:/geo/dem/ouachita/13arcsec_10m --prefix USGS_13 --center -93.3000 34.6600 --km 12 --out assets/dem/ouachita12.vbdem
    python tools/naip2cov.py assets/dem/ouachita12.vbdem assets/dem/ouachita12.vbcov

`n35w094` is named for its NORTHWEST corner, so it covers lat 33.998..35.002,
lon -94.002..-92.998.

It runs at **true scale, oak-pinned, with the imagery believed about the ground
as well as the water**. Scale 1 for the same reason Acadia takes it -- the
stand table floors at 120 stems/ha below 1800 m and this window tops out at
513 m, so a shrink of 6 would thin the wood to a seventh for nothing.

**`coverGround` stays ON here, unlike Acadia.** That flag is off on Mount
Desert Island because the Colorado-tuned classifier calls 41.9% of it bare
rock. This window is 3.6% rock, and the forest fraction going up the ridges is
77.0%, 98.4%, 99.4%, 99.5% -- the classifier has not smeared rock over the high
ground, so there is nothing to protect the terrain from.

### The same window at 1 m -- `ouachita12_1m.vbdem`

    bash C:/geo/dem/ouachita/1m/fetch.sh          # 8 tiles, ~2.9 GB
    tools/dem2raw.exe --dir C:/geo/dem/ouachita/1m \
                      --center -93.3000 34.6600 --km 12 --step-m 1 \
                      --out assets/dem/ouachita12_1m.vbdem

    12000 x 12000 samples, 549 MB, 173.6..513.0 m, relief 339.4 m, ZERO holes

Against the 10.29 m product over the whole window (`tools/demcmp.py`), 338,724
samples compared:

    mean   +0.00 m    rms 0.15 m    p05/p95 -0.20/+0.22    worst +-2.9 m

which is resolution and nothing else -- no datum offset, no projection error.
It is AR_Ouachita_B5_2016 and _B6_2016 merged; read the coverage traps above
before refetching.

**It is not what `--ouachita` loads.** That flag still points at the 10.29 m
`.vbdem`, because switching it would take the world from 5 MB of terrain to
549 MB without anyone asking. To stand in it:

    v1.exe --ouachita --dem assets/dem/ouachita12_1m.vbdem

The existing 10.29 m `ouachita12.vbcov` pairs with it unchanged -- `CoverField`
indexes by world position through its own header, so the two grids do not have
to match.

**And the roughness follows it down on its own.** `--dem-rough 1` measured over
the same window, as relief added in world metres:

    posting    rock     forest   meadow
    10.29 m    0.1488   0.0769   0.0251
     1 m       0.0263   0.0134   0.0044     <- 17.7% of the above

The design factor is `(1/10.29)^0.75` = 17.4%. Nothing was retuned to get that;
it is what the measurement leaving less unknown looks like.

### Why not the Ozarks, which is the purer oak

The first cut was the upper Buffalo River in the Boston Mountains -- 12 km on
-93.4000, 36.1000, off tile `n37w094`. On paper it wins:

| | relief | forest | water |
| --- | --- | --- | --- |
| Buffalo River | **446.4 m** | 77.7% | 0.01% (1 ha) |
| Lake Ouachita | 339.1 m | **79.1%** | **14.3%** |

It was built, and it has no water at all: one flat body, one hectare. The
Boston Mountains are an upland with no lakes, and the Buffalo is a free-flowing
river too narrow for a 10.29 m posting to hold. On a DEM world the imagery is
the only thing that makes water (`waterAt` returns `kNoWater` once a DEM is
loaded), so that window is a wood with no fish, ducks, lily pads, dragonflies
or frogs.

The species difference decides nothing, which is what settles it: the cover
only ever says forest, meadow or rock, and the trees planted in it are this
engine's own oak models. Oak-hickory versus oak-hickory-pine changes nothing
that gets drawn. So the trade is 107 m of relief against the whole water half
of the wood -- and 339 m at scale 1 is still more world relief than rmnp50 has
after its shrink of 6.

Table Rock Lake was measured too, at -93.4500 36.5800: a lake, but only 134.9 m
of relief.

### What the bed test says about it

`lakebed_test` reports FAIL on this window, at 12.53% of water on ground
steeper than 2% and 52,771 columns standing above the lake surface. Both are
the shore false positive that note in `naip2cov.py` describes: Lake Ouachita is
a drowned dendritic valley whose shoreline runs up every hollow, so an enormous
share of its water is within one posting of a steep bank, and a central
difference there reads the bank. The "islands breaking the surface" are in
large part real -- the lake has about two hundred of them.

rmnp50 passes the same test at 5.32% and Acadia fails it at 28.17%, so read
this number as a shoreline-convolution measure, not a verdict.

## Imagery from a directory instead of the service -- `--imagery-dir`

`naip2cov.py` can read a directory of georeferenced tiles and skip the whole
block/fade path above:

    python tools/naip2cov.py <in.vbdem> <out.vbcov> --imagery-dir <dir>

**Everything the fade machinery exists to hide is absent by construction.**
There is no join, because nothing was requested in pieces; no exposure drift,
because nothing was resampled; and no 2048 px cap, so the resolution is the
supplier's. The seam essay above stays because the service path stays.

**The supersample is deliberately 2x2 and not the whole cell.** At 15 cm imagery
and a 1 m posting there are 44 source pixels inside one cell. Averaging all 44
would BLUR exactly the boundaries this tool exists to find -- a shoreline is by
definition where neighbouring pixels disagree -- so four samples at the quarter
points is the compromise: a real use of the resolution, still four reads.

**Where 15 cm imagery comes from, free:**

    Maine       MEGIS GeoLibrary wide-area ortho, statewide 15 cm
    Arkansas    ADOP 6-inch statewide, 4-band RGB+NIR; 3-inch in some counties

**NOT VERIFIED AGAINST A LIVE BULK ENDPOINT.** The Arkansas bucket named in
public write-ups (`geostor-imagery`) returns NoSuchBucket, and the state's
download page now redirects to `geodata.gis.arkansas.gov`. The reader and its
test are done; the fetch for a given supplier is not, and the tiles must be
8-bit and either geographic or UTM. **State Plane is common in supplier
deliveries and is refused by name** rather than guessed at -- reproject first.

`tools/geoimg.py` is the reader; `tools/geoimg_test.py` proves it puts pixels in
the right place, by painting tiles whose content is a known function of POSITION
(a water band on a known easting, forest north of a known northing), reading
them back at independently computed lon/lat, and checking the right ground came
out. It covers raw, deflate and deflate+predictor, 3-band and 4-band, and checks
that JPEG-in-TIFF and State Plane are refused with a message that names the
problem.

## Roughness that knows what it is standing on -- `--dem-rough`

    v1.exe --ouachita --dem-rough 1

**THE PROBLEM IT SOLVES IS NOT TERRACING.** `terraceBreakM` deals with that. A
posting is the distance between two things that were MEASURED, and at scale 1
that leaves 103 voxel columns per measurement as a curve somebody chose. No
source with coverage reaches 0.1 m -- the best lidar in the country is ~0.35 m
between returns -- so the bottom of the scale is either synthesised or it is a
smooth ramp. It is currently a smooth ramp.

**AND IT IS NOT THE NOISE THAT WAS REMOVED.** `--dem-detail` is one amplitude
over the whole world and is off because of "remove that noise from all terrain":
the same speckle on a talus slope and on a flat sand bank. Three rules make this
a different thing rather than a quieter version of the same one:

1. **Per class.** Rock is rough, meadow is nearly flat, **water is exactly
   zero**, and the amplitude fades to nothing within 8 m of a waterline --
   the beach is where the complaint came from.
2. **It shrinks as the data improves.** Relief below wavelength L goes as L^H
   with H about 0.75, so the table is quoted at the 10.29 m posting and scaled
   by `(posting/10.29)^0.75`. **A 1 m source invents 17% of what a 10.29 m one
   does, with no constant retuned.**
3. **Real metres, divided by the shrink**, so `--dem-scale` changes what it
   means on the ground and not how big it looks.

Measured over Ouachita at scale 1, `--dem-rough 1`, as relief added in world
metres (`build/dem_rough_test.exe`):

    rock     0.1488 rms     forest  0.0769     meadow 0.0251
    snow     0.0160         water   0.0000  (exactly)

    distance from the waterline   0-2 m  0.0015   <- 2.9% of the plateau
                                  2-4 m  0.0084
                                  4-8 m  0.0357
                                 8-16 m  0.0556
                                16-64 m  0.0508   <- the plateau

**IT IS OFF BY DEFAULT** (`--dem-rough 0`), because every world so far was tuned
without it and none of them should move under anyone. The test's first claim is
that off is off, over 176,400 columns, bit-identical.

### The bug this test caught on its first run

`CoverField::shoreDistance` is **signed** -- negative on land, positive in
water, zero at the line. Read as a distance it makes every land column -127,
and through a `t*t` fade that is a gain of **252**, not a fade to nothing:
35.96 m rms on rock against an expected 0.15, and 100 m of invented relief on a
hillside. A screenshot would have shown "the terrain looks wrong" with no way to
say why. Anything reading that field wants its MAGNITUDE.

### What would make the table honest

The amplitudes are terrain intuition, not a fit -- there is no high-resolution
exemplar in the tree to fit against. The honest version is one patch of real
3-5 cm ground per class (UAV SfM, from OpenTopography's community datasets) with
its roughness spectrum measured and the table set from it. That is the one job
UAV photogrammetry is actually right for here: as a statistical exemplar, not as
coverage -- it cannot see through a canopy and it fails on water, and every
world here is forest and lake.

## lauterbrunnen.vbdem / .vbcov / .vbtrees -- the Swiss Alps at 0.5 m (`--lauterbrunnen`, 2026-09-26)

A 4 x 4 km block of the Lauterbrunnen valley -- LV95 kilometre tiles E 2633-2636,
N 1156-1159: the valley floor (786-857 m), the Muerren shelf 800 m above it, and the
limestone walls between (to 2592 m). 8000 x 8000 samples at 0.5 m, TRUE scale and
height. swisstopo open government data, free with attribution "(c) swisstopo":

  * swissALTI3D 0.5 m bare-ground DTM (2025): GeoTIFF float32, LZW, ~19 MB a km
  * SWISSIMAGE 10 cm orthophoto (2024): JPEG-in-TIFF, ~40 MB a km
  * swissSURFACE3D classified lidar (2022): LAS 1.2 zipped, ~15 pts/m2, ~170 MB a km

Sources in C:/voxelbit/source/swiss/lauterbrunnen/ (~3.6 GB). Rebuild:

    python tools/swissfetch.py C:/voxelbit/source/swiss/lauterbrunnen 2633 2637 1156 1160
    python tools/swissimg.py   C:/voxelbit/source/swiss/lauterbrunnen/image C:/voxelbit/source/swiss/lauterbrunnen/img05
    g++ -std=c++20 -O2 tools/swiss2raw.cpp -o tools/swiss2raw.exe -lz
    L=C:/voxelbit/source/swiss/lauterbrunnen
    tools/swiss2raw.exe $L/alti $L/img05 $L/las 2633 2637 1156 1160 assets/dem/lauterbrunnen

swissfetch reads the STAC catalogue at data.geo.admin.ch and takes each tile's newest
year. swissimg splices each internal JPEG tile with the shared tables and decodes them
through ffmpeg (nothing else here reads JPEG), then area-averages 10 cm to 0.5 m.
swiss2raw streams the LAS straight out of the zips through zlib, and writes:

  * .vbdem -- the DTM mosaic, no resampling (the tiles share one lattice)
  * .vbcov -- Forest where lidar vegetation stands >= 3 m (capped at 60 m: a shrub on a
    cliff face measured against the wall's foot came out 341 m tall), Water from
    class 9, Snow bright+grey, Rock steeper than 50 deg or grey-not-green, Meadow
    otherwise; ramp = 10 k-means colours of the rock
  * .vbtrees -- one entry per crown (local maxima of the canopy height model):
    138,559 in the block. The engine plants THESE instead of its invented stand,
    each with the pine model nearest its height (VoxelTerrain::LidarTree).

It prints a check: Muerren station reads 1637.3 m against 1639 m real.

## rocky.vbdem / .vbcov -- the Earth through Rocky (`--rocky`, the run.bat default, 2026-09-26)

Rocky (github.com/pelicanmapping/rocky, checked out at C:/Users/mrwbh/rocky) maps the
Earth: a MAP is a stack of elevation and imagery layers (TMS, WMTS, GeoTIFF/VRT via
GDAL, MBTiles...), and it samples them in any projection PROJ knows. The engine
never includes a Rocky header: tools/rockybridge/rockybridge.dll wraps it in a C API
(rockybridge.h) that answers heights and colours on a transverse Mercator centred
on a chosen lat/lon (x east, z south, true metres), layers stacked top first so the
finest source wins where it exists.

    assets/maps/earth.map.json   ReadyMap 90 m elevation + 15 m imagery (global, free,
                                 "ReadyMap data courtesy of Pelican Mapping"), with the
                                 Lauterbrunnen swissALTI3D / SWISSIMAGE VRTs over them
                                 (tools/swissvrt.py builds those from the swiss tiles)

Build Rocky with ITS scripts, from its repo root, with vcpkg's own CMake first on PATH
(MSYS2's cmake has no Visual Studio generator and silently caches Ninja):

    set PATH=C:\vcpkg\downloads\tools\cmake-4.4.2-windows\cmake-4.4.2-windows-x86_64\bin;%PATH%
    cd /d C:\Users\mrwbh\rocky && build\configure.bat && build\build.bat
    C:\voxelbit\engine\tools\rockybridge\build.bat
    tools\rockybridge\rocky2vb.bat assets\maps\earth.map.json 46.572358 7.895185 4000 0.5 assets\dem\rocky

Any place on Earth is the same command with another lat/lon (and a map with finer
layers where they exist -- OpenTopography GeoTIFFs drop in as GDALElevation layers).
Checked: Muerren station 1637.3 m through Rocky, identical to swiss2raw's.

THREE THINGS ROCKY'S CORE NEEDS THAT ITS RENDERER NORMALLY SUPPLIES (all in
rockybridge.cpp): a map FILE wraps the map in {"map":...} and Map::from_json wants
the inner object; downloaded tiles need a decoder (Services.readImageFromStream --
installed from GDAL_detail::readImage); and that decoder returns rows top-first
while a Rocky image's row 0 is SOUTH, so each tile is flipped (unflipped, every
ReadyMap tile was upside down in place). Also: ElevationSession::clampRange fails
the WHOLE range at the first point with no data, and seeding z with NO_DATA sent
datum-shifted layers (CH1903+) sixty kilometres off -- z starts at 0 and blocks
that straddle a layer's edge are redone point by point.

## tahoe.vbdem / .vbcov -- a true pine forest (`--tahoe`, the run.bat default, 2026-09-26)

6 x 6 km centred on 38.948 N, 120.127 W at 1 m, true scale: Emerald Bay's west shore,
the Velma / Eagle / Granite lakes and tarns, Maggies Peaks, 1,898-2,838 m. Public
domain sources (USGS 3DEP 1 m lidar DEM, USDA NAIP 2022 0.6 m), mapped through Rocky:

    python tools/usfetch.py C:/voxelbit/source/tahoe -120.165 38.920 -120.090 38.976
    tools\rockybridge\rocky2vb.bat assets\maps\tahoe.map.json 38.948 -120.127 6000 1.0 assets\dem\tahoe

usfetch takes the newest 3DEP project per 10 km tile from The National Map's product
API and the newest NAIP year from Planetary Computer (anonymous SAS token). The
lakes come from the lidar: 3DEP DEMs are hydro-flattened, so rocky2vb calls a
dead-flat 5x5 patch that the photo sees dark water (5.9% of the block).

## forest.vbdem / .vbcov -- the pine AND a real birch forest (`--tahoe`, 2026-09-26)

The birch biome is a second real place joined west of Tahoe: 5 x 6 km of the
Boundary Waters lake country near Ely, Minnesota (centre 47.9483 N, 91.5368 W),
chosen out of a 10 x 9 km lidar scan for the most water pockets with little water
on the seam (15.5% water; pickblock scored windows by lake count). USGS 3DEP 1 m
(MN_RainyLake 2020) + NAIP 2021 at 0.6 m (2023 is 0.3 m and 1.6 GB a tile).

    python tools/usfetch.py C:/voxelbit/source/bwca -91.58 47.92 -91.44 48.00            (DEM)
    python tools/usfetch.py C:/voxelbit/source/bwca -91.5703 47.9214 -91.5033 47.9752 --naip-year 2021 --no-dem
    set RB_FOREST=smooth    (PowerShell: $env:RB_FOREST='smooth' -- NOT `set X=y &&`, which keeps a trailing space)
    tools\rockybridge\rocky2vb.bat assets\maps\bwca.map.json 47.9483 -91.5368 5000x6000 1.0 assets\dem\bwca
    g++ -std=c++20 -O2 tools/vbjoin.cpp -o tools/vbjoin.exe
    tools/vbjoin.exe assets/dem/bwca assets/dem/tahoe 1000 assets/dem/forest

RB_FOREST=smooth classifies forest on a ~9 m blur against the block's own brightness
(the default per-pixel rule, tuned on Sierra conifer shade, called Minnesota's sunlit
broadleaf canopy meadow: 16% forest -> 64.5% with it). vbjoin raises the west block by
one constant (here 2,044 m, keeping every lake flat), bends the last 1 km onto the
east block's edge row by row, and turns water inside that strip into meadow. The seam
is at world x -500 (--tahoe sets birchRegion/birchSeamX); Tahoe's coordinates are
+2500 in the joined world.

### ...now Kebler Pass, Colorado (the Boundary Waters proved too flat)

The Boundary Waters are Canadian Shield: 120 m of relief ("the aspen forest seems alot
less mountainy"). The birch region is now Kebler Pass / the Ruby Range, Colorado --
one of North America's largest aspen stands -- 5 x 6 km centred 38.8936 N, 107.0948 W,
2,888-3,939 m (1,050 m of relief), Irwin Lake and 17 ponds and tarns (0.9% water):

    python tools/usfetch.py C:/voxelbit/source/kebler -107.24 38.82 -107.04 38.93 --naip-year 2021
    $env:RB_FOREST='smooth'
    tools\rockybridge\rocky2vb.bat assets\maps\kebler.map.json 38.8936 -107.0948 5000x6000 1.0 assets\dem\kebler
    tools/vbjoin.exe assets/dem/kebler assets/dem/tahoe 1000 assets/dem/forest

(usfetch now keeps the LARGEST file per 10 km tile before the newest: a 2026 project
here clips one tile's corner with a 14 MB fragment.) bwca.* is kept for a lake-country
region: rejoin it instead of kebler.

### ...and back to the Boundary Waters (2026-09-27)

The user asked for the flat lake country again ("it was more flat with alot of
water"). forest.* is the bwca join once more, with the seam fix in place:

    tools/vbjoin.exe assets/dem/bwca assets/dem/tahoe 1000 assets/dem/forest

kebler.* stays on disk; the same line with `kebler` in place of `bwca` restores it.

## forest.vbtrees -- Tahoe's REAL trees from the 3DEP point cloud (2026-09-27)

370,866 crowns in the Tahoe block (joined x 5000..11000), one per local maximum of a
lidar canopy height model, in the same "VBTREE1" format swiss2raw writes. Source:
USGS 3DEP LPC **CA_SierraNevada_B22** (work unit CA_SierraNevada_5_2022, flown
2022-06-02..08-20) -- the SAME project as the 1 m DEM tiles under tahoe.vbdem, so
ground and canopy agree. 61 one-km LAZ tiles, 6.85 GB, 1.46 G points; 22.2 returns
/ 16.9 first returns a m2 in the block. NAD83(2011) / UTM 10N + NAVD88 (GEOID18).
Classes are only 1 (everything not ground: trees, shrubs, rock faces, roofs), 2, 9.

    python tools/lpcfetch.py C:/voxelbit/source/tahoe/lpc -120.1628 38.9201 -120.0912 38.9759 CA_SierraNevada_B22 --jobs 32
    g++ -std=c++20 -O2 -pthread tools/lpc2trees.cpp -o tools/lpc2trees.exe
    L=C:/voxelbit/source/tahoe/lpc; D=C:/voxelbit/source/tahoe/dem
    tools/lpc2trees.exe $L/laz assets/dem/tahoe 38.948 -120.127 6000 assets/dem/forest.vbtrees \
        --join-dx 5000 --joined assets/dem/forest --shift 0.45 -0.05 --work $L --csv $L/tahoe_trees.csv \
        --dem-tif $D/USGS_1M_10_x74y432_CA_SierraNevada_B22.tif --dem-tif $D/USGS_1M_10_x75y432_CA_SierraNevada_B22.tif

rockyweb.usgs.gov throttles EACH CONNECTION to ~155 KB/s (one connection: 12 hours),
hence --jobs; this project's LAZ are not on the prd-tnm S3 bucket. lpc2trees
decompresses each tile with laz2las.exe into $L/las_tmp and deletes it once read
(~2 min for all 61 on 8 threads), and caches the rasters in $L/lpc2trees.cache (1 GB)
so `--reuse` re-detects without the LAZ. It checks the join holds tahoe's heights
unmodified at column +5000, and writes x + 5000 (--join-dx); $L/tahoe_trees.csv has
every tree with UTM, lon/lat, block and joined x, height, crown, ground, the
multi-return share, cover class and slope.

THE PROJECTION IS rocky2vb's OWN: +proj=tmerc +lat_0=38.948 +lon_0=-120.127 +k=1 on
WGS84, x east / z south of the NW corner; NAD83(2011) taken as WGS84. Verified
before writing, against 823k ground returns:

  * vs the source GeoTIFFs in UTM (--dem-tif, no reprojection): median |dz| 0.03 m,
    best shift 0 -- the data and the UTM series are exact (the series also matches
    rocky2vb's PROJ corner to 0.03 mm and PDAL's tile corners to 1 mm).
  * vs tahoe.vbdem unshifted: median 0.118 m, p90 0.438 m, and least squares says
    the block sits 0.45 m EAST of the true position (+0.5 over the x74 GeoTIFF,
    +0.2-0.4 over x75): Rocky's own resampling of the GeoTIFFs, not the projection.
  * with --shift 0.45 -0.05 (trees go where the ENGINE's ground has them): median
    0.088 m, p90 0.321 m, residual shift 0. It refuses to write past 0.5 m of either.

THE TREES: canopy top = highest class-1 return a 0.5 m cell, minus the .vbdem
(bilinear) -- heights are over the ground the tree will stand on in the game; over
60 m is a cliff artefact (65 cells). 3x3 smooth, tops = local maxima >= 2 m in a
circular window of radius 0.8 + 0.12 h (Popescu & Wynne's variable window; their
CW = 2.51 + 0.009 h^2 is too wide for Sierra fir/lodgepole past 20 m). Height = raw
max within 0.5 m; crown = mean of 16 rays to half height or the saddle into the next
crown. HARD SURFACES ARE CLASS 1 TOO, so a top must let pulses through: multi-return
share >= 0.10 anywhere and >= 0.20 on Rock cover or slope > 0.6 (tops under 0.2 were
57-68% on rock at a median slope of 1.3-1.5 -- cliff steps). That dropped 77k of
448k tops (21k of them >= 4 m); 619 on water.

What came out: heights p10 3.3, p50 9.2, p90 25.2, p99 38.1, max 59.9 m (299,240 at
>= 4 m, the engine's shrub cut); crown radius p50 1.5, p90 3.2 m. 135 a hectare of
forested ground (20 m cells with >= 10% canopy), 144 / 141 / 130 / 125 / 188 by the
1900 / 2100 / 2300 / 2500 / 2700 m bands; 28.5% canopy cover. No seam at tile edges.
Lakes the .vbcov misses show up as the only "gaps" (no returns on hydro-flattened
water, up to 46% of a 100 m square at 2521 m); no trees are found there.

## ...and the Boundary Waters' REAL trees (2026-09-27)

forest.vbtrees now holds BOTH blocks: Tahoe's 370,866 (kept alone in
forest_tahoe.vbtrees) + 508,941 Boundary Waters crowns = 879,807. Source: USGS 3DEP
LPC **MN_RainyLake_2020_B20**, the same project as bwca's 1 m DEM; 42 one-km tiles,
4.2 GB in C:/voxelbit/source/bwca/lpc. QL2 and LEAF-OFF (flown 2021-04-30): 1.4
returns / 0.9 first returns a m2, so the canopy raster is 1 m (--cell 1), not 0.5.
The WKT lives in an EVLR at the END of each .laz (laz2las drops it) -- lpc2trees now
reads it from the .laz, and takes the UTM zone from LON0 (15 here, 10 at Tahoe).

    python tools/lpcfetch.py C:/voxelbit/source/bwca/lpc -91.5703 47.9214 -91.5033 47.9752 MN_RainyLake --jobs 32
    L=C:/voxelbit/source/bwca/lpc; D=C:/voxelbit/source/bwca/dem
    tools/lpc2trees.exe $L/laz assets/dem/bwca 47.9483 -91.5368 5000x6000 $L/bwca.vbtrees --work $L \
        --shift 0.6 0.05 --cell 1 --csv $L/bwca_trees.csv --dem-tif $D/USGS_1M_15_x60y531_MN_RainyLake_2020_B20.tif ...
    python tools/vbtrees_merge.py assets/dem/forest.vbtrees assets/dem/forest_tahoe.vbtrees $L/bwca.vbtrees

Verified: vs the GeoTIFFs median |dz| 0.023 m, shift 0 (exact); bwca.vbdem sits 0.5-0.6 m
EAST (Rocky's resampling, as at Tahoe) -> --shift 0.6 0.05 gives 0.041 m median in every
2 km sub-block. No join check (--joined): vbjoin raises this block 2,044 m, and heights
are over the block's own ground anyway; x is the block's own (join-dx 0).
Trees: 200 a hectare, 67.9% canopy; heights p10 7.6, p50 12.5, p90 18.5, p99 23.5, max
35.3 m (regrowth since the 1999 blowdown and the 2006-2011 fires) -- birchgen's 48
heights are pitched to this. In the birch wood each takes aspen/paper by grove, then the
nearest height (ChunkMesher::birchNearest).

## forest.vbveg -- which SPECIES, from LANDFIRE (2026-09-27)

The vegetation-type map the tree scatter takes species from instead of an
elevation roll. Source: **LANDFIRE Existing Vegetation Type (EVT), 30 m** --
**LF 2025** at Tahoe, **LF 2024** in Minnesota (LF 2025 is released by GeoArea
through 2026 and the North Central one, Minnesota's, is not out until November;
the tool falls back a year when a block comes back nodata). Public domain,
USGS/USFS; no account, no GUI, no GDAL:

    python tools/evt2veg.py C:/voxelbit/source/landfire assets/dem/forest.vbveg

It pulls each block (+600 m) from the ArcGIS ImageServer at
`lfps.usgs.gov/arcgis/rest/services/Landfire_LF{YEAR}/LF{YEAR}_EVT_CONUS/ImageServer/exportImage`
in the product's own EPSG:5070 with the bbox snapped to its 30 m lattice (edges
at 15 mod 30), so the server's "resampling" is the identity -- checked: 40 of 40
class-boundary pixels match the service's own `identify`. The attribute table is
`https://www.landfire.gov/sites/default/files/CSV/LF2025/LF2025_EVT.csv` (2024:
`.../CSV/2024/LF2024_EVT.csv`). The exact exportImage URLs are saved beside each
.tif as `.url`. Runs in ~3 s with the downloads cached.

**The frame is the join's own**: each block's rocky2vb tmerc (x east, z south),
world x = tm_x - 3000 (bwca) / + 2500 (tahoe), world z = -tm_y. Checked against the
lon/lat lpc2trees wrote for every crown (agrees to the 0.45/0.6 m --shift it
applied). The Albers matches the service's GeometryServer to ~1 m (NAD83 taken as
WGS84).

**LANDFIRE's water sits 30 m W, 10 m N of the lidar's at Tahoe**, so that block
reads the raster at (x - 30, z - 10) (`SHIFT` in the tool, `--shift NAME DX DZ`).
Measured by `tests/veg_probe.cpp`: LANDFIRE Open Water against the .vbcov water
(hydro-flattened lidar lakes), IoU over +-90 m shifts --

    Tahoe whole side     0.800 at (0,0)  ->  0.860 at (-30,-10)
    Tahoe inland tarns   0.659           ->  0.742 at (-30,-10)   (same shift)
    Boundary Waters      0.842 at (0,0);  best 0.852 at (-10,-10) -- under half a cell, left alone

A one-pixel Landsat offset on steep shaded granite; the chain above is exact.

**Format**: 104-byte header (magic `VBVEG01`, version, w, h, groups, x0, z0, cell,
nearM, 64-byte source), `uint8 id[w*h]` (0 = no data), `uint8 near[w*h]` (nearest
FOREST group within 300 m, same side of the seam), then 92-byte group records
(name[48], conifer[7] Jeffrey/lodgepole/white pine/red fir/sugar pine/whitebark/
hemlock, aspen, broadleaf, flags, evtCount). 10 m cells over the whole 11 x 6 km
world, 1100 x 600, 1.3 MB. `src/world/vegmap.h` reads it; `VoxelTerrain::loadVeg`
loads it beside the .vbtrees (optional -- missing means no map, nothing changes).

**29 groups**, by EVT value in `GROUPS` (tools/evt2veg.py), weights from each
ecological system's description and its SAF/SRM cover type. Red fir also draws
white fir. On the birch side the seven conifer models are LOOK-ALIKES (flag
STANDIN): jack pine -> lodgepole, eastern white -> western white pine, red pine ->
Jeffrey, balsam fir / white spruce -> red fir, black spruce / tamarack / cedar ->
hemlock. An EVT value with no rule stops the tool by name.

What the world holds (`build/veg_probe.exe`):

    TAHOE (54.6% forest groups)            BWCA (80.6% forest groups)
    19.9  Sierra mountain hemlock          37.9  Sub-boreal fir-spruce-birch
    16.6  Sierra montane chaparral         13.8  Open water
    11.5  Sierra cliff and canyon          10.3  Jack pine-black spruce
    11.2  Sierra red fir                   10.2  Red pine-white pine
     9.8  Sierra mesic mixed conifer        6.7  Sub-boreal aspen-birch
     7.8  Sierra alpine bedrock and scree   5.7  Laurentian northern hardwoods
     6.8  Sierra subalpine woodland         5.2  Black spruce-tamarack swamp
     5.8  Open water                        3.5  Cedar-ash swamp
     3.4  Sierra subalpine lodgepole        2.9  Developed
     ...  meadow, riparian, Jeffrey 1.2,    ...  wetland, ruderal, pine-spruce-hardwood
          aspen 0.3, ...

and the altitudinal zoning comes out of the data on its own: 1850-2100 m mesic
mixed conifer (white fir), 2100-2300 red fir, 2300-2650 mountain hemlock, above
2650 alpine bedrock and scree. 70% of Tahoe's lidar crowns >= 4 m stand on a
FOREST group and the other 30% (chaparral, cliffs, bedrock) all have one within
300 m; in Minnesota 96% / 4%.

## The oak wood: Hazel Creek, Great Smoky Mountains, North Carolina (2026-09-27)

(user 2026-09-27: "completely redo the oak biome. it looks terrible. I want you to
recreate the Appalachian Oak Forests.") Replaces Pachaug (CT/RI) -- the first oak
block; its files are backed up in C:/voxelbit/source/backup-forest-pachaug-2026-09-27.
The block is still NAMED oak (role oak): every engine path that reads the oak region
is unchanged.

Chosen by scoring fifteen 5 x 6 km Appalachian windows on LANDFIRE EVT 2024
(C:/voxelbit/source/appalachia/scout.py): the north shore of Fontana Lake at Hazel
Creek, inside the national park -- 51% Southern Appalachian Oak Forest, 29% Cove
Forest, 13% open water, 0% developed. (Moomaw VA, Watauga TN, Santeetlah NC and the
rest scored lower on oak, water or roads.)

    python tools/usfetch.py C:/voxelbit/source/smokies -83.7500 35.4430 -83.6900 35.4970 --naip-year 2020
    RB_FOREST=smooth  tools\rockybridge\rocky2vb.bat assets\maps\appalachia.map.json 35.4700 -83.7200 5000x6000 1.0 assets\dem\oak
    tools/vbflatwater.exe assets/dem/oak                      # 9.57% -> 9.69% water
    tools/vbjoin.exe assets/dem/oak C:/voxelbit/source/oak/forest_bt 500 assets/dem/forest --west oak:oak
    python tools/lpcfetch.py C:/voxelbit/source/smokies/lpc -83.7500 35.4430 -83.6900 35.4970 NC_Phase5_2018_A18 --jobs 72
    tools/lpc2trees.exe C:/voxelbit/source/smokies/lpc/laz assets/dem/oak 35.4700 -83.7200 5000x6000 \
        C:/voxelbit/source/smokies/lpc/oak_new.vbtrees --work C:/voxelbit/source/smokies/lpc/work --cell 1 \
        --src nc-ftus --shift 0.5 0.1 --canopy 3,4,5 --min-multi 0 --min-multi-steep 0 \
        --csv C:/voxelbit/source/smokies/lpc/oak_trees.csv
    # forest.vbtrees: file x < 5000 is the oak block -- drop those, append oak_new (x is already joined)
    python tools/evt2veg.py C:/voxelbit/source/landfire assets/dem/forest.vbveg

185,862 crowns (2026-09-27): p10 20.5 m, median 28.8, p90 38.1, max 56.0; crown r median
5.4 m; 69 per forested hectare; 88.2% canopy over 2 m. forest.vbtrees = 1,065,669
(879,807 Tahoe + Boundary Waters, unchanged). Pachaug's is in
C:/voxelbit/source/backup-forest-pachaug-2026-09-27.

TRAPS, each met once:
  * NAIP 2018 here was flown 30 Oct / 11 Nov -- LEAF-OFF in the Smokies. 2020 (8 Sep,
    0.6 m, all five NC quarter-quads) is leaf-on. Check the acquisition DATE, not the year.
  * The 3DEP list includes a Tennessee fragment of tile x25y394 (TN_Eastern 2016);
    the NC_Phase5 tiles cover the window -- the map lists only those.
  * The lidar (NC_Phase5_2018_A18, flown March 2017, leaf-off) is NC State Plane in US
    survey feet (EPSG 6543, LCC 34 20' / 36 10', origin 33 45' -79, FE 2,000,000 ftUS):
    lpc2trees --src nc-ftus. Ground vs the 3DEP DEM: median 0.15 m.
  * 72 tiles, 19.5 GB; rockyweb throttles PER CONNECTION -- --jobs 72.
  * THIS DELIVERY HAS NO RETURN NUMBERS: every point is "return 1 of 1" (64.3 /m2 all
    returns and 64.3 /m2 first). The multi-return test that tells a crown from a rock
    therefore rejected all 185,862 tops -- "0 kept". It DOES classify vegetation (3/4/5
    are 86% of points, buildings 0%), so --canopy 3,4,5 --min-multi 0 --min-multi-steep 0.
  * rocky2vb calls ~19.5% of the closed forest "meadow" (the drawdown shore and deep
    slope shade); the floor and grass read the lidar canopy, not the class.
  * vbjoin raised the block +1800.6 m to meet the Boundary Waters' edge.

The oak side's LANDFIRE groups are the Smokies' own (evt2veg.py, flag OAK): oak
forest, montane oak, cove forest, low-elevation pine, montane pine, northern hardwood,
hemlock, riparian, young forest, field, wet meadow. oak[] = white, CHESTNUT (oakgen's
kBur slot), red, SCARLET (drawn as black oak), hickory, other (tulip poplar, red
maple, blackgum, sourwood); conifers are stand-ins (eastern white pine -> western
white, Virginia / pitch / Table Mountain pine -> Jeffrey, eastern hemlock -> mountain
hemlock).

## The tropics: Kualoa and Ka'a'awa, windward Oahu (2026-10-01)

(user: "can we try hawaii? I want to see mountains and cliffs ... sandy beaches ...
call it the biome tropics ... using the same data you used to create the pine forest
and the desert".) Joined EAST of Tahoe, world x 13000..21000, across a 400 m strait.
It replaced Sanibel Island ("palm island") the same day. The scripts are in
tools/tropics/ (they were run from the scratchpad; paths inside are absolute).

    # 1 m DEM (4 tiles of HI_NOAAMauiOahu_2020_B20 from the TNM API, prd-tnm S3) + the
    # 2025 1/3 arc-second tile n22w158 for the Ko'olau interior the coastal lidar missed
    tools\rockybridge\rocky2vb.bat assets\maps\kualoa.map.json 21.53 -157.855 8000x6000 1.0 assets\dem\kualoa
    python tools/tropics/s2_bands.py        # Sentinel-2 L2A 2020-12-01 B02/B03/B04/B08 onto the grid
    python tools/tropics/dem_valid.py       # where the 1 m tiles have data, on the grid
    python tools/tropics/kualoa_cover.py    # sea, gap fill, rim clamp, classes, ramp (reads kualoa_rocky.*)
    tools/vbflatwater.exe assets/dem/kualoa --min-m2 2000      # Moli'i fishpond, 44.6 ha at 0.84 m
    tools/vbjoin.exe C:/voxelbit/source/backup-forest-pre-island-2026-10-01/forest assets/dem/kualoa 1000 \
        assets/dem/forest_tr --east tropics:tropics --append-east --keep-origin --strait 400 250 \
        --snap-water --east-level 0
    # lidar: the USGS Entwine set on AWS (rockyweb was unreachable)
    python tools/tropics/ept_fetch.py       # 24,022 nodes, 7.6 GB of LAZ
    python tools/tropics/ept2las.py         # -> 64 plain LAS, 1.255 G points, 34 GB
    tools/lpc2trees.exe C:/voxelbit/source/kualoa/lpc/las assets/dem/kualoa 21.53 -157.855 8000x6000 \
        C:/voxelbit/source/kualoa/lpc/kualoa.vbtrees --work C:/voxelbit/source/kualoa/lpc/work --src merc --threads 16
    python tools/vbtrees_join.py assets/dem/forest_tr.vbtrees \
        --shift C:/voxelbit/source/backup-forest-pre-island-2026-10-01/forest.vbtrees 0 \
        --add C:/voxelbit/source/kualoa/lpc/kualoa.vbtrees 26000

579,116 crowns: p10 4.5 m, median 10.4, p90 17.3, p99 27.1; crown r median 2.4 m; canopy
over 2 m on 45.8% of the block. Ground returns vs kualoa.vbdem: |dz| median 0.106 m, no shift.

TRAPS, each met once:
  * NAIP NEVER FLEW HAWAII (Planetary Computer and TNM both have none). The USGS HRO
    2011 Oahu and USDA Maxar imagery are DigitalGlobe-licensed (non-commercial) -- not
    used. Sentinel-2 L2A (ESA Copernicus, free for any use, 10 m) instead; its SAS token
    is /api/sas/v1/token/sentinel2l2a01/sentinel2-l2 (the collection-name URL 404s).
    The TCI is far too dark for ground colours: the ramp is hand-set against photographs.
  * THE COASTAL LIDAR STOPS AT THE WATERLINE AND SHORT OF THE KO'OLAU CREST. rocky2vb
    fills both gaps from ReadyMap's 90 m elevation -- a reef flat ramping from 34 m down
    to the sea, and a blocky SW corner. kualoa_cover.py takes the sea from the gap's own
    components (dark in NIR) and fills the land gap from the 1/3" DEM, its offset to
    the 1 m edge feathered over 300 m.
  * THE RIM: one cell of 10-60 m spikes along every coast where rocky2vb resampled the
    last valid posting against no-data -- a palisade round Mokoli'i in the first
    render. Cells within 4 m of the sea are held to the cell 5-8 m inland.
  * vbjoin --strait keys EAST's level on its water IN THE CUT, and the Hawaii block meets
    the strait with mountains: --east-level 0 (new) puts its sea at the strait's level.
  * The EPT nodes are LAS 1.2 point format 1 + one extra byte (29-byte records):
    laz2las.exe dies on them (0xC0000374). ept2las.py copies the raw records into plain
    LAS (format 1, record length 29), which lpc2trees reads as they are. lpc2trees
    --src merc (new) is EPSG 3857; the nodes carry no WKT.
  * THE BARE KO'OLAU (user at 13853 1195: "the land is bare. no trees at all"). The
    lidar's gap is the DEM's gap: 3.9 km2 with 23 crowns, and the engine invents none
    (the scan's extent covers the world). kualoa_cover.py now GROWS crowns there from
    the measured forest -- its density per 100 m elevation band (210-273 /ha), heights
    drawn from that band, radius from the measured h->r -- 90,009 of them, written to
    source/kualoa/lpc/kualoa_gap.vbtrees and appended with vbtrees_join (+26000).
  * Sentinel-2's dark/bright split called sunlit forest "meadow" (the lidar finds 220
    crowns/ha on it): cover is reclassified FOREST wherever the crowns >= 4 m reach
    90 /ha (30 m smoothing) -- 11.4 km2 moved. That was the camo blotching.
