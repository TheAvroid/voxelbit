"""Build voxelbit.exe -- the whole game as one file a player can double-click.

    python tools/package.py                 stage, compress, write voxelbit.exe
    python tools/package.py --check         is the shipped exe older than the engine?
    python tools/package.py --stage-only    just lay out dist/stage and stop
    python tools/package.py --no-compress   store everything (fast, for testing)
    python tools/package.py --zip           write voxelbit.zip instead of the exe
    python tools/package.py --installer     write voxelbit.exe (Inno Setup) -- THE SHIPPED ONE

---------------------------------------------------------------------------
WHY --check EXISTS, AND WHY THIS DOES NOT RUN ITSELF
---------------------------------------------------------------------------

voxelbit.exe is a SNAPSHOT. It does not track the engine, and a stale one
is the worst kind of wrong: it launches, it plays, and it is last week's build
-- so a bug you just fixed is still there and the next hour goes into chasing a
ghost.

The obvious answer is to repackage at the end of every build. That is a bad
trade and the numbers say so: packaging reads 530 MB, writes 780 MB and takes
minutes, against a v1.exe relink of a few seconds. Bolted onto build.bat it
would make every one-line iteration cost a full package.

So the exe is repackaged DELIBERATELY, and the tree tells you when it is
overdue instead: --check compares its mtime against v1.exe and the engine's
sources, build.bat prints one line when it has just made the exe stale, and
CLAUDE.md carries the rule about when it must be run.

---------------------------------------------------------------------------
WHAT IT PRODUCES
---------------------------------------------------------------------------

    dist/stage/app/     the engine: v1.exe, its DLLs, plugins, shaders, data
    dist/stage/data/    the content, in the SAME SHAPE AS THE REPOSITORY
    voxelbit.exe        launcher/launcher.exe + that tree, compressed,
                        at the repository root beside the run script

The shape of `data/` is load-bearing and not an accident. Every asset path in
the engine goes through `asset()` in engine/src/core/assetroot.h, which is a
repository-relative path joined onto a root -- so `data/game/assets/...` and
`data/engine/assets/dem/...` mean a path that works in the dev tree works in the
shipped game with no translation table in between. See that header.

---------------------------------------------------------------------------
WHAT IS DELIBERATELY LEFT OUT
---------------------------------------------------------------------------

The build directory is 2 GB and most of it is not a game:

  * .pdb -- 928 MB of debug symbols. The crash reporter (engine/src/platform/
    crashlog.h) resolves what it can without them and names the module and
    offset regardless, which is what a bug report actually needs.
  * Falcor's own sample executables -- Mogwai, HelloDXR, FalcorTest and six
    more. None of them is voxelbit.

WHAT LOOKED DROPPABLE AND IS NOT. pythondist/ is 126 MB of CPython standard
library and the first cut left it out, on the reasoning that the game has no
scripting. Falcor initialises an embedded interpreter during device creation
whether anybody scripts or not, so the packaged build died before its first
frame with

    Fatal Python error: init_fs_encoding: failed to get the Python codec
    ModuleNotFoundError: No module named 'encodings'

which names Python and not Falcor, and would have reached a player as "it just
closes". It ships.

Everything else in build/bin/Release ships, DLLs included. Trimming further is
possible but has to be MEASURED, one piece at a time, against a run that gets
past device creation -- a Falcor plugin that fails to load takes a render pass
with it, quietly, and the python directory proves the reasoning-from-first-
principles version of this does not work.
"""

import ctypes
import ctypes.wintypes as wt
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENGINE = os.path.join(ROOT, 'engine')
RELEASE = os.path.join(ENGINE, 'build', 'bin', 'Release')
DIST = os.path.join(ROOT, 'dist')
STAGE = os.path.join(DIST, 'stage')
# THE CACHES THAT OUTLIVE A PACKAGING RUN (2026-11-07, user: "but if I make a small change? it still takes 30+ minutes?"
# -> "implement all the bullet points"). NOT under dist/: sweep() deletes dist/ after every publish, and the LZMS map
# tiles' cache lived there -- so every publish re-packed ~9 GB of map tiles on every core (~10 min). release-update/ is
# gitignored and never swept. Holds: lzms/ (the shipped map tiles), assets/ (the last assets.vbpak and what it was made
# of), shaders-verified.txt (renamed shader sets slangc already passed).
CACHE = os.path.join(ROOT, 'release-update', 'cache')


# HARDLINKS, NOT COPIES, INTO THE STAGE -- FOR THE CONTENT ONLY (same 2026-11-07 pass): the map, assets, sounds,
# which no build writes. NOT app/ (the build output): the autobuild relinks v1.exe in place while a publish runs, and
# the shaders are rewritten in the stage -- see stage(). pack_assets only deletes the loose .vox (a link's delete
# leaves the source).
# A link keeps the source's size and modification time, which is what publish_update.py's file cache keys on.
def place(src, dst):
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)
    return dst
# -- THE INSTALLER OWNS THE PLAIN NAME NOW (user 2026-09-21) --------------
#
# It used to be the self-extractor's, and the two would have fought over it:
# `package.py` writes OUT_EXE and `package.py --installer` writes OUT_SETUP, so
# leaving both pointed at voxelbit.exe means whichever ran last is the download
# -- and one of them is the build Defender deletes.
#
# So the SFX keeps its own name and the shipped artifact keeps the plain one.
# build_exe is untouched and still works; it is simply no longer what a player
# gets, and will not be again until there is a certificate to sign it with.
OUT_EXE = os.path.join(ROOT, 'voxelbit-sfx.exe')
OUT_ZIP = os.path.join(ROOT, 'voxelbit.zip')
# IN website/, NOT AT THE ROOT (user 2026-09-22). That is where index.html
# links to it from, and keeping one copy is what stops the two drifting -- see
# the OutputDir note in voxelbit.iss, which has to agree with this.
OUT_SETUP = os.path.join(ROOT, 'website', 'voxelbit.exe')
ISS = os.path.join(ROOT, 'tools', 'voxelbit.iss')

# ---------------------------------------------------------------------------
# THE CONTENT MANIFEST.
#
# Every entry is (repo-relative source, stage-relative destination). The nine
# terrain files are named ONE BY ONE rather than copied as a directory: that
# directory also holds the 1 m and 3 m lidar experiments and two abandoned
# windows, which together are another gigabyte the game never opens. The names
# below are exactly the ones engine/src/platform/main.cpp and app.h ask for.
# ---------------------------------------------------------------------------
# THE WORLD THE GAME PLAYS IN (2026-10-01). run.bat has launched --tahoe -- the
# joined forest.* world -- since 2026-09-26, and this list still shipped the old
# DEM worlds (rmnp50, front60, deathvalley ...: ~440 MB nothing opens by default)
# and NOT the forest, so the installed game came up on the blank plane. The
# forest's siblings (.vbtrees, .vbveg, .vbjoin) are found off the .vbdem's name
# -- see app_load.inl -- so all five ship. The installer's shortcut passes
# --tahoe (tools/voxelbit.iss).
# ...AND SINCE 2026-10-18, TAHOE40 (user: "when I downloaded the launcher from the website and entered the key
# to play the game, nothing was loaded, just an empty sky"). run.bat had moved to the 40 km clip ground
# (--clip-dem tahoe40.vbdem --forest-spawn) and the shipped game still opened forest.* with --tahoe -- then
# spawned at the forest spawn (-7651, 13491), which is tahoe40's and lies far off forest's 34 x 6 km, over the
# void. What ClipGround and TreeStream open of tahoe40 ships; NOT the .vbdem (6.4 GB) or .vbcov (3.2 GB) --
# they only bake the .vbtile, which ships (ClipGround::load bakes only when the tile is missing or older than a
# .vbdem that exists) -- and NOT the .vbrocks (11.8 GB), read only with V2_BOULDERS=0 (the .vboutcrops +
# .vbboulders pair replaces it). The .vbdem's NAME is still what --clip-dem gets: every sibling is found off it.
# ...AND SINCE 2026-11-01, THE RUGGED ISLAND (user: "do option b" -- play together on the island run.bat has): tahoe80OA,
# the same kind of files, ~11.3 GB raw -- and its .vbplace (sea level, the canyon corner, the home spot) and .vbcavesites,
# which tahoe40 never had. The installer is SPLIT now (voxelbit.iss DiskSpanning): one Setup.exe stops near 4 GB.
# ...AND SINCE 2026-11-17, EARTH.BAT'S FOUR PLACES (user: "make sure the current game is updated and published on the
# website" -> "All 4 places"): North Cascades (Diablo Lake, the boot place -- earth.bat opens there since 11-16), the
# Smokies, Rocky Mountain NP and Yosemite, 50 km each, switched from the Esc menu's compass (--places; a pick saves and
# relaunches the game on that map). Each ships what the engine opens off its .vbdem's name and nothing it was baked
# from: NOT the .vbdem (10 GB) or .vbcov (5 GB) -- the .vbtile is what reads them, and it ships -- and NOT the .vbrocks
# (RMNP 71 GB, Yosemite 23 GB; read only without the .vboutcrops + .vbboulders pair, which every place has), the .vbndvi,
# the metatrees, the *.before-* / *-undo backups or the .done stamps. A place's list check accepts its .vbtile when the
# .vbdem is not there (ui/app_locate.cpp placeBaked). They land in data/engine/assets/dem/ as the island did.
PLACES = [   # (the name the compass lists, the files' stem, the bake folder under the repo)
    ('north cascades', 'dia100', 'source/places/diablo/bake'),   # (dia50 until 2026-11-24 -- user: ship dia100, as earth.bat)
    ('smokies', 'smk50', 'source/places/smokies/bake'),
    # (rocky mountains rmn50 REMOVED 2026-11-23 -- user: "remove the rockies from the files and add the 10kmx10km joshua
    #  desert"; its bake folder source/places/rmnp is deleted)    # (yosemite yos50 REMOVED 2026-11-19 -- user: "delete yellowstone and yosemite"; its bake is gone)
]
MAP = 'dia100'   # the place the game boots on (publish_update.py's run line; earth.bat's WORLD)
PLACE_EXT = [
    '.vbtile',                               # the ground and its cover, tiled (LZMS in the stage)
    '.vboutcrops', '.vbboulders',            # the lidar rock: outcrops in the ground, boulders as bodies
    '.vbbed', '.vbbed.coarse',               # a lake's surveyed bed (where one was baked)
    '.vbevt', '.vbmoss',                     # the stands and the floor's moss
    '.vbtrees', '.vbshrubs', '.vbtmap', '.vbtint',   # the crowns, shrubs, the species map and the floor tint
    '.vbplace', '.vbcavesites',              # the place (snow line, sea, home) and its caves' sites
    '.vbroads', '.vbbridges', '.vbtunnels', '.vbrivers', '.vbhouses',   # roads, bridges, tunnels, rivers, houses
]
DEM = []   # (src under the repo, name in data/engine/assets/dem) for every place file that exists
for _name, _stem, _dir in PLACES:
    for _ext in PLACE_EXT:
        if os.path.exists(os.path.join(ROOT, _dir, _stem + _ext)):
            DEM.append((_dir + '/' + _stem + _ext, _stem + _ext))

CONTENT = [
    # THE NOTICES TRAVEL WITH THE BINARY, and that is not a nicety: the cloud
    # shader is MIT and its licence requires the notice to accompany
    # substantial portions of the work "in binary form" too. Unpacked beside
    # the game so a player has it without going to the repository. See
    # section 6 of the licence itself, which names what voxelbit.exe carries.
    # INTO app/, NOT THE STAGE'S TOP (2026-11-18): the installer (voxelbit.iss) and the updater (publish_update.py) ship
    # only stage\app\* and stage\data\* -- a license.txt at the top reached the zip alone, so no installed game had it.
    # app/ lands at the install root in all three.
    # (readme.md stays OUT: it is the developers' page -- build steps, the $10/Tahoe text of before -- and was never in
    # an installed game either; it went to the zip only, and goes there no more.)
    ('license', 'app/license.txt'),
    # ...AND THE LICENCES' OWN TEXTS (2026-11-18, user: "fix all the notice items now"): BSD, Apache, MIT and the NVIDIA
    # SDK licences want their words beside the binaries, not "in this repository" (which is private). Built by
    # tools/collect_notices.py -- rerun it after adding a DLL or an SDK.
    ('notices', 'app/third-party-notices'),
    # ...AND THE TESTING GUIDE (2026-11-26, user: "tooling kits where his claude [can] work better to fix the game without
    # giving up the source code"): what a player, or an AI helping one, can run and read -- voxelbit.exe --diagnose, the
    # logs, the launch switches -- beside the exe. Only what the installed game already shows.
    ('TESTING.md', 'app/TESTING.md'),
    ('game/assets', 'data/game/assets'),
    ('game/sound', 'data/game/sound'),
    ('game/3x3-pixel.otf', 'data/game/3x3-pixel.otf'),
    ('game/logo.png', 'data/game/logo.png'),
    ('game/logo.ico', 'data/game/logo.ico'),
    # The one file the engine reads out of the authoring tree -- the level's
    # light bulb. See World::kLevelBulbVox.
    ('source/wip/technology/lightbulb.vox', 'data/source/wip/technology/lightbulb.vox'),
    # ...AND THE BREAD AND THE TORCH, read from there too (user 2026-10-21: "the bread isnt in the crafting menu"): the
    # installed game had no bread.vox, so the loaf never loaded and the E menu had nothing to show for it -- and no
    # torch.vox, so no torch in the left hand. Every asset("source/...") the engine reads must be listed here.
    ('source/wip/culinary/bread.vox', 'data/source/wip/culinary/bread.vox'),
    ('source/wip/technology/torch.vox', 'data/source/wip/technology/torch.vox'),
    # THE LOADING SCREEN -- the backgrounds and the title, see
    # engine/src/platform/splash.h. A new biome shot is a new bg_*.jpg here.
    ('engine/assets/loading', 'data/engine/assets/loading'),
] + [(src, 'data/engine/assets/dem/' + name) for src, name in DEM]

SKIP_EXES = {
    'CudaInterop.exe', 'FalcorTest.exe', 'HelloDXR.exe', 'ImageCompare.exe', 'Mogwai.exe',
    'MultiSampling.exe', 'RenderGraphEditor.exe', 'SampleAppTemplate.exe', 'ShaderToy.exe',
    'Visualization2D.exe',
}
# THE MEASURED TRIM (2026-09-24, "downloads are very slow"). The installer was
# 551 MB, over the 512 MiB (536,870,912 bytes) Cloudflare's free plan will
# cache, so voxelbit.net served every download from the origin. Both files
# below are imported by nothing (dumpbin /dependents over every exe, dll and
# pyd in the build) and a run with them hidden came up with Ray Reconstruction
# ready, frame generation 2x and a normal frame:
#   nvngx_dlss.dll  56 MB  DLSS SUPER RESOLUTION. The game upscales with Ray
#                          Reconstruction (nvngx_dlssd.dll); streamline.h only
#                          ASKS whether SR is supported, for a report line.
#   usd_ms.dll      14 MB  Falcor's USD runtime; no USD importer is built.
SKIP_FILES = {'nvngx_dlss.dll', 'usd_ms.dll'}
# (2026-11-18) the neural radiance cache's per-run log, written beside the exe -- this machine's paths, not the game's
SKIP_FILES |= {'nrc_session_log.txt'}
# (a self-test's results, written beside the exe by voxelbit.exe --diagnose -- a developer's test run leaves one in the
#  build's bin, and the 2026.11.26.2200 pack took it; crash.sent, the crash reports' offset, likewise)
SKIP_FILES |= {'selftest.txt', 'crash.sent'}
# THE 3X/4X ON RTX 40 (2026-10-30, "lets do MFGAdaunlock"): ReShade, as dxgi.dll,
# loads the MFG Unlock addon (renodx-mfgunlock.addon64), which patches DLSS-G in
# memory so an RTX 40 runs 3x+. Shipped 2026-11-01 .. 2026-11-18. TAKEN OUT OF THE
# SHIPPED GAME 2026-11-18 (user: "take frame gen unlock out of the shipped game but
# keep it for developing"): the DLSS SDK licence, clause 2d -- "You may not bypass,
# disable, or circumvent any technical limitation" -- and NVIDIA may end the licence
# over it (clause 12). The files stay in engine/build/bin/Release for run.bat and
# player.bat on this PC; the updater removes them from players' folders on the next
# publish (a file the last manifest had and this one does not is deleted), and
# voxelbit.iss [InstallDelete] does the same for an install over an old one. Without
# the addon, sl_.maxGeneratedFrames() is the card's own (2x on RTX 40, up to 6x on 50).
# ...SHIPPED AGAIN 2026-11-24 (user: "I WANT THE player game to get the same earth.bat that I play" -> "Ship the
# unlock", told of clause 2d and that NVIDIA may end the DLSS licence over it): dxgi.dll, the addon and a players'
# ReShade.ini (tools/release/ReShade.ini -- no screenshot key, no path of this PC) go out again; the launcher installs
# ReShade.ini once and never repairs it (updater.cpp seedOnly -- ReShade writes it back on exit)
SKIP_FILES |= {'ReShadePreset.ini', 'MFGAdaUnlock.ini', 'libxess_fg.dll', 'libxell.dll'}
# THE BOT'S BRAIN (2026-10-31, "dont include the bot in the player.bat"): llama.cpp
# is delay-loaded and the players' build never asks for it (no /bot there).
SKIP_FILES |= {'llama.dll', 'ggml.dll', 'ggml-base.dll', 'ggml-cpu.dll'}
# REFLEX 2 FRAME WARP'S RUNTIME (2026-12-16, engine/src/render/framewarp.h): NVIDIA's DLL out of THE FINALS, placed
# next to v1.exe only for the dev test -- never ours to ship, even if one is left behind there.
SKIP_FILES |= {'nvngx_latewarp.dll'}
# ...and usd/ is that runtime's plugin data; reshade-shaders/ is ReShade's.
# THE WEB PANEL (2026-10-31): Chromium (CEF) beside v1.exe for run.bat's /web -- never a player's (~400 MB)
# ...SHIPPED SINCE 2026-11-01 (user: "the internet window doesnt work correctly like run.bat does" -- the players' build
# has /web, /youtube, F6 and the globe's own panel now): libcef.dll, voxelbit-web.exe, the .pak/.dat/.bin and locales/
SKIP_DIRS = {'usd', 'reshade-shaders'}


# THE GROUND AND THE OUTCROPS SHIP LZMS (2026-11-05, user: "the first download smaller and faster"): the dev tree's
# VBTILE2 / VBROCKS2 (XPRESS, what the map tools read and write) become VBTILE3 / VBROCKS3 in the stage --
# engine/tools/vbpack, every tile verified. tahoe80OA: ground 7.7 -> ~4.5 GB, outcrops 0.90 -> 0.63 GB; the engine
# reads both kinds (world/tilepack.h). Cached in dist/lzms-cache/<name>, redone only when the source's size or
# time changes (the ground takes ~10 min on every core).
LZMS_DEM = {stem + ext for _, stem, _ in PLACES for ext in ('.vbtile', '.vboutcrops')}
LZMS_CACHE = os.path.join(CACHE, 'lzms')   # (was dist/lzms-cache -- swept away after every publish; see CACHE)


def lzms_twin(src):
    # ALREADY LZMS SHIPS AS IT IS (2026-11-17, the four places): their bakes write the outcrops as VBROCKS3 themselves,
    # and vbpack refuses a file that is already a 3 ("already LZMS?") -- the magic's last character says
    with open(src, 'rb') as f:
        magic = f.read(8).rstrip(b'\0')
    if magic in (b'VBTILE3', b'VBROCKS3'):
        return src
    os.makedirs(LZMS_CACHE, exist_ok=True)
    out = os.path.join(LZMS_CACHE, os.path.basename(src))
    st = os.stat(src)
    want = '%d %d' % (st.st_size, st.st_mtime_ns)
    stamp = out + '.src'
    if os.path.exists(out) and os.path.exists(stamp) and open(stamp).read().strip() == want:
        return out
    print('  lzms     %s (packing, every tile verified)...' % os.path.basename(src), flush=True)
    tmp = out + '.tmp'
    rc = subprocess.call(['cmd', '/c', os.path.join(ROOT, 'engine', 'tools', 'vbpack.bat'), src, tmp])
    if rc != 0 or not os.path.exists(tmp):
        sys.exit('package: vbpack failed on %s (exit %d)' % (src, rc))
    os.replace(tmp, out)
    open(stamp, 'w').write(want)
    return out


def human(n):
    for unit in ('B', 'KB', 'MB', 'GB'):
        if n < 1024 or unit == 'GB':
            return '%.1f %s' % (n, unit)
        n /= 1024.0


# ---------------------------------------------------------------------------
# STAGING
# ---------------------------------------------------------------------------

# THE PLAYERS' COPY IS MARKED (user 2026-12-14, fix 1 -- engine/src/platform/license.h gBuildMark): the 16 bytes the
# engine carries end in 0 in every build; the STAGED exe's last byte becomes 1, so the game knows it is the players'
# copy whatever it is called -- the licence always asked, V2_TRIAL_SECONDS / V2_BUY_KEY / the test runs' skip ignored.
# The build's own v1.exe (run.bat, earth.bat, trial.bat, ui.bat) is never touched: the stage's app/ is a copy, not a
# link (see stage()). Writing the byte renews the file's time, so publish_update.py's file cache hashes it again.
BUILD_MARK = bytes([0x0e, 0xc8, 0x3b, 0xdc, 0x48, 0xf9, 0xfd, 0x41, 0xb6, 0x45, 0x8d, 0xe5, 0x4a, 0xcb, 0xd8])


def refuse_linked(path):
    # (an edit in place reaches every hard link of the file -- the developer's build among them; the stage COPIES app/,
    #  so a link here means something else changed. 2026-12-14: a test tree of links had its DLLs' pdb paths blanked.)
    if os.stat(path).st_nlink > 1:
        sys.exit('package: %s has other hard links -- not editing it in place (copy it first)' % path)


def mark_shipped(exe):
    refuse_linked(exe)
    with open(exe, 'rb') as f:
        data = f.read()
    at = [m.start() for m in re.finditer(re.escape(BUILD_MARK) + b'[\x00\x01]', data)]
    if len(at) != 1:
        sys.exit('package: the build mark is in %s %d times, not once -- license.h gBuildMark and BUILD_MARK must '
                 'match (an old exe? rebuild engine/build)' % (exe, len(at)))
    with open(exe, 'r+b') as f:
        f.seek(at[0] + len(BUILD_MARK))
        f.write(b'\x01')
    os.utime(exe, None)
    print('  marked   %s as the players\' copy (offset 0x%x)' % (os.path.basename(exe), at[0]))


# THE BUILD MACHINE'S FOLDERS COME OUT OF THE BINARIES' DEBUG RECORDS (2026-12-14, user: "pursue the rest of the fixes" --
# fix 4): every exe and dll we build names its .pdb by full path (C:\voxelbit\engine\build\bin\Release\v1.pdb) in its
# CodeView record. In the staged copies that path becomes the file name alone, zero-padded to the same length -- the
# record's size and the binary's layout do not change, and nothing reads the path at run time (the developer's build,
# which the profiler symbolizes, keeps it). Other vendors' DLLs are left as they came.
def strip_pdb_paths(app):
    n = 0
    for name in sorted(os.listdir(app)):
        if not name.lower().endswith(('.exe', '.dll')):
            continue
        path = os.path.join(app, name)
        with open(path, 'rb') as f:
            data = f.read()
        edits = []
        for m in re.finditer(rb'RSDS.{20}([A-Za-z]:\\voxelbit\\[^\x00]*\.pdb)\x00', data, re.S):
            full = m.group(1)
            short = full.replace(b'/', b'\\').rsplit(b'\\', 1)[-1]
            edits.append((m.start(1), short + b'\x00' * (len(full) - len(short))))
        if not edits:
            continue
        refuse_linked(path)
        with open(path, 'r+b') as f:
            for at, new in edits:
                f.seek(at)
                f.write(new)
        os.utime(path, None)
        n += 1
    print('  pdb      build paths taken out of %d binaries' % n)


def stage():
    if os.path.isdir(STAGE):
        shutil.rmtree(STAGE)
    app = os.path.join(STAGE, 'app')
    os.makedirs(app)

    if not os.path.exists(os.path.join(RELEASE, 'v1.exe')):
        sys.exit('package: no v1.exe in %s -- build it first with engine/build.bat' % RELEASE)

    copied = 0
    for dirpath, dirnames, filenames in os.walk(RELEASE):
        rel = os.path.relpath(dirpath, RELEASE)
        top = rel.split(os.sep)[0]
        if top in SKIP_DIRS:
            dirnames[:] = []
            continue
        for name in filenames:
            if name.endswith('.pdb') or name in SKIP_EXES or name in SKIP_FILES or name.startswith('ReShade.log'):
                continue
            # WHAT THE ENGINE WRITES BESIDE ITSELF WHEN IT RUNS, never ship it.
            # (2026-09-24, "downloads are very slow".) The build folder is also
            # where every dev run leaves its crash minidumps (v2-crash-*.dmp,
            # 8-11 MB each) and Falcor its per-run v1.exe.N.log: 97 MB of dumps
            # and 651 logs were going into the installer. That pushed it past
            # 512 MiB, the largest file Cloudflare's free plan will cache, so
            # every download came from the origin server instead of an edge
            # near the player -- and a minidump is this machine's memory.
            if name.endswith('.dmp') or name.endswith('.log'):
                continue
            if name.endswith('.exe.manifest') and name[:-9] in SKIP_EXES:
                continue
            src = os.path.join(dirpath, name)
            dst = os.path.join(app, rel, name) if rel != '.' else os.path.join(app, name)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            # COPIES, NEVER LINKS, FOR THE BUILD'S OWN FILES (2026-11-07, the first linked publish): the Stop-hook autobuild
            # relinked v1.exe at 16:22 while a publish that had linked it at 15:44 was still hashing -- the linker wrote
            # into the shared file and the staged exe came out neither old nor new (that outbox was thrown away unsent).
            # app/ is 1.3 GB, seconds to copy; copy2 keeps the times, so the file cache still hits. (Shaders were always
            # copies: strip_shaders rewrites them in the stage.) Only the content below -- data no build writes -- links.
            shutil.copy2(src, dst)
            if name == 'ReShade.ini' and rel == '.':   # (the players' own -- see SKIP_FILES' unlock note)
                shutil.copyfile(os.path.join(ROOT, 'tools', 'release', 'ReShade.ini'), dst)
            copied += os.path.getsize(src)
    print('  app      %s' % human(copied))
    mark_shipped(os.path.join(app, 'v1.exe'))
    strip_pdb_paths(app)
    strip_shaders(app)

    content = 0
    for src_rel, dst_rel in CONTENT:
        src = os.path.join(ROOT, src_rel)
        dst = os.path.join(STAGE, dst_rel)
        if not os.path.exists(src):
            sys.exit('package: missing %s -- the manifest and the tree disagree' % src_rel)
        if os.path.isdir(src):
            # (game/assets/playertd: the body baked from a TEARDOWN character -- proprietary, local only, never shipped)
            shutil.copytree(src, dst, ignore=shutil.ignore_patterns('playertd'), copy_function=place)
            for dp, _, fn in os.walk(dst):
                content += sum(os.path.getsize(os.path.join(dp, f)) for f in fn)
        else:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if os.path.basename(src_rel) in LZMS_DEM:
                src = lzms_twin(src)
            place(src, dst)
            content += os.path.getsize(src)
    print('  content  %s (hardlinked)' % human(content))

    # THE MODELS GO INTO ONE SCRAMBLED ARCHIVE (2026-10-05, "pack the assets").
    # Every .vox the stage carries becomes data/assets.vbpak and the loose copy
    # is deleted; the engine reads them back through core/assetpak.h. See
    # tools/pack_assets.py -- its format must match assetpak.cpp exactly.
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import pack_assets
    t0 = time.time()
    data_root = os.path.join(STAGE, 'data')
    # ...REUSED WHEN NO .vox CHANGED (2026-11-07): the archive is a pure function of the .vox files (names, bytes) and
    # pack_assets.py, so a fingerprint of their paths, sizes and times (+ the packer's own bytes) names it. Same
    # fingerprint: the last archive is linked in and the loose copies deleted, exactly as pack() leaves the stage.
    vox = []
    for top in pack_assets.TOPS:
        for dp, _, fn in os.walk(os.path.join(data_root, *top.split('/'))):
            for f in fn:
                if f.lower().endswith('.vox'):
                    full = os.path.join(dp, f)
                    st = os.stat(full)
                    vox.append((os.path.relpath(full, data_root).replace(os.sep, '/').lower(), st.st_size,
                                st.st_mtime_ns, full))
    vox.sort()
    fp = hashlib.sha256(open(os.path.abspath(pack_assets.__file__), 'rb').read())
    for k, s, m, _ in vox:
        fp.update(('%s|%d|%d\n' % (k, s, m)).encode('utf-8'))
    fp = fp.hexdigest()[:24]
    cache_dir = os.path.join(CACHE, 'assets')
    cached = os.path.join(cache_dir, fp + '.vbpak')
    out_path = os.path.join(data_root, 'assets.vbpak')
    if vox and os.path.exists(cached):
        place(cached, out_path)
        for *_, full in vox:
            os.remove(full)
        n, raw, packed = len(vox), sum(v[1] for v in vox), os.path.getsize(out_path)
        print('  assets   %d .vox unchanged -- the last assets.vbpak %s reused' % (n, human(packed)))
    else:
        n, raw, packed = pack_assets.pack(data_root)
        print('  assets   %d .vox packed, %s -> assets.vbpak %s (%.0f s)' % (n, human(raw), human(packed),
                                                                           time.time() - t0))
        os.makedirs(cache_dir, exist_ok=True)
        for old in os.listdir(cache_dir):   # keep only the newest
            try:
                os.remove(os.path.join(cache_dir, old))
            except OSError:
                pass
        place(out_path, cached)
    return copied + content


# ---------------------------------------------------------------------------
# THE SHIPPED SHADERS LOSE THEIR COMMENTS. (2026-09-29, "prevent copy cats".)
#
# Falcor compiles Slang at load, so voxelbit's own shaders go out as SOURCE --
# 13k lines in which the comments are most of the explanation of how and why.
# The stage copy is stripped; the repository and the build keep every word.
#
# NEWLINES SURVIVE. A block comment becomes as many blank lines as it spanned,
# so a compile error on a player's machine still names the line it would in
# the source. Only shaders/v1 is touched: nrcsdk/ and sharc/ are NVIDIA's, and
# their copyright headers must travel with them. The one MIT notice among ours
# (Clouds.slang, procedural-clouds) is carried by license.txt, section 6.
#
# A scan, not a regex: quotes appear inside comments ("Voronoi Texture") and a
# regex that honoured strings would open one there.
# ---------------------------------------------------------------------------
SHADER_EXTS = ('.slang', '.slangh', '.hlsli', '.h')
SHADER_KEEP = ('nrcsdk', 'sharc')


def strip_comments(src):
    out, i, n = [], 0, len(src)
    while i < n:
        c = src[i]
        two = src[i:i + 2]
        if two == '//':
            j = src.find('\n', i)
            i = n if j < 0 else j
        elif two == '/*':
            j = src.find('*/', i + 2)
            j = n if j < 0 else j + 2
            out.append('\n' * src.count('\n', i, j))
            i = j
        elif c == '"':
            j = i + 1
            while j < n and src[j] != '"' and src[j] != '\n':
                j += 2 if src[j] == '\\' else 1
            out.append(src[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return '\n'.join(line.rstrip() for line in ''.join(out).split('\n'))


def strip_shaders(app):
    root = os.path.join(app, 'shaders', 'v1')
    if not os.path.isdir(root):
        sys.exit('package: no shaders/v1 in the stage -- the Release layout changed')
    before = after = 0
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in SHADER_KEEP]
        for name in filenames:
            if not name.endswith(SHADER_EXTS):
                continue
            path = os.path.join(dirpath, name)
            with open(path, encoding='utf-8') as f:
                src = f.read()
            dst = strip_comments(src)
            with open(path, 'w', encoding='utf-8', newline='') as f:
                f.write(dst)
            before += len(src)
            after += len(dst)
    print('  shaders  comments stripped, %s -> %s' % (human(before), human(after)))
    rename_shaders(os.path.join(root, 'shaders'))
    seal_shaders(root)


# THE SHIPPED SHADERS ARE SEALED (2026-12-14, user: "pursue the rest of the fixes" -- fix 3): after the comments and
# the names, the bytes. Every shader file of ours (shaders/v1, not nrcsdk/ or sharc/) becomes SHADER_SEAL + the file
# XORed with a keystream (splitmix64 from SHADER_SEAL_KEY and the file's length), so the install holds no readable
# shader source. Falcor unscrambles them in memory as Slang reads them -- its ProgramManager.cpp, PATCHES.md 19, with
# the same key; change one, change both. Runs after the rename's slangc gate, which checks the readable set.
SHADER_SEAL = b'\x7fvbs'
SHADER_SEAL_KEY = 0x37477fccf0a02541
M64 = (1 << 64) - 1


def seal_bytes(data):
    n = len(data)
    state = SHADER_SEAL_KEY ^ ((n * 0xD1B54A32D192ED03) & M64)
    out = bytearray(data)
    for i in range(0, n, 8):
        state = (state + 0x9E3779B97F4A7C15) & M64
        z = state
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
        z ^= z >> 31
        for j in range(min(8, n - i)):
            out[i + j] ^= (z >> (8 * j)) & 0xff
    return SHADER_SEAL + bytes(out)


def seal_shaders(root):
    count = 0
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if d not in SHADER_KEEP]
        for name in filenames:
            if not name.endswith(SHADER_EXTS):
                continue
            path = os.path.join(dirpath, name)
            with open(path, 'rb') as f:
                data = f.read()
            if data.startswith(SHADER_SEAL):
                continue
            refuse_linked(path)
            with open(path, 'wb') as f:
                f.write(seal_bytes(data))
            count += 1
    print('  shaders  %d files sealed' % count)


# THE SHIPPED SHADERS LOSE THEIR NAMES TOO (2026-10-05, "rename the shaders").
# Every function, struct, field, local and constant they declare becomes q1, qa4
# ... -- see tools/shader_rename.py for what is never renamed and why. GATED:
# every entry point (and every define set of Trace) that compiled with the
# names must compile without them, or packaging stops here.
def rename_shaders(shader_dir):
    import tempfile
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import shader_rename
    falcor = os.path.join(ENGINE, 'external', 'falcor', 'Source', 'Falcor')
    tmp = tempfile.mkdtemp(prefix='vb-shaders-')
    try:
        plain = os.path.join(tmp, 'plain')
        shutil.copytree(shader_dir, plain)
        mapping = shader_rename.rename_dir(shader_dir, os.path.join(ENGINE, 'src'), [])
        # THE slangc GATE ONCE PER SHADER SET (2026-11-07 -- it was ~7 of a publish's minutes, compiling every entry and
        # six Trace define sets twice, for shaders that had not changed). The gate is a pure function of the plain set,
        # the renamed set, Falcor's shader headers, slangc and this rename tool -- so a fingerprint of all of them that
        # already passed is a pass. Anything different runs the full gate, as before.
        fp = hashlib.sha256()
        for d in (plain, shader_dir):
            for dp, dn, fn in os.walk(d):
                dn.sort()
                for f in sorted(fn):
                    p = os.path.join(dp, f)
                    fp.update(os.path.relpath(p, d).replace(os.sep, '/').encode('utf-8') + b'\0')
                    fp.update(open(p, 'rb').read())
        for dp, dn, fn in os.walk(falcor):
            dn.sort()
            for f in sorted(fn):
                if f.endswith(('.slang', '.slangh', '.h')):
                    st = os.stat(os.path.join(dp, f))
                    fp.update(('%s|%d|%d\n' % (os.path.join(dp, f), st.st_size, st.st_mtime_ns)).encode('utf-8'))
        for tool in (os.path.abspath(shader_rename.__file__), shader_rename.SLANGC):
            st = os.stat(tool) if os.path.exists(tool) else None
            fp.update(('%s|%s\n' % (tool, (st.st_size, st.st_mtime_ns) if st else None)).encode('utf-8'))
        fp = fp.hexdigest()
        passed_list = os.path.join(CACHE, 'shaders-verified.txt')
        passed = set(open(passed_list).read().split()) if os.path.exists(passed_list) else set()
        if fp in passed:
            print('  shaders  %d names renamed -- the same shaders passed the slangc gate before' % len(mapping))
            return
        bad = shader_rename.verify(plain, shader_dir, falcor, os.path.join(tmp, 'out.dxil'))
        if bad is None:
            sys.exit('package: no slangc at %s -- the renamed shaders cannot be checked '
                     '(set V2_SLANGC)' % shader_rename.SLANGC)
        if bad:
            for (f, e, defs), msg in bad:
                print('  shaders  RENAME BROKE %s %s %s: %s' % (f, e, list(defs), msg))
            sys.exit('package: the shader rename broke %d entry point(s) -- nothing shipped' % len(bad))
        print('  shaders  %d names renamed, every entry point still compiles' % len(mapping))
        os.makedirs(CACHE, exist_ok=True)
        with open(passed_list, 'a') as f:
            f.write(fp + '\n')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


# ---------------------------------------------------------------------------
# COMPRESSION -- Windows' own, through Cabinet.dll.
#
# The launcher decompresses with the SAME API, so there is no third-party
# packer to install on this machine and no runtime to ship on the player's.
# XPRESS_HUFF rather than LZMS: it is the one whose buffer semantics are
# identical on both sides of the ctypes/C++ line, and on this payload -- voxel
# art and float terrain -- it gives up little.
# ---------------------------------------------------------------------------
COMPRESS_ALGORITHM_XPRESS_HUFF = 4
CHUNK = 8 << 20
STORED_BIT = 0x80000000

cabinet = ctypes.WinDLL('Cabinet.dll')
cabinet.CreateCompressor.argtypes = [wt.DWORD, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
cabinet.CreateCompressor.restype = wt.BOOL
cabinet.Compress.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p,
                             ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
cabinet.Compress.restype = wt.BOOL
cabinet.CloseCompressor.argtypes = [ctypes.c_void_p]


class Compressor(object):
    def __enter__(self):
        self.h = ctypes.c_void_p()
        if not cabinet.CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, None,
                                        ctypes.byref(self.h)):
            raise OSError('CreateCompressor failed: %d' % ctypes.get_last_error())
        return self

    def __exit__(self, *a):
        cabinet.CloseCompressor(self.h)

    def chunk(self, data):
        """Returns (bytes, stored). Never larger than the input."""
        buf = ctypes.create_string_buffer(len(data) + 4096)
        out = ctypes.c_size_t(0)
        ok = cabinet.Compress(self.h, data, len(data), buf, len(buf), ctypes.byref(out))
        if not ok or out.value >= len(data):
            return data, True
        return buf.raw[:out.value], False


# ---------------------------------------------------------------------------
# THE ARCHIVE, APPENDED TO THE LAUNCHER.
#
#   [launcher.exe][chunk data ...][index][trailer]
#
# The trailer is last and fixed-width so the launcher can seek to it from the
# END of its own file -- it has no other way to know where its payload begins,
# because the PE header at the front says nothing about anything appended to
# it. Format is mirrored in launcher/launcher.cpp; change one and change both.
# ---------------------------------------------------------------------------

def build_exe(compress=True):
    launcher = os.path.join(ROOT, 'launcher', 'launcher.exe')
    if not os.path.exists(launcher):
        sys.exit('package: no launcher/launcher.exe -- build it with launcher/build.bat')

    files = []
    for dirpath, _, filenames in os.walk(STAGE):
        for name in sorted(filenames):
            full = os.path.join(dirpath, name)
            files.append((full, os.path.relpath(full, STAGE).replace('\\', '/')))
    files.sort(key=lambda t: t[1])

    # THE STAMP IS THE IDENTITY OF THIS BUILD, and it is what the launcher
    # names its install directory after -- so a new build unpacks beside the
    # old one instead of over it, and an unchanged one starts instantly. Hashed
    # from the relative paths, sizes and mtimes rather than the contents: a
    # gigabyte of SHA-256 would add a minute to every package for a value only
    # ever compared against itself.
    h = hashlib.sha256()
    for full, rel in files:
        st = os.stat(full)
        h.update(rel.encode('utf-8'))
        h.update(struct.pack('<QQ', st.st_size, int(st.st_mtime)))
    stamp = h.hexdigest()[:16].encode('ascii')

    out_path = OUT_EXE
    total_raw = sum(os.path.getsize(f) for f, _ in files)
    done = 0
    t0 = time.time()

    with open(out_path, 'wb') as out:
        with open(launcher, 'rb') as lf:
            shutil.copyfileobj(lf, out, 1 << 20)

        index = [struct.pack('<I', len(files))]
        with Compressor() as comp:
            for full, rel in files:
                offset = out.tell()
                raw = os.path.getsize(full)
                chunks = []
                with open(full, 'rb') as f:
                    while True:
                        block = f.read(CHUNK)
                        if not block:
                            break
                        if compress:
                            data, stored = comp.chunk(block)
                        else:
                            data, stored = block, True
                        out.write(data)
                        chunks.append((len(data) | (STORED_BIT if stored else 0), len(block)))
                        done += len(block)
                        if time.time() - t0 > 1.0:
                            t0 = time.time()
                            pct = 100.0 * done / max(1, total_raw)
                            sys.stdout.write('\r  packing  %5.1f%%  %s' % (pct, rel[:48]))
                            sys.stdout.flush()
                p = rel.encode('utf-8')
                e = [struct.pack('<H', len(p)), p,
                     struct.pack('<QQI', offset, raw, len(chunks))]
                for comp_size, raw_size in chunks:
                    e.append(struct.pack('<II', comp_size, raw_size))
                index.append(b''.join(e))

        index_blob = b''.join(index)
        index_off = out.tell()
        out.write(index_blob)
        out.write(b'VBPK0001')
        out.write(struct.pack('<QQ', index_off, len(index_blob)))
        out.write(stamp)

    sys.stdout.write('\r' + ' ' * 78 + '\r')
    size = os.path.getsize(out_path)
    print('  files    %d' % len(files))
    print('  raw      %s' % human(total_raw))
    print('  exe      %s   (%.0f%% of raw)' % (human(size), 100.0 * size / max(1, total_raw)))
    print('  stamp    %s' % stamp.decode())
    print('\n  %s' % out_path)


# ---------------------------------------------------------------------------
# THE SAME TREE AS A PLAIN ZIP.
#
# WHY THIS EXISTS. The exe above is a launcher stub with the game appended
# after its PE image, unpacked at runtime and executed -- which is, structurally,
# exactly what a dropper does. Defender's ML classifier scores the shape and
# calls it Trojan:Win32/Sabsik.FL.A!ml, and on default Windows settings that is
# not a warning, it is a deletion. A zip has no PE file of its own for a
# classifier to score, so there is nothing left to flag.
#
# THE LAYOUT IS NOT THE STAGE TREE'S. Staging puts the engine in app/ and the
# content in data/ as siblings, and the launcher bridges them by setting
# VOXELBIT_DATA before it starts the game (see launcher.cpp). A zip has no
# launcher to do that, so the layout has to satisfy the engine on its own:
# core/assetroot.h resolves its root by looking for `data/game/assets` BESIDE
# the executable first, so app/ is flattened to the top of the archive and
# data/ lands next to it. Extract, double-click, no environment to set.
#
#     voxelbit/voxelbit.exe     (app/v1.exe, renamed -- see below)
#     voxelbit/Falcor.dll, shaders/, plugins/ ...
#     voxelbit/data/game/assets/ ...
#
# AND v1.exe IS RENAMED. Nothing at runtime reads its own filename -- Falcor
# finds the shaders and the DLSS blobs through getRuntimeDirectory, which is a
# path, not a name -- and "v1.exe" is an internal target name that no player
# should have to recognise as the game.
#
# ONE FOLDER AT THE TOP, so extracting into Downloads lays down one directory
# rather than spraying eight hundred megabytes across it.
# ---------------------------------------------------------------------------

def build_zip(compress=True):
    import zipfile

    files = []
    for dirpath, _, filenames in os.walk(STAGE):
        for name in sorted(filenames):
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, STAGE).replace('\\', '/')
            files.append((full, rel))
    files.sort(key=lambda t: t[1])
    if not files:
        sys.exit('package: nothing staged -- run without --stage-only first')

    def arcname(rel):
        """stage-relative -> archive path. app/ flattens, data/ stays put."""
        if rel == 'app/v1.exe':
            return 'voxelbit/voxelbit.exe'
        if rel.startswith('app/'):
            return 'voxelbit/' + rel[4:]
        return 'voxelbit/' + rel

    total_raw = sum(os.path.getsize(f) for f, _ in files)
    done = 0
    t0 = time.time()
    mode = zipfile.ZIP_DEFLATED if compress else zipfile.ZIP_STORED

    # allowZip64 IS REQUIRED AND NOT A PRECAUTION: the staged tree is over
    # 4 GB uncompressed across ~10k entries, which is past every limit the
    # original format has.
    with zipfile.ZipFile(OUT_ZIP, 'w', mode, allowZip64=True,
                         compresslevel=6 if compress else None) as z:
        for full, rel in files:
            z.write(full, arcname(rel))
            done += os.path.getsize(full)
            if time.time() - t0 > 1.0:
                t0 = time.time()
                pct = 100.0 * done / max(1, total_raw)
                sys.stdout.write('\r  zipping  %5.1f%%  %s' % (pct, rel[:48]))
                sys.stdout.flush()

    sys.stdout.write('\r' + ' ' * 78 + '\r')
    size = os.path.getsize(OUT_ZIP)
    print('  files    %d' % len(files))
    print('  raw      %s' % human(total_raw))
    print('  zip      %s   (%.0f%% of raw)' % (human(size), 100.0 * size / max(1, total_raw)))
    print('\n  %s' % OUT_ZIP)


# ---------------------------------------------------------------------------
# THE SAME TREE AS AN INSTALLER.
#
# The decisions that matter are in tools/voxelbit.iss, not here -- above all
# that app/ is flattened into the install directory and data/ lands beside the
# exe, because assetroot.h resolves its root by looking for `data/game/assets`
# next to the binary and an installer sets no VOXELBIT_DATA to help it.
#
# This is only the part that finds the compiler and runs it. ISCC is not on
# PATH after a default install and Inno 6 installs PER-USER by default, so
# Program Files is the wrong place to look first.
# ---------------------------------------------------------------------------

def find_iscc():
    cands = [
        os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Programs', 'Inno Setup 6', 'ISCC.exe'),
        os.path.join(os.environ.get('ProgramFiles(x86)', ''), 'Inno Setup 6', 'ISCC.exe'),
        os.path.join(os.environ.get('ProgramFiles', ''), 'Inno Setup 6', 'ISCC.exe'),
    ]
    for c in cands:
        if c and os.path.exists(c):
            return c
    found = shutil.which('ISCC')
    if found:
        return found
    sys.exit('package: Inno Setup not found -- install it from jrsoftware.org/isdl.php')


def build_installer():
    iscc = find_iscc()
    if not os.path.exists(ISS):
        sys.exit('package: no %s' % ISS)
    if not os.path.exists(os.path.join(STAGE, 'app', 'v1.exe')):
        sys.exit('package: nothing staged -- run without --stage-only first')

    print('  compiler %s' % iscc)
    print('  script   %s' % os.path.relpath(ISS, ROOT))
    print('  (lzma2/max over 1.3 GB -- this takes tens of minutes)')
    sys.stdout.flush()

    t0 = time.time()
    # cwd is the script's own directory: every Source in the .iss is written
    # relative to tools/, which is what keeps the paths readable there.
    rc = subprocess.call([iscc, ISS], cwd=os.path.dirname(ISS))
    if rc != 0:
        sys.exit('package: ISCC failed with %d' % rc)

    size = os.path.getsize(OUT_SETUP)
    print()
    print('  setup    %s' % human(size))
    print('  built in %.0f s' % (time.time() - t0))
    print()
    print('  %s' % OUT_SETUP)


# ---------------------------------------------------------------------------
# IS THE SHIPPED EXE OLDER THAN WHAT IT WAS BUILT FROM?
#
# mtimes, not hashes: a hash would mean staging the whole tree to answer a
# question that is asked in passing, and mtime is exactly the right resolution
# for "has somebody built since this was packaged". Returns 0 for fresh, 1 for
# stale, 2 for absent -- so build.bat and a hook can both act on it without
# parsing the text.
# ---------------------------------------------------------------------------
def check():
    # THE INSTALLER, NOT THE SFX. This answers "is the download stale", and the
    # download is what --installer builds; pointing it at the retired
    # self-extractor would report on a file nobody is given.
    out = OUT_SETUP
    if not os.path.exists(out):
        print('package: voxelbit.exe does not exist yet')
        return 2
    packed = os.path.getmtime(out)
    newest, what = 0.0, None
    cands = [os.path.join(RELEASE, 'v1.exe')]
    for root, _, files in os.walk(os.path.join(ENGINE, 'src')):
        cands += [os.path.join(root, f) for f in files]
    for root, _, files in os.walk(os.path.join(ENGINE, 'shaders')):
        cands += [os.path.join(root, f) for f in files]
    for c in cands:
        try:
            t = os.path.getmtime(c)
        except OSError:
            continue
        if t > newest:
            newest, what = t, c
    if newest > packed:
        print('package: voxelbit.exe is STALE -- %s is newer' %
              os.path.relpath(what, ROOT))
        print('         refresh it with:  python tools/package.py --installer')
        return 1
    print('package: voxelbit.exe is up to date')
    return 0


# ---------------------------------------------------------------------------
# THE STAGE TREE IS SCRATCH AND DOES NOT OUTLIVE THE RUN.
#
# (user 2026-09-22: "cant you delete the dist folder? I thought we already
#  deleted it? do we need it? if we dont need it, remove it and stop
#  regenerating it.")
#
# IT WAS 1.4 GB OF NOTHING ANYBODY NEEDS. dist/ holds one thing -- stage/ --
# and stage() opens by rmtree'ing it and laying the whole tree out again from
# the repository, so nothing in it is ever read across two runs. The shipped
# artefacts do not live there either: OUT_EXE, OUT_ZIP and OUT_SETUP are all
# written to the repository ROOT. So the directory was a byproduct that
# happened to persist, and persisting is the only thing it did.
#
# IT CANNOT SIMPLY NOT EXIST. Both writers walk a laid-out tree -- the SFX
# packer to build its archive, ISCC because the .iss names stage paths -- so
# there has to be somewhere to lay it out. What changes is that it is cleaned
# up afterwards rather than left sitting in the tree.
#
# --stage-only IS THE EXCEPTION AND THAT IS ITS WHOLE PURPOSE: "just lay out
# dist/stage and stop". A flag that asks for the tree gets the tree.
#
# BEST EFFORT ON THE WAY OUT. A half-gigabyte rmtree can lose a race with a
# virus scanner or an open handle, and a packaging run that SUCCEEDED must not
# report failure because it could not tidy up after itself.
def sweep():
    if not os.path.isdir(DIST):
        return
    try:
        shutil.rmtree(DIST)
        print('  cleaned  %s' % os.path.relpath(DIST, ROOT))
    except OSError as e:
        print('  note: could not remove %s (%s)' % (DIST, e))


def main():
    args = sys.argv[1:]
    if '--check' in args:
        sys.exit(check())
    print('voxelbit: packaging')
    stage()
    if '--stage-only' in args:
        print('  staged at %s' % STAGE)
        print('  (left in place because --stage-only asked for it; '
              'an ordinary run sweeps it)')
        return
    try:
        if '--installer' in args:
            build_installer()
        elif '--zip' in args:
            build_zip(compress='--no-compress' not in args)
        else:
            build_exe(compress='--no-compress' not in args)
    finally:
        # IN A finally, so a run that dies half way through compressing does
        # not leave the tree behind either. The artefact is already written by
        # this point on the success path, and on the failure path there is
        # nothing in stage/ worth keeping -- stage() rebuilds it from scratch.
        sweep()


if __name__ == '__main__':
    main()
